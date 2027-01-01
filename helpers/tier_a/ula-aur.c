/* ula-aur: build a package of the Arch User Repository, without root and
 * without network.
 *
 * The AUR is not checked by the distribution: anyone can upload a PKGBUILD,
 * and building runs its code. So the build may write only to its own folder,
 * has no sockets and no privileges, and uses only files that ulad downloaded
 * (ula-fetch, under the operator's [fetch] policy). Nothing is installed here;
 * ula-pkg-local does that, and always asks the operator. */
#define _GNU_SOURCE
#include "ula_tool.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <linux/landlock.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif

#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset 444
#define __NR_landlock_restrict_self 446
#endif

#define TIMEOUT_S 570 /* ulad waits 600 s */
#define MAX_SNAPSHOT (16L << 20)
#define MAX_SRCINFO (256 * 1024)
#define MAX_ITEMS 256

/* ---- .SRCINFO ------------------------------------------------------------
 * "key = value" lines. makepkg writes this file, so the PKGBUILD need not run
 * to learn what it wants. If the two differ, the build fails offline. */

struct srcinfo {
    char *source[MAX_ITEMS], *dep[MAX_ITEMS];
    int n_source, n_dep, arch_ok, unchecked, too_many;
};

/* Is key "name", or "name_<arch>"? */
static int key_is(const char *key, const char *name, const char *arch) {
    size_t n = strlen(name);
    return strncmp(key, name, n) == 0 && (key[n] == '\0' || (key[n] == '_' && strcmp(key + n + 1, arch) == 0));
}

static void add(char **list, int *n, char *value, int *too_many) {
    if (*n == MAX_ITEMS) *too_many = 1;
    else list[(*n)++] = value;
}

static void parse_srcinfo(char *text, const char *arch, struct srcinfo *s) {
    memset(s, 0, sizeof(*s));
    char *save = NULL;
    for (char *l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        l += strspn(l, " \t");
        char *v = strstr(l, " = ");
        if (!v) continue;
        *v = '\0';
        v += 3;
        size_t k = strlen(l);
        if (key_is(l, "source", arch)) add(s->source, &s->n_source, v, &s->too_many);
        else if (key_is(l, "depends", arch) || key_is(l, "makedepends", arch)) add(s->dep, &s->n_dep, v, &s->too_many);
        else if (strcmp(l, "arch") == 0 && (strcmp(v, "any") == 0 || strcmp(v, arch) == 0)) s->arch_ok = 1;
        else if (strcmp(v, "SKIP") == 0 && ((k > 4 && strcmp(l + k - 4, "sums") == 0) || (strstr(l, "sums_") && strcmp(strstr(l, "sums_") + 5, arch) == 0))) s->unchecked++;
    }
}

enum kind { LOCAL, FETCH, UNSUPPORTED };

/* One source: "file", "url" or "name::url". name is the file makepkg looks for. */
static enum kind source_kind(const char *src, char *name, size_t sz, const char **url) {
    const char *sep = strstr(src, "::"), *u = sep ? sep + 2 : src;
    *url = u;
    if (!strstr(u, "://")) {
        snprintf(name, sz, "%s", src);
        return sep || strchr(src, '/') || src[0] == '.' || src[0] == '\0' ? UNSUPPORTED : LOCAL;
    }
    if (sep) snprintf(name, sz, "%.*s", (int)(sep - src), src);
    else snprintf(name, sz, "%s", strrchr(u, '/') + 1);
    if (strncmp(u, "https://", 8) != 0 && strncmp(u, "http://", 7) != 0) return UNSUPPORTED;
    /* The names that ula-fetch --out accepts. */
    size_t ok = strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-");
    if (name[0] == '\0' || strchr("._+-", name[0]) || name[ok] != '\0' || ok > 128) return UNSUPPORTED;
    return ula_has_shell_metachars(u) && strpbrk(u, " \t\"'\\`") ? UNSUPPORTED : FETCH;
}

/* ---- files --------------------------------------------------------------- */

static char root[1024], downloads[1100], work[1400];

static const char *under(const char *dir, const char *name, char *out, size_t sz) {
    return snprintf(out, sz, "%s/%s", dir, name) < (int)sz ? out : NULL;
}

/* A file that ulad downloaded: the AI can move such a file, but not change it. */
static int is_download(const char *path) {
    struct passwd *pw = getpwnam("ulad");
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == (pw ? pw->pw_uid : getuid());
}

