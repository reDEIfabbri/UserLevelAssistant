/* ula-proc-diag: who holds a lock or a device, which tasks hang in
 * uninterruptible sleep, and how much CPU/memory/IO pressure there is.
 *
 * --locks, --dstate and --psi need no capability and drop them all first.
 * --holders reads /proc/<pid>/fd of other users. Only a forked scanner child
 * makes CAP_SYS_PTRACE and CAP_DAC_READ_SEARCH effective, and it can open
 * nothing but directories (ULA_SECCOMP_OPEN_DIRS_ONLY), so environ, mem and
 * cmdline stay out of reach. It reports only the PIDs whose link is exactly
 * the requested path, never a link text. No argument names a PID. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_LINES 64

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-proc-diag --locks <path> | --holders <path> | --dstate | --psi [<cgroup under /sys/fs/cgroup>]\n");
}

/* ---- paths ------------------------------------------------------------ */

static int digits_only(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
    }
    return 1;
}

/* path must be canonical. */
static int allowed_path(const char *path) {
    static const char *const exact[] = {
        "/var/lib/dpkg/lock", "/var/lib/dpkg/lock-frontend", "/var/lib/apt/lists/lock", "/var/cache/apt/archives/lock",
        "/var/lib/pacman/db.lck", "/dev/rfkill", NULL
    };
    static const char *const below[] = { "/run/lock/", "/var/lock/", "/dev/snd/", "/dev/dri/", NULL };
    static const char *const numbered[] = { "/dev/video", "/dev/ttyUSB", "/dev/ttyACM", NULL };
    for (int i = 0; exact[i]; i++) {
        if (strcmp(path, exact[i]) == 0) return 1;
    }
    if (ula_has_path_traversal(path)) return 0;
    for (int i = 0; below[i]; i++) {
        size_t n = strlen(below[i]);
        if (strncmp(path, below[i], n) == 0 && path[n]) return 1;
    }
    for (int i = 0; numbered[i]; i++) {
        size_t n = strlen(numbered[i]);
        if (strncmp(path, numbered[i], n) == 0 && digits_only(path + n)) return 1;
    }
    return 0;
}

/* Names below /run/lock, and process names, are chosen by other users and end
 * up in the prompt. */
static void clean(const char *in, char *out, size_t sz) {
    size_t k = 0;
    for (; *in && k + 1 < sz; in++) {
        char c = *in;
        int ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || strchr("._-+/:@()", c);
        out[k++] = ok ? c : '_';
    }
    out[k] = '\0';
}

/* Returns ULA_EXIT_OK and the canonical path; *missing is set if the file does
 * not exist (path is then the argument itself). */
static int resolve(const char *arg, char out[PATH_MAX], int *missing) {
    *missing = 0;
    if (arg[0] != '/' || strlen(arg) >= PATH_MAX) return ULA_EXIT_USAGE;
    /* Checked before too, so that the answer says nothing about other files. */
    if (!allowed_path(arg)) return ULA_EXIT_POLICY;
    if (realpath(arg, out) == NULL) {
        if (errno != ENOENT) return errno == EACCES ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
        *missing = 1;
        snprintf(out, PATH_MAX, "%s", arg);
    }
    return allowed_path(out) ? ULA_EXIT_OK : ULA_EXIT_POLICY;
}

/* ---- process facts (world-readable files) ------------------------------ */

static void describe(int pid, char *comm, size_t sz, long *uid) {
    char path[64], line[128];
    comm[0] = '\0';
    *uid = -1;
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof(line), f)) {
        if (strncmp(line, "Name:\t", 6) == 0) {
            line[strcspn(line, "\n")] = '\0';
            clean(line + 6, comm, sz);
        } else if (sscanf(line, "Uid:\t%ld", uid) == 1) {
            break;
        }
    }
    if (f) fclose(f);
    if (!comm[0]) snprintf(comm, sz, "?");
}

/* With hidepid, other users' processes are invisible; "none" would be wrong. */
static int processes_visible(void) {
    if (access("/proc/1/stat", R_OK) == 0) return 1;
    fprintf(stderr, "UNAVAILABLE: /proc hides other users' processes (hidepid)\n");
    return 0;
}

/* ---- confinement -------------------------------------------------------- */

#define DENY(nr) \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), \
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)

static int base_seccomp(void) {
    struct sock_filter no_signals[] = {
        DENY(__NR_kill), DENY(__NR_tkill), DENY(__NR_tgkill), DENY(__NR_rt_sigqueueinfo), DENY(__NR_rt_tgsigqueueinfo),
        DENY(__NR_pidfd_send_signal), DENY(__NR_pidfd_getfd),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    if (ula_sandbox_install_seccomp_prog(no_signals, sizeof(no_signals) / sizeof(no_signals[0])) != 0) return -1;
    return ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE |
                                       ULA_SECCOMP_DENY_ADMIN);
}