static int remove_one(const char *path, const struct stat *st, int flag, struct FTW *ftw) {
    (void)st;
    (void)ftw;
    if (flag == FTW_D || flag == FTW_DNR) (void)chmod(path, 0700);
    return remove(path) == 0 || errno == ENOENT ? 0 : -1;
}

/* Packages sometimes leave folders without write permission behind. */
static int unlock_dir(const char *path, const struct stat *st, int flag, struct FTW *ftw) {
    (void)st;
    (void)ftw;
    if (flag == FTW_D || flag == FTW_DNR) (void)chmod(path, 0700);
    return 0;
}

static int fresh_work_dir(void) {
    static const char *const sub[] = { "", "/pkgbuild", "/sources", "/build", "/out", "/tmp" };
    struct stat st;
    if (lstat(work, &st) == 0) {
        (void)nftw(work, unlock_dir, 32, FTW_PHYS);
        if (nftw(work, remove_one, 32, FTW_PHYS | FTW_DEPTH) != 0) return -1;
    }
    for (size_t i = 0; i < sizeof(sub) / sizeof(sub[0]); i++) {
        char p[1500];
        snprintf(p, sizeof(p), "%s%s", work, sub[i]);
        if (mkdir(p, 0755) != 0) return -1;
    }
    return 0;
}