/* No capabilities, and only /proc and /sys/fs/cgroup readable. */
static int confine(void) {
    struct ula_landlock_rule rules[] = {
        { "/proc", ula_ll_ro_mask(), 0 },
        { "/sys/fs/cgroup", ula_ll_ro_mask(), 1 },
    };
    if (ula_sandbox_keep_only_caps(0) != 0 || ula_sandbox_apply_landlock(rules, 2) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot drop capabilities / apply Landlock\n");
        return -1;
    }
    return 0;
}

/* ---- --locks ------------------------------------------------------------ */

/* /proc/locks names the superblock's device. stat() reports another number on
 * Btrfs, so take it from the mount. */
static int superblock_dev(const char *path, unsigned int *maj, unsigned int *min, unsigned long long *ino) {
    struct statx sx;
    if (statx(AT_FDCWD, path, AT_SYMLINK_NOFOLLOW, STATX_INO | STATX_MNT_ID, &sx) != 0) return -1;
    *maj = sx.stx_dev_major;
    *min = sx.stx_dev_minor;
    *ino = sx.stx_ino;
    if (!(sx.stx_mask & STATX_MNT_ID)) return 0;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, f) > 0) {
        unsigned long long id;
        unsigned int a, b;
        if (sscanf(line, "%llu %*u %u:%u", &id, &a, &b) == 3 && id == sx.stx_mnt_id) {
            *maj = a;
            *min = b;
            break;
        }
    }
    free(line);
    fclose(f);
    return 0;
}