static char *read_srcinfo(void) {
    static char text[MAX_SRCINFO + 1];
    char p[1500];
    int fd = open(under(work, "pkgbuild/.SRCINFO", p, sizeof(p)), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return NULL;
    size_t n = 0;
    for (ssize_t k; n < MAX_SRCINFO && (k = read(fd, text + n, MAX_SRCINFO - n)) > 0;) n += (size_t)k;
    close(fd);
    text[n] = '\0';
    return n > 0 && n < MAX_SRCINFO && strlen(text) == n ? text : NULL;
}

static void put(const char *s) {
    for (; *s; s++) putchar(*s > 32 && *s < 127 ? *s : '?');
}

/* ---- running tools ------------------------------------------------------- */

static int run(const char *name, char **argv, const struct ula_landlock_rule *rules, size_t n, const char *cwd, int timeout_s,
               struct ula_tool_result *r) {
    static char bin[256];
    if (ula_tool_find(name, bin, sizeof(bin)) != 0) return -1;
    struct ula_tool t = { .bin = bin, .argv = argv, .rules = rules, .n_rules = n, .hold_fd = -1, .cwd = cwd, .timeout_s = timeout_s };
    return ula_tool_run(&t, r);
}

/* Reads the process ids in a /proc/.../children file. Like the functions below
 * it uses only calls that are allowed in a signal handler. */
static int children(const char *path, pid_t *pid, int max) {
    char buf[4096];
    int fd = open(path, O_RDONLY | O_CLOEXEC), count = 0;
    ssize_t n = fd >= 0 ? read(fd, buf, sizeof(buf)) : 0;
    if (fd >= 0) close(fd);
    pid_t v = 0;
    for (ssize_t i = 0; i < n && count < max; i++) {
        if (buf[i] >= '0' && buf[i] <= '9') v = v * 10 + (buf[i] - '0');
        else if (v > 1) pid[count++] = v, v = 0;
    }
    return count;
}

#define MAX_CHILDREN 512

/* Ends everything that was started below this process. Orphans become its
 * children (PR_SET_CHILD_SUBREAPER), so nothing survives. */
static void end_children(void) {
    static pid_t pid[MAX_CHILDREN];
    for (;;) {
        int n = children("/proc/thread-self/children", pid, MAX_CHILDREN);
        for (int i = 0; i < n; i++) kill(pid[i], SIGKILL);
        if (waitpid(-1, NULL, 0) < 0 && errno == ECHILD) return;
    }
}

static char *digits(char *end, pid_t v) {
    for (; v > 0; v /= 10) *--end = (char)('0' + v % 10);
    return end;
}

/* "/proc/<pid><tail>" */
static void proc_path(char *out, pid_t pid, const char *tail) {
    char num[16] = "", *d = digits(num + 15, pid);
    strcpy(out, "/proc/");
    strcat(out, d);
    strcat(out, tail);
}

/* Every second: has makepkg itself ended? Then end what it left running, such
 * as a daemon of a build tool. That would keep the output open, and a finished
 * build would look like one that never ends. ula_tool_run's keeper is the first
 * child, and the tool is the keeper's only child. */
static void on_alarm(int sig) {
    (void)sig;
    static pid_t pid[MAX_CHILDREN];
    int saved = errno, n = children("/proc/thread-self/children", pid, MAX_CHILDREN);
    pid_t tool;
    char path[64], stat[512];
    if (n > 1) {
        proc_path(path, pid[0], "/task/");
        char num[16] = "";
        strcat(path, digits(num + 15, pid[0]));
        strcat(path, "/children");
        int ended = children(path, &tool, 1) == 0;
        if (!ended) {
            proc_path(path, tool, "/stat");
            int fd = open(path, O_RDONLY | O_CLOEXEC);
            ssize_t k = fd >= 0 ? read(fd, stat, sizeof(stat) - 1) : 0;
            if (fd >= 0) close(fd);
            stat[k > 0 ? k : 0] = '\0';
            const char *e = strrchr(stat, ')');
            ended = e && e[1] == ' ' && e[2] == 'Z';
        }
        for (int i = 1; ended && i < n; i++) kill(pid[i], SIGKILL);
    }
    errno = saved;
}

static void on_term(int sig) {
    (void)sig;
    end_children();
    _exit(ULA_EXIT_ERR);
}

/* ula-worker and the desktop run as the same user. From here on, this process
 * and its children cannot send signals to them (Landlock ABI 6, Linux 6.12). */
static int no_signals_outside(void) {
    struct {
        uint64_t fs, net, scoped;
    } attr = { 0, 0, 3 }; /* LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET | LANDLOCK_SCOPE_SIGNAL */
    int fd = (int)syscall(__NR_landlock_create_ruleset, &attr, sizeof(attr), 0);
    if (fd < 0) return -1;
    int rc = ula_sandbox_init_no_new_privs() == 0 && syscall(__NR_landlock_restrict_self, fd, 0) == 0 ? 0 : -1;
    close(fd);
    return rc;
}

/* ---- commands ------------------------------------------------------------ */

static int plan(const char *pkg, int *ready) {
    static struct srcinfo s;
    static struct ula_tool_result r;
    struct utsname un;
    char snap[1400], file[200];
    struct stat st;
    *ready = 0;
    snprintf(file, sizeof(file), "%s.tar.gz", pkg);
    if (!under(downloads, file, snap, sizeof(snap)) || !is_download(snap) || stat(snap, &st) != 0) {
        printf("AUR_NEEDS the package's snapshot\n"
               "FETCH ula-fetch https://aur.archlinux.org/cgit/aur.git/snapshot/%s.tar.gz\n", pkg);
        return ULA_EXIT_ERR;
    }
    if (st.st_size > MAX_SNAPSHOT) {
        printf("AUR_BLOCKED the snapshot is larger than 16 MiB\n");
        return ULA_EXIT_ERR;
    }
    if (fresh_work_dir() != 0) {
        printf("AUR_FAILED cannot prepare %s: %s\n", work, strerror(errno));
        return ULA_EXIT_ERR;
    }
    char dir[1500];
    under(work, "pkgbuild", dir, sizeof(dir));
    char *tar[] = { "bsdtar", "-xf", snap, "-C", dir, "--strip-components", "1", "--no-same-owner", NULL };
    struct ula_landlock_rule tr[] = { { downloads, ula_ll_ro_mask(), 0 },
                                      { dir, ula_ll_rw_mask() | LANDLOCK_ACCESS_FS_MAKE_SYM, 0 } };
    char *text = NULL;
    if (run("bsdtar", tar, tr, 2, NULL, 30, &r) != 0 || r.status != 0 || (text = read_srcinfo()) == NULL) {
        printf("AUR_BLOCKED not a snapshot of an AUR package (no readable .SRCINFO)\n");
        return ULA_EXIT_ERR;
    }
    uname(&un);
    parse_srcinfo(text, un.machine, &s);
    if (!s.arch_ok || s.too_many) {
        printf("AUR_BLOCKED %s\n", s.too_many ? "too many sources or dependencies" : "the package is not made for this processor");
        return ULA_EXIT_ERR;
    }

    int missing = 0, unsupported = 0;
    for (int i = 0; i < s.n_source; i++) {
        char name[256], from[1500], to[1700];
        const char *url;
        enum kind k = source_kind(s.source[i], name, sizeof(name), &url);
        if (k == LOCAL && under(dir, name, from, sizeof(from)) && lstat(from, &st) == 0 && S_ISREG(st.st_mode)) continue;
        if (k == FETCH && under(downloads, name, from, sizeof(from)) && is_download(from)) {
            snprintf(to, sizeof(to), "%s/sources/%s", work, name);
            if (symlink(from, to) != 0 && errno != EEXIST) return ULA_EXIT_ERR;
            continue;
        }
        if (k == FETCH) {
            printf("FETCH ula-fetch ");
            put(url);
            printf(" --out %s\n", name);
            missing++;
        } else {
            printf("UNSUPPORTED source=");
            put(s.source[i]);
            putchar('\n');
            unsupported++;
        }
    }
    if (unsupported) {
        printf("AUR_BLOCKED %d sources cannot be fetched as single files (git and similar). Make another plan\n", unsupported);
        return ULA_EXIT_ERR;
    }

    /* pacman -T prints the dependencies that are not installed. */
    static char *dep[MAX_ITEMS + 5];
    int k = 0;
    dep[k++] = "pacman";
    dep[k++] = "-T";
    dep[k++] = "--";
    dep[k++] = "base-devel";
    for (int i = 0; i < s.n_dep; i++) dep[k++] = s.dep[i];
    dep[k] = NULL;
    struct ula_landlock_rule pr[] = { { "/etc", ula_ll_ro_mask(), 0 }, { "/var/lib/pacman", ula_ll_ro_mask(), 0 } };
    if (run("pacman", dep, pr, 2, NULL, 30, &r) != 0 || (r.status != 0 && r.status != 127 && r.total == 0)) {
        printf("AUR_FAILED could not check the dependencies\n");
        return ULA_EXIT_ERR;
    }
    int need = 0;
    char *save = NULL;
    for (char *l = strtok_r(r.head, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        printf("%s", need++ ? " " : "DEPENDS missing: ");
        put(l);
    }
    if (need) {
        printf("\nNOTE ask ula-pkg-install check for them. One that the repositories do not have is an AUR package itself\n");
    }
    if (s.unchecked) printf("NOTE %d sources have no checksum in the PKGBUILD\n", s.unchecked);
    printf("AUR_PLAN package=%s sources=%d to_fetch=%d missing_dependencies=%d ready=%s\n", pkg, s.n_source, missing, need,
           missing || need ? "no" : "yes");
    printf("NOTE the distribution does not check AUR packages. Read %s/PKGBUILD first\n", dir);
    *ready = !missing && !need;
    return ULA_EXIT_OK;
}

static int build(const char *pkg) {
    int ready, rc = plan(pkg, &ready);
    if (rc != ULA_EXIT_OK) return rc;
    if (!ready) {
        printf("AUR_BLOCKED not built: get the files and packages above first\n");
        return ULA_EXIT_ERR;
    }
    fflush(stdout);

    static char v[6][1500];
    static const char *const var[] = { "HOME=%s/tmp", "TMPDIR=%s/tmp", "BUILDDIR=%s/build", "SRCDEST=%s/sources", "PKGDEST=%s/out",
                                       "LOGDEST=%s/tmp" };
    char *argv[20];
    int k = 0;
    argv[k++] = "env";
    for (int i = 0; i < 6; i++) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
        snprintf(v[i], sizeof(v[i]), var[i], work);
#pragma GCC diagnostic pop
        argv[k++] = v[i];
    }
    /* PGP keys would have to come from a key server. The checksums count. */
    static char *const mk[] = { "makepkg", "--noconfirm", "--nocolor", "--nocheck", "--skippgpcheck", "--force", NULL };
    for (int i = 0; mk[i]; i++) argv[k++] = mk[i];
    argv[k] = NULL;

    char dir[1500], out[1500];
    under(work, "pkgbuild", dir, sizeof(dir));
    under(work, "out", out, sizeof(out));
    const uint64_t own = ula_ll_rw_mask() | LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_MAKE_SYM |
                         LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_REFER;
    struct ula_landlock_rule rules[] = {
        { work, own, 0 }, { downloads, ula_ll_ro_mask(), 0 }, { "/etc", ula_ll_ro_mask(), 0 },
        { "/var/lib/pacman", ula_ll_ro_mask(), 0 }, { "/proc", ula_ll_ro_mask(), 0 }, { "/dev/zero", ula_ll_ro_mask(), 1 },
    };
    static struct ula_tool_result r;
    struct rlimit core = { 0, 0 }, size = { 2UL << 30, 2UL << 30 };
    (void)setrlimit(RLIMIT_CORE, &core);
    (void)setrlimit(RLIMIT_FSIZE, &size);
    struct sigaction sa = { .sa_handler = on_alarm, .sa_flags = SA_RESTART };
    sigfillset(&sa.sa_mask);
    struct itimerval every = { { 1, 0 }, { 1, 0 } }, off = { { 0, 0 }, { 0, 0 } };
    if (sigaction(SIGALRM, &sa, NULL) != 0 || setitimer(ITIMER_REAL, &every, NULL) != 0) return ULA_EXIT_ERR;
    int failed = run("env", argv, rules, sizeof(rules) / sizeof(rules[0]), dir, TIMEOUT_S, &r);
    (void)setitimer(ITIMER_REAL, &off, NULL);
    end_children();
    if (failed || r.running || r.status != 0) {
        printf("AUR_FAILED %s\n", r.running ? "the build took longer than 9 minutes and was stopped" : "makepkg reported an error");
        ula_tool_print(&r, "BUILD", 15);
        return ULA_EXIT_ERR;
    }
    DIR *d = opendir(out);
    int n = 0;
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (!strstr(e->d_name, ".pkg.tar") || strstr(e->d_name, "-debug-")) continue;
        printf("AUR_OK archive=%s/", out);
        put(e->d_name);
        putchar('\n');
        n++;
    }
    if (d) closedir(d);
    if (n == 0) {
        printf("AUR_FAILED makepkg made no package\n");
        return ULA_EXIT_ERR;
    }
    printf("NOTE nothing is installed yet: ula-pkg-local install <archive> asks the operator\n");
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    int do_build = argc == 3 && strcmp(argv[1], "build") == 0;
    if (argc != 3 || (!do_build && strcmp(argv[1], "plan") != 0)) {
        fprintf(stderr, "Usage: ula-aur plan <package>\n       ula-aur build <package>\n");
        return ULA_EXIT_USAGE;
    }
    const char *pkg = argv[2];
    if (ula_has_path_traversal(pkg) || ula_has_shell_metachars(pkg) || strchr(pkg, '/')) {
        fprintf(stderr, "SECURITY_DENY: illegal package name\n");
        return ULA_EXIT_POLICY;
    }
    if (!ula_validate_pkg_name(pkg)) {
        fprintf(stderr, "Invalid package name\n");
        return ULA_EXIT_USAGE;
    }
    if (geteuid() == 0) {
        fprintf(stderr, "SECURITY_DENY: never builds as root\n");
        return ULA_EXIT_POLICY;
    }
    char bin[256];
    if (ula_tool_find("makepkg", bin, sizeof(bin)) != 0 || ula_tool_find("pacman", bin, sizeof(bin)) != 0) {
        printf("UNAVAILABLE: AUR packages need Arch Linux (makepkg and pacman)\n");
        return ULA_EXIT_UNAVAIL;
    }
    const char *base = getenv("ULA_FS_WRITE_ROOT");
    if (!base || base[0] != '/') base = "/var/lib/ula/workspace";
    if (!realpath(base, root) || strlen(root) > 900) {
        printf("UNAVAILABLE: no workspace\n");
        return ULA_EXIT_UNAVAIL;
    }
    char aur[1100];
    under(root, "downloads", downloads, sizeof(downloads));
    under(root, "aur", aur, sizeof(aur));
    under(aur, pkg, work, sizeof(work));
    struct stat st;
    if ((mkdir(aur, 0755) != 0 && errno != EEXIST) || lstat(aur, &st) != 0 || !S_ISDIR(st.st_mode)) {
        printf("UNAVAILABLE: cannot use %s\n", aur);
        return ULA_EXIT_UNAVAIL;
    }

    /* The work is done by a child: when this process is killed (the task was
     * cancelled), the child still ends the build's processes. */
    fflush(NULL);
    pid_t self = getpid(), pid = fork();
    if (pid < 0) return ULA_EXIT_ERR;
    if (pid == 0) {
        struct sigaction sa = { .sa_handler = on_term };
        sigfillset(&sa.sa_mask);
        if (sigaction(SIGTERM, &sa, NULL) != 0 || prctl(PR_SET_CHILD_SUBREAPER, 1) != 0 || prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 ||
            getppid() != self) _exit(ULA_EXIT_ERR);
        if (no_signals_outside() != 0) {
            printf("UNAVAILABLE: the kernel cannot confine a build (Linux 6.12 with Landlock is needed)\n");
            fflush(stdout);
            _exit(ULA_EXIT_UNAVAIL);
        }
        int ready, rc = do_build ? build(pkg) : plan(pkg, &ready);
        _exit(fflush(stdout) == 0 ? rc : ULA_EXIT_ERR);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return ULA_EXIT_ERR;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : ULA_EXIT_ERR;
}