static int report_locks(const char *path) {
    char shown[256];
    clean(path, shown, sizeof(shown));
    unsigned int maj, min;
    unsigned long long ino;
    if (superblock_dev(path, &maj, &min, &ino) != 0) {
        fprintf(stderr, "UNAVAILABLE: %s: %s\n", shown, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    FILE *f = fopen("/proc/locks", "r");
    if (!f) {
        fprintf(stderr, "UNAVAILABLE: /proc/locks: %s\n", strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = strchr(line, ':');
        char type[16], mode[16];
        long pid;
        unsigned int a, b;
        unsigned long long i;
        if (!p) continue;
        p++;
        int waiting = strncmp(p, " -> ", 4) == 0;
        if (waiting) p += 3;
        if (sscanf(p, " %15s %*s %15s %ld %x:%x:%llu", type, mode, &pid, &a, &b, &i) != 6) continue;
        if (a != maj || b != min || i != ino || found++ >= MAX_LINES) continue;
        printf("%s path=%s", waiting ? "LOCK_WAITING" : "LOCK", shown);
        if (pid > 0) { /* open file description locks belong to no process */
            char comm[32];
            long uid;
            describe((int)pid, comm, sizeof(comm), &uid);
            printf(" pid=%ld uid=%ld comm=%s", pid, uid, comm);
        } else {
            printf(" pid=-");
        }
        printf(" type=%s mode=%s\n", type, mode);
    }
    fclose(f);
    if (found > MAX_LINES) printf("NOTE %d more locks\n", found - MAX_LINES);
    if (!found) printf("LOCK path=%s none\n", shown);
    if (strcmp(path, "/var/lib/pacman/db.lck") == 0) {
        printf("NOTE pacman's lock is the file itself, not a kernel lock: with no holder (--holders) it is stale\n");
    }
    return ULA_EXIT_OK;
}

/* ---- --holders ---------------------------------------------------------- */

/* Writes the PIDs that have path open. PID 0 stands for a process that could
 * not be examined. */
static void scanner_child(int out_fd, const char *path) {
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ula_sandbox_install_seccomp(ULA_SECCOMP_OPEN_DIRS_ONLY) != 0) {
        _exit(ULA_EXIT_ERR);
    }
    (void)ula_sandbox_set_effective_caps((1ULL << CAP_SYS_PTRACE) | (1ULL << CAP_DAC_READ_SEARCH));
    size_t len = strlen(path);
    int self = (int)getpid(), parent = (int)getppid();
    DIR *proc = opendir("/proc");
    if (!proc) _exit(ULA_EXIT_ERR);
    struct dirent *e;
    while ((e = readdir(proc)) != NULL) {
        if (!digits_only(e->d_name)) continue;
        int pid = atoi(e->d_name), hit = 0, blind = 0;
        if (pid <= 0 || pid == self || pid == parent) continue;
        char dir[64];
        snprintf(dir, sizeof(dir), "/proc/%d/fd", pid);
        DIR *d = opendir(dir);
        if (!d) {
            blind = errno == EACCES || errno == EPERM;
        } else {
            struct dirent *l;
            char link[PATH_MAX + 16];
            while (!hit && (l = readdir(d)) != NULL) {
                if (l->d_name[0] == '.') continue;
                ssize_t n = readlinkat(dirfd(d), l->d_name, link, sizeof(link) - 1);
                if (n < 0) {
                    blind |= errno == EACCES || errno == EPERM;
                    continue;
                }
                link[n] = '\0';
                hit = strncmp(link, path, len) == 0 && (link[len] == '\0' || strcmp(link + len, " (deleted)") == 0);
            }
            closedir(d);
        }
        int answer = hit ? pid : 0;
        if ((hit || blind) && write(out_fd, &answer, sizeof(answer)) != (ssize_t)sizeof(answer)) _exit(ULA_EXIT_ERR);
    }
    _exit(ULA_EXIT_OK);
}

static int report_holders(const char *path) {
    char shown[256];
    clean(path, shown, sizeof(shown));
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return ULA_EXIT_ERR;
    pid_t child = fork();
    if (child < 0) return ULA_EXIT_ERR;
    if (child == 0) {
        close(pfd[0]);
        scanner_child(pfd[1], path);
    }
    close(pfd[1]);
    /* Landlock only here: it would hide other processes from the scanner. */
    if (confine() != 0) return ULA_EXIT_UNAVAIL; /* ends the child as well */

    int pid, found = 0, blind = 0, st = 0;
    while (read(pfd[0], &pid, sizeof(pid)) == (ssize_t)sizeof(pid)) {
        if (pid == 0) {
            blind++;
            continue;
        }
        if (found++ >= MAX_LINES) continue;
        char comm[32];
        long uid;
        describe(pid, comm, sizeof(comm), &uid);
        printf("HOLDER path=%s pid=%d uid=%ld comm=%s\n", shown, pid, uid, comm);
    }
    close(pfd[0]);
    int failed = waitpid(child, &st, 0) != child || !WIFEXITED(st) || WEXITSTATUS(st) != 0;
    if (found > MAX_LINES) printf("NOTE %d more holders\n", found - MAX_LINES);
    if (failed || blind) {
        printf("HOLDER path=%s unknown: %s\n", shown,
               failed ? "the scan failed" : "some processes could not be examined (file capability missing?)");
        return ULA_EXIT_UNAVAIL;
    }
    if (!found) printf("HOLDER path=%s none\n", shown);
    return ULA_EXIT_OK;
}

/* ---- --dstate ------------------------------------------------------------ */

struct task {
    int pid, tid;
    unsigned long long start;
};

/* A task in state D, or -1. comm may contain anything, so parse after ')'. */
static int blocked_task(int pid, int tid, struct task *t) {
    char path[64], buf[512];
    snprintf(path, sizeof(path), "/proc/%d/task/%d/stat", pid, tid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    char *p = strrchr(buf, ')');
    if (!p || p[1] != ' ' || p[2] != 'D') return -1;
    t->pid = pid;
    t->tid = tid;
    /* starttime is field 22; the state is field 3. */
    return sscanf(p + 3, " %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &t->start) == 1 ? 0 : -1;
}

static int report_dstate(void) {
    if (!processes_visible()) return ULA_EXIT_UNAVAIL;
    static struct task seen[1024];
    int n = 0, more = 0;
    DIR *proc = opendir("/proc");
    if (!proc) return ULA_EXIT_UNAVAIL;
    struct dirent *e, *l;
    while ((e = readdir(proc)) != NULL) {
        if (!digits_only(e->d_name)) continue;
        char dir[300];
        snprintf(dir, sizeof(dir), "/proc/%.20s/task", e->d_name);
        DIR *d = opendir(dir);
        if (!d) continue;
        while ((l = readdir(d)) != NULL) {
            struct task t;
            if (!digits_only(l->d_name) || blocked_task(atoi(e->d_name), atoi(l->d_name), &t) != 0) continue;
            if (n < (int)(sizeof(seen) / sizeof(seen[0]))) seen[n++] = t;
            else more++;
        }
        closedir(d);
    }
    closedir(proc);
    /* Waiting for a disk for a moment is normal: only tasks still blocked a
     * second later are of interest. */
    if (n > 0) sleep(1);
    int stuck = 0;
    for (int i = 0; i < n; i++) {
        struct task t;
        if (blocked_task(seen[i].pid, seen[i].tid, &t) != 0 || t.start != seen[i].start || stuck++ >= MAX_LINES) continue;
        char comm[32];
        long uid;
        describe(t.tid, comm, sizeof(comm), &uid);
        printf("DSTATE pid=%d tid=%d uid=%ld comm=%s\n", t.pid, t.tid, uid, comm);
    }
    if (stuck > MAX_LINES || more) printf("NOTE %d more blocked tasks\n", (stuck > MAX_LINES ? stuck - MAX_LINES : 0) + more);
    if (stuck) printf("NOTE blocked twice, 1 s apart; ula-dmesg shows \"blocked for more than\" traces after about 2 minutes\n");
    else printf("DSTATE none (briefly blocked: %d)\n", n);
    return ULA_EXIT_OK;
}

/* ---- --psi --------------------------------------------------------------- */

static int report_psi(const char *cgroup) {
    static const char *const res[] = { "cpu", "memory", "io" };
    int found = 0;
    char scope[256];
    clean(cgroup ? cgroup : "system", scope, sizeof(scope));
    for (int i = 0; i < 3; i++) {
        char path[PATH_MAX + 32], line[160], kind[8];
        if (cgroup) snprintf(path, sizeof(path), "%s/%s.pressure", cgroup, res[i]);
        else snprintf(path, sizeof(path), "/proc/pressure/%s", res[i]);
        FILE *f = fopen(path, "r");
        while (f && fgets(line, sizeof(line), f)) {
            double a, b, c;
            if (sscanf(line, "%7s avg10=%lf avg60=%lf avg300=%lf", kind, &a, &b, &c) != 4) continue;
            if (!found++) printf("PSI scope=%s\n", scope);
            printf("PSI_%s resource=%s avg10=%.2f avg60=%.2f avg300=%.2f\n", strcmp(kind, "full") == 0 ? "FULL" : "SOME", res[i], a, b, c);
        }
        if (f) fclose(f);
    }
    if (!found) {
        fprintf(stderr, "UNAVAILABLE: no pressure data for %s (kernel without PSI, or no such cgroup)\n", scope);
        return ULA_EXIT_UNAVAIL;
    }
    printf("NOTE percent of time in which some / all tasks waited for the resource\n");
    return ULA_EXIT_OK;
}

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv) {
    const uint64_t caps = (1ULL << CAP_SYS_PTRACE) | (1ULL << CAP_DAC_READ_SEARCH);
    int holders = argc == 3 && strcmp(argv[1], "--holders") == 0;
    /* Permitted for --holders only, and effective only in its scanner. */
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(holders ? caps : 0) != 0 ||
        ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    char path[PATH_MAX];
    int rc, missing = 0;
    if (holders || (argc == 3 && strcmp(argv[1], "--locks") == 0)) {
        rc = resolve(argv[2], path, &missing);
        if (rc == ULA_EXIT_POLICY) fprintf(stderr, "SECURITY_DENY: only package manager locks, /run/lock, sound, graphics, video and USB serial devices\n");
        if (rc == ULA_EXIT_UNAVAIL) fprintf(stderr, "UNAVAILABLE: the path is in a directory only root can enter\n");
        if (rc != ULA_EXIT_OK) return rc;
        if (base_seccomp() != 0) return ULA_EXIT_UNAVAIL;
        if (missing) {
            char shown[256];
            clean(path, shown, sizeof(shown));
            printf("%s path=%s none (no such file)\n", holders ? "HOLDER" : "LOCK", shown);
        } else if (holders) {
            rc = report_holders(path);
        } else {
            rc = confine() == 0 ? report_locks(path) : ULA_EXIT_UNAVAIL;
        }
    } else if (argc == 2 && strcmp(argv[1], "--dstate") == 0) {
        if (base_seccomp() != 0 || confine() != 0) return ULA_EXIT_UNAVAIL;
        rc = report_dstate();
    } else if ((argc == 2 || argc == 3) && strcmp(argv[1], "--psi") == 0) {
        if (argc == 3) {
            if (strncmp(argv[2], "/sys/fs/cgroup/", 15) != 0 || ula_has_path_traversal(argv[2])) {
                fprintf(stderr, "SECURITY_DENY: only cgroups under /sys/fs/cgroup/\n");
                return ULA_EXIT_POLICY;
            }
            if (strlen(argv[2]) >= PATH_MAX) return ULA_EXIT_USAGE;
        }
        if (base_seccomp() != 0 || confine() != 0) return ULA_EXIT_UNAVAIL;
        rc = report_psi(argc == 3 ? argv[2] : NULL);
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
