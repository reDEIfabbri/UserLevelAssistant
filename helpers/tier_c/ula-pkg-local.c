/* ula-pkg-local: inspect and install a locally built package archive
 * (.deb or Arch .pkg.tar.*) as root, via ula-tierc-broker only.
 *
 * Installing a package runs its maintainer scripts as root, so no static
 * check can make an arbitrary package safe; the boundary is the operator's
 * approval (ulad always asks for this helper). This helper makes that
 * approval meaningful and binding:
 *   - inspect copies the archive into a root-owned staging directory,
 *     hashes it, lists it with dpkg-deb / bsdtar running as nobody, and
 *     prints the package metadata, a file summary and the full text of every
 *     install script, so the operator approves something they could read;
 *   - install takes that SHA-256 and refuses if the archive changed since;
 *   - both refuse setuid/setgid files (an AI-built setuid binary would give
 *     the AI root long after the one approved install) and files in
 *     protected paths (sudoers, polkit, PAM, ULA's own files);
 *   - the install runs offline (no proxy, empty network namespace) and
 *     never resolves dependencies over the network: apt-get --no-download
 *     refuses up front when dependencies are missing (unlike dpkg -i, which
 *     would leave the package half-configured).
 * The scriptlet text scan is a tripwire only (base64 defeats it).
 */
#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_pkg.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_ARCHIVE_BYTES (1024LL * 1024 * 1024)
#define LIST_BUF (1024 * 1024)
#define SCRIPT_SHOW_BYTES (16 * 1024)
#define NOBODY_UID 65534L
/* snprintf that reports truncation (also keeps -Wformat-truncation quiet) */
#define FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

enum fmt { FMT_DEB, FMT_PACMAN };

struct ctx {
    int test_mode;          /* euid != 0: test overrides honoured */
    const char *roots[4];   /* allowed archive directories */
    char stage_dir[PATH_MAX];
    char bin_dir[PATH_MAX]; /* where apt-get / pacman live */
    uid_t owner_uid;        /* required owner of the archive */
    long parse_uid;         /* uid for archive tools (nobody), -1 = keep */
};

/* BLOCK and SCRIPT lines go here first so the summary prints above them. */
static FILE *detail;

struct report {
    char name[128], version[128], arch[64];
    char depends[1024];
    int files, setuid, etc_files, units, modules, udev, blocked_paths;
    int scripts, script_hits;
    char first_block[512];
};

static void usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-pkg-local inspect <archive.deb|archive.pkg.tar.{zst,xz,gz}>\n"
        "  ula-pkg-local install --sha256 <hex> <archive>\n"
        "Archives must be regular files owned by ula under /home/ula, /tmp/ula-work\n"
        "or /var/lib/ula/workspace. Run inspect first; install takes the SHA-256\n"
        "it printed.\n");
}

static int has_suffix(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}

static int archive_format(const char *path, enum fmt *f, const char **ext) {
    static const char *const pac[] = { ".pkg.tar.zst", ".pkg.tar.xz", ".pkg.tar.gz", ".pkg.tar", NULL };
    if (has_suffix(path, ".deb")) {
        *f = FMT_DEB;
        *ext = ".deb";
        return 1;
    }
    for (size_t i = 0; pac[i]; i++) {
        if (has_suffix(path, pac[i])) {
            *f = FMT_PACMAN;
            *ext = pac[i];
            return 1;
        }
    }
    return 0;
}

static int init_ctx(struct ctx *c) {
    memset(c, 0, sizeof(*c));
    c->test_mode = geteuid() != 0;
    if (c->test_mode) {
        const char *r = getenv("ULA_TEST_PKG_LOCAL_ROOT");
        const char *st = getenv("ULA_TEST_PKG_LOCAL_STAGE");
        const char *bd = getenv("ULA_TEST_PKG_BIN_DIR");
        if (!r || !st) {
            fprintf(stderr, "ula-pkg-local runs as root via ula-tierc-broker (tests: set ULA_TEST_PKG_LOCAL_ROOT/_STAGE)\n");
            return ULA_EXIT_UNAVAIL;
        }
        c->roots[0] = r;
        snprintf(c->stage_dir, sizeof(c->stage_dir), "%s", st);
        snprintf(c->bin_dir, sizeof(c->bin_dir), "%s", bd && bd[0] ? bd : "/usr/bin");
        c->owner_uid = getuid();
        c->parse_uid = -1;
    } else {
        c->roots[0] = "/home/ula";
        c->roots[1] = "/tmp/ula-work";
        c->roots[2] = "/var/lib/ula/workspace"; /* ulad's ULA_FS_WRITE_ROOT */
        snprintf(c->stage_dir, sizeof(c->stage_dir), "/var/cache/ula/pkg-local");
        snprintf(c->bin_dir, sizeof(c->bin_dir), "/usr/bin");
        struct passwd *pw = getpwnam("ula");
        if (!pw) {
            fprintf(stderr, "user ula not found\n");
            return ULA_EXIT_UNAVAIL;
        }
        c->owner_uid = pw->pw_uid;
        c->parse_uid = NOBODY_UID;
    }
    return ULA_EXIT_OK;
}

static int under_root(const struct ctx *c, const char *real) {
    for (size_t i = 0; i < 4 && c->roots[i]; i++) {
        char rr[PATH_MAX];
        if (!realpath(c->roots[i], rr)) continue;
        size_t n = strlen(rr);
        if (strncmp(real, rr, n) == 0 && real[n] == '/') return 1;
    }
    return 0;
}

/* Copies the archive into the staging dir (0711 root; file 0644: the
 * contents are not secret, and the parse tools run as nobody) and returns
 * its SHA-256. The source is opened O_NOFOLLOW and must be a regular,
 * single-link file owned by ula, so a link cannot smuggle in another file. */
static int stage_archive(const struct ctx *c, const char *arg, enum fmt *f, char *staged, size_t staged_sz,
                         char sha[65], char *base, size_t base_sz) {
    const char *ext;
    if (!archive_format(arg, f, &ext)) {
        fprintf(stderr, "not a package archive (.deb or .pkg.tar.*): %s\n", arg);
        return ULA_EXIT_USAGE;
    }
    char real[PATH_MAX];
    if (!realpath(arg, real) || !under_root(c, real)) {
        fprintf(stderr, "archive must be under an allowed build directory: %s\n", arg);
        return ULA_EXIT_USAGE;
    }
    /* O_PATH first: nothing is really opened (no FIFO hang, no device
     * open side effects) until the inode is known to be a regular file
     * owned by the build user. A directory component swapped for a symlink
     * after realpath() can only point at another file that user owns. */
    int pfd = open(real, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if (pfd < 0) {
        fprintf(stderr, "cannot open %s: %s\n", real, strerror(errno));
        return ULA_EXIT_USAGE;
    }
    struct stat st;
    if (fstat(pfd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_uid != c->owner_uid ||
        st.st_size <= 0 || st.st_size > MAX_ARCHIVE_BYTES) {
        fprintf(stderr, "archive must be a regular single-link file owned by the build user, 1 B..1 GiB\n");
        close(pfd);
        return ULA_EXIT_USAGE;
    }
    char fdpath[64];
    snprintf(fdpath, sizeof(fdpath), "/proc/self/fd/%d", pfd);
    int in = open(fdpath, O_RDONLY | O_CLOEXEC);
    close(pfd);
    if (in < 0) {
        fprintf(stderr, "cannot open %s: %s\n", real, strerror(errno));
        return ULA_EXIT_USAGE;
    }
    const char *slash = strrchr(real, '/');
    if (!FMT_OK(base, base_sz, "%s", slash ? slash + 1 : real)) base[base_sz - 1] = '\0';
    for (char *p = base; *p; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '.' || *p == '_' || *p == '-' || *p == '+' || *p == ':')) *p = '_';
    }

    (void)mkdir(c->stage_dir, 0711);
    struct stat sd;
    if (lstat(c->stage_dir, &sd) != 0 || !S_ISDIR(sd.st_mode) || (sd.st_mode & 022) ||
        (!c->test_mode && sd.st_uid != 0)) {
        fprintf(stderr, "staging directory %s must be a root-owned directory not writable by others\n", c->stage_dir);
        close(in);
        return ULA_EXIT_UNAVAIL;
    }
    char tmp[PATH_MAX];
    if (!FMT_OK(tmp, sizeof(tmp), "%s/.incoming-XXXXXX", c->stage_dir)) {
        close(in);
        return ULA_EXIT_USAGE;
    }
    int out = mkstemp(tmp);
    if (out < 0) {
        fprintf(stderr, "cannot create staging file in %s: %s\n", c->stage_dir, strerror(errno));
        close(in);
        return ULA_EXIT_ERR;
    }
    char buf[65536];
    ssize_t n;
    long long total = 0;
    int ok = 1;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        total += n;
        if (total > MAX_ARCHIVE_BYTES || write(out, buf, (size_t)n) != n) {
            ok = 0;
            break;
        }
    }
    if (n < 0) ok = 0;
    close(in);
    if (fchmod(out, 0644) != 0 || close(out) != 0) ok = 0;
    if (!ok) {
        unlink(tmp);
        fprintf(stderr, "copy failed\n");
        return ULA_EXIT_ERR;
    }

    char sum_out[256];
    char *sum_argv[] = { "sha256sum", tmp, NULL };
    if (ula_exec_capture("/usr/bin/sha256sum", sum_argv, sum_out, sizeof(sum_out), -1) != 0 ||
        strlen(sum_out) < 64) {
        unlink(tmp);
        fprintf(stderr, "sha256sum failed\n");
        return ULA_EXIT_UNAVAIL;
    }
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)sum_out[i])) {
            unlink(tmp);
            return ULA_EXIT_ERR;
        }
        sha[i] = (char)tolower((unsigned char)sum_out[i]);
    }
    sha[64] = '\0';
    if (!FMT_OK(staged, staged_sz, "%s/%s%s", c->stage_dir, sha, ext) || rename(tmp, staged) != 0) {
        unlink(tmp);
        return ULA_EXIT_ERR;
    }
    return ULA_EXIT_OK;
}

/* ---- inspection ------------------------------------------------------- */

static const char *const protected_prefixes[] = {
    "etc/sudoers", "etc/sudo.conf", "etc/doas.conf", "etc/polkit-1/", "etc/pam.d/", "etc/security/",
    "etc/shadow", "etc/gshadow", "etc/passwd", "etc/group", "etc/ld.so.preload", "etc/ula/",
    "etc/nftables", "etc/udev/rules.d/90-ula", "etc/systemd/system/ulad", "etc/systemd/system/ula-",
    "usr/lib/systemd/system/ulad", "usr/lib/systemd/system/ula-", "lib/systemd/system/ulad",
    "lib/systemd/system/ula-", "usr/local/libexec/ula/", "usr/local/sbin/ula", "var/lib/ula/",
    "var/log/ula/", "root/", NULL
};

/* Tripwire only: an install script can hide all of these trivially. */
static const char *const script_markers[] = {
    "secrets.vault", "secrets.bind", "config-history.git", "/etc/sudoers", "polkit-1", "/etc/shadow",
    "ulad.service", "ula-tierc", "ula-worker", "/dev/tcp/", "/dev/udp/", "/var/lib/ula", NULL
};

static void normalize_path(const char *in, char *out, size_t out_sz) {
    while (in[0] == '.' && in[1] == '/') in += 2;
    while (in[0] == '/') in++;
    snprintf(out, out_sz, "%s", in);
    char *arrow = strstr(out, " -> ");
    if (arrow) *arrow = '\0';
    arrow = strstr(out, " link to ");
    if (arrow) *arrow = '\0';
}

/* Field n (0-based) of a whitespace-separated line; returns pointer to the
 * rest of the line from field n on. */
static const char *field_from(const char *line, int n) {
    const char *p = line;
    for (int i = 0; i < n; i++) {
        while (*p && !isspace((unsigned char)*p)) p++;
        while (*p && isspace((unsigned char)*p)) p++;
    }
    return p;
}

static void note_block(struct report *r, const char *why) {
    r->blocked_paths++;
    if (r->first_block[0] == '\0') {
        size_t l = strlen(why);
        if (l >= sizeof(r->first_block)) l = sizeof(r->first_block) - 1;
        memcpy(r->first_block, why, l);
        r->first_block[l] = '\0';
    }
}

static int protected_path(const char *path) {
    for (size_t i = 0; protected_prefixes[i]; i++) {
        if (strncmp(path, protected_prefixes[i], strlen(protected_prefixes[i])) == 0) return 1;
    }
    return 0;
}

static void check_entry(struct report *r, const char *mode, const char *path) {
    if (!path[0] || strcmp(path, ".") == 0) return;
    if (path[0] == '.' && path[1] == 'P' ) return; /* .PKGINFO, .BUILDINFO, .MTREE */
    if (strcmp(path, ".INSTALL") == 0 || strcmp(path, ".BUILDINFO") == 0 || strcmp(path, ".MTREE") == 0) return;
    if (mode[0] != 'd') r->files++;
    char why[1200];
    if ((strlen(mode) >= 7 && (mode[3] == 's' || mode[3] == 'S' || mode[6] == 's' || mode[6] == 'S'))) {
        r->setuid++;
        snprintf(why, sizeof(why), "setuid/setgid file %s (%s)", path, mode);
        note_block(r, why);
        fprintf(detail, "BLOCK setuid path=/%s mode=%s\n", path, mode);
    }
    if (strstr(path, "../") || strcmp(path, "..") == 0 || has_suffix(path, "/..")) {
        snprintf(why, sizeof(why), "path traversal %s", path);
        note_block(r, why);
        fprintf(detail, "BLOCK traversal path=%s\n", path);
    }
    if (protected_path(path)) {
        snprintf(why, sizeof(why), "file in protected path /%s", path);
        note_block(r, why);
        fprintf(detail, "BLOCK protected path=/%s\n", path);
    }
    if (strncmp(path, "etc/", 4) == 0 && mode[0] != 'd') r->etc_files++;
    if ((strstr(path, "systemd/system/") || strstr(path, "systemd/user/")) && mode[0] != 'd') r->units++;
    if (strstr(path, ".ko") || strncmp(path, "usr/src/", 8) == 0) {
        if (mode[0] != 'd') r->modules++;
    }
    if (strstr(path, "udev/rules.d/") && mode[0] != 'd') r->udev++;
}

/* Resolves a symlink target lexically against the link's directory, giving a
 * root-relative path without "." / ".." parts ("" = the root itself). */
static void resolve_link(const char *link_path, const char *target, char *out, size_t out_sz) {
    char joined[2048];
    if (target[0] == '/') {
        snprintf(joined, sizeof(joined), "%s", target);
    } else {
        const char *slash = strrchr(link_path, '/');
        int dir_len = slash ? (int)(slash - link_path) : 0;
        snprintf(joined, sizeof(joined), "%.*s/%s", dir_len, link_path, target);
    }
    size_t o = 0;
    out[0] = '\0';
    char *save = NULL;
    for (char *seg = strtok_r(joined, "/", &save); seg; seg = strtok_r(NULL, "/", &save)) {
        if (strcmp(seg, ".") == 0) continue;
        if (strcmp(seg, "..") == 0) {
            char *last = strrchr(out, '/');
            o = last ? (size_t)(last - out) : 0;
            out[o] = '\0';
            continue;
        }
        size_t l = strlen(seg);
        if (o + l + 2 >= out_sz) break;
        if (o) out[o++] = '/';
        memcpy(out + o, seg, l);
        o += l;
        out[o] = '\0';
    }
}

#define MAX_LINKS 4096

static void scan_listing(struct report *r, char *listing, enum fmt f) {
    /* dpkg-deb -c: mode owner/group size date time path
     * bsdtar -tv:  mode links owner group size month day time|year path */
    int skip = (f == FMT_DEB) ? 5 : 8;
    char **links = calloc(MAX_LINKS, sizeof(char *));
    size_t nlinks = 0;
    char *copy = strdup(listing);
    char *save = NULL;
    /* Pass 1: symlinks. One into a protected path, or one that other entries
     * are unpacked through, would get files past the path checks below. */
    for (char *line = copy ? strtok_r(copy, "\n", &save) : NULL; line; line = strtok_r(NULL, "\n", &save)) {
        if (line[0] != 'l') continue;
        const char *rest = field_from(line, skip);
        const char *arrow = strstr(rest, " -> ");
        if (!arrow) continue;
        char path[1024], resolved[1024], why[2200];
        normalize_path(rest, path, sizeof(path));
        resolve_link(path, arrow + 4, resolved, sizeof(resolved));
        if (protected_path(resolved) || resolved[0] == '\0') {
            snprintf(why, sizeof(why), "symlink /%s points into protected path /%s", path, resolved);
            note_block(r, why);
            fprintf(detail, "BLOCK symlink path=/%s target=/%s\n", path, resolved);
        }
        if (links && nlinks < MAX_LINKS) links[nlinks++] = strdup(path);
    }
    free(copy);
    save = NULL;
    for (char *line = strtok_r(listing, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char mode[16];
        if (sscanf(line, "%15s", mode) != 1) continue;
        char path[1024];
        normalize_path(field_from(line, skip), path, sizeof(path));
        check_entry(r, mode, path);
        for (size_t i = 0; i < nlinks; i++) {
            size_t l = links[i] ? strlen(links[i]) : 0;
            if (l && strncmp(path, links[i], l) == 0 && path[l] == '/') {
                char why[2200];
                snprintf(why, sizeof(why), "/%s is unpacked through the symlink /%s", path, links[i]);
                note_block(r, why);
                fprintf(detail, "BLOCK through-symlink path=/%s link=/%s\n", path, links[i]);
                break;
            }
        }
    }
    for (size_t i = 0; i < nlinks; i++) free(links[i]);
    free(links);
}

static void show_script(struct report *r, const char *name, const char *text, size_t len) {
    r->scripts++;
    int lines = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') lines++;
    }
    fprintf(detail, "SCRIPT name=%s bytes=%zu lines=%d\n", name, len, lines);
    for (size_t i = 0; script_markers[i]; i++) {
        if (memmem(text, len, script_markers[i], strlen(script_markers[i]))) {
            r->script_hits++;
            fprintf(detail, "BLOCK script=%s mentions=\"%s\"\n", name, script_markers[i]);
            char why[256];
            snprintf(why, sizeof(why), "%s mentions %s", name, script_markers[i]);
            note_block(r, why);
        }
    }
    size_t shown = len < SCRIPT_SHOW_BYTES ? len : SCRIPT_SHOW_BYTES;
    fprintf(detail, "---- begin %s ----\n", name);
    const char *p = text;
    const char *end = text + shown;
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t l = nl ? (size_t)(nl - p) : (size_t)(end - p);
        fprintf(detail, "| ");
        for (size_t i = 0; i < l; i++) {
            unsigned char ch = (unsigned char)p[i];
            fputc((ch >= 0x20 && ch < 0x7f) || ch == '\t' ? ch : '?', detail);
        }
        fputc('\n', detail);
        p += l + (nl ? 1 : 0);
    }
    if (shown < len) fprintf(detail, "| ... (%zu more bytes not shown)\n", len - shown);
    fprintf(detail, "---- end %s ----\n", name);
}

static void control_field(const char *ctrl, const char *key, char *out, size_t out_sz) {
    size_t kl = strlen(key);
    const char *p = ctrl;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0) {
            const char *v = p + kl;
            while (*v == ' ' || *v == '\t') v++;
            const char *e = strchr(v, '\n');
            size_t l = e ? (size_t)(e - v) : strlen(v);
            if (l >= out_sz) l = out_sz - 1;
            memcpy(out, v, l);
            out[l] = '\0';
            return;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

static void pkginfo_depends(const char *info, char *out, size_t out_sz) {
    size_t pos = 0;
    out[0] = '\0';
    const char *p = info;
    while (p && *p) {
        if (strncmp(p, "depend = ", 9) == 0) {
            const char *v = p + 9;
            const char *e = strchr(v, '\n');
            size_t l = e ? (size_t)(e - v) : strlen(v);
            if (pos + l + 2 < out_sz) {
                if (pos) out[pos++] = ',';
                memcpy(out + pos, v, l);
                pos += l;
                out[pos] = '\0';
            }
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

static int rm_cb(const char *path, const struct stat *sb, int flag, struct FTW *ftw) {
    (void)sb; (void)flag; (void)ftw;
    return remove(path);
}

static int inspect_deb(const struct ctx *c, const char *staged, struct report *r) {
    const char *dpkg_deb = "/usr/bin/dpkg-deb";
    if (access(dpkg_deb, X_OK) != 0) {
        fprintf(stderr, "dpkg-deb not installed\n");
        return ULA_EXIT_UNAVAIL;
    }
    char *ctrl = calloc(1, 65536);
    char *list = calloc(1, LIST_BUF);
    if (!ctrl || !list) return ULA_EXIT_ERR;
    char *f_argv[] = { "dpkg-deb", "-f", (char *)staged, NULL };
    if (ula_exec_capture(dpkg_deb, f_argv, ctrl, 65536, c->parse_uid) != 0) {
        fprintf(stderr, "dpkg-deb could not read the control file\n");
        free(ctrl);
        free(list);
        return ULA_EXIT_USAGE;
    }
    control_field(ctrl, "Package:", r->name, sizeof(r->name));
    control_field(ctrl, "Version:", r->version, sizeof(r->version));
    control_field(ctrl, "Architecture:", r->arch, sizeof(r->arch));
    control_field(ctrl, "Depends:", r->depends, sizeof(r->depends));
    char *c_argv[] = { "dpkg-deb", "-c", (char *)staged, NULL };
    if (ula_exec_capture(dpkg_deb, c_argv, list, LIST_BUF, c->parse_uid) != 0) {
        fprintf(stderr, "dpkg-deb could not list the archive\n");
        free(ctrl);
        free(list);
        return ULA_EXIT_USAGE;
    }
    scan_listing(r, list, FMT_DEB);

    /* Extract the control area (as nobody) into a private temp dir. */
    char tmpd[PATH_MAX];
    if (!FMT_OK(tmpd, sizeof(tmpd), "%s/.ctrl-XXXXXX", c->stage_dir) || !mkdtemp(tmpd)) {
        free(ctrl);
        free(list);
        return ULA_EXIT_ERR;
    }
    if (c->parse_uid >= 0 && chown(tmpd, (uid_t)c->parse_uid, (gid_t)c->parse_uid) != 0) {
        rmdir(tmpd);
        free(ctrl);
        free(list);
        return ULA_EXIT_ERR;
    }
    char ctrl_dir[PATH_MAX];
    if (!FMT_OK(ctrl_dir, sizeof(ctrl_dir), "%s/c", tmpd)) ctrl_dir[0] = '\0';
    char *e_argv[] = { "dpkg-deb", "-e", (char *)staged, ctrl_dir, NULL };
    char dummy[256];
    int erc = ula_exec_capture(dpkg_deb, e_argv, dummy, sizeof(dummy), c->parse_uid);
    if (erc == 0) {
        static const char *const names[] = { "preinst", "postinst", "prerm", "postrm", "config", "triggers", NULL };
        for (size_t i = 0; names[i]; i++) {
            char p[PATH_MAX];
            if (!FMT_OK(p, sizeof(p), "%s/%s", ctrl_dir, names[i])) continue;
            int fd = open(p, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) continue;
            struct stat st;
            if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < 4 * 1024 * 1024) {
                char *t = malloc((size_t)st.st_size + 1);
                ssize_t got = t ? read(fd, t, (size_t)st.st_size) : -1;
                if (got >= 0) show_script(r, names[i], t, (size_t)got);
                free(t);
            }
            close(fd);
        }
    }
    (void)nftw(tmpd, rm_cb, 8, FTW_DEPTH | FTW_PHYS);
    free(ctrl);
    free(list);
    return erc == 0 ? ULA_EXIT_OK : ULA_EXIT_USAGE;
}

static int inspect_pacman(const struct ctx *c, const char *staged, struct report *r) {
    const char *bsdtar = "/usr/bin/bsdtar";
    if (access(bsdtar, X_OK) != 0) {
        fprintf(stderr, "bsdtar (libarchive) not installed\n");
        return ULA_EXIT_UNAVAIL;
    }
    char *info = calloc(1, 65536);
    char *list = calloc(1, LIST_BUF);
    char *script = calloc(1, 4 * 1024 * 1024);
    if (!info || !list || !script) return ULA_EXIT_ERR;
    int rc = ULA_EXIT_OK;
    char *i_argv[] = { "bsdtar", "-xOf", (char *)staged, ".PKGINFO", NULL };
    if (ula_exec_capture(bsdtar, i_argv, info, 65536, c->parse_uid) != 0 || !strstr(info, "pkgname = ")) {
        fprintf(stderr, "not a pacman package (no .PKGINFO)\n");
        rc = ULA_EXIT_USAGE;
        goto out;
    }
    control_field(info, "pkgname = ", r->name, sizeof(r->name));
    control_field(info, "pkgver = ", r->version, sizeof(r->version));
    control_field(info, "arch = ", r->arch, sizeof(r->arch));
    pkginfo_depends(info, r->depends, sizeof(r->depends));
    char *l_argv[] = { "bsdtar", "-tvf", (char *)staged, NULL };
    if (ula_exec_capture(bsdtar, l_argv, list, LIST_BUF, c->parse_uid) != 0) {
        fprintf(stderr, "bsdtar could not list the archive\n");
        rc = ULA_EXIT_USAGE;
        goto out;
    }
    int has_install = strstr(list, " .INSTALL\n") != NULL;
    scan_listing(r, list, FMT_PACMAN);
    if (has_install) {
        char *s_argv[] = { "bsdtar", "-xOf", (char *)staged, ".INSTALL", NULL };
        if (ula_exec_capture(bsdtar, s_argv, script, 4 * 1024 * 1024, c->parse_uid) == 0) {
            show_script(r, ".INSTALL", script, strlen(script));
        }
    }
out:
    free(info);
    free(list);
    free(script);
    return rc;
}

static int inspect(const struct ctx *c, const char *staged, enum fmt f, const char *base, const char *sha,
                   struct report *r) {
    memset(r, 0, sizeof(*r));
    printf("PKG_LOCAL_INSPECT archive=%s sha256=%s format=%s\n", base, sha, f == FMT_DEB ? "deb" : "pacman");
    char *dbuf = NULL;
    size_t dlen = 0;
    detail = open_memstream(&dbuf, &dlen);
    if (!detail) return ULA_EXIT_ERR;
    int rc = (f == FMT_DEB) ? inspect_deb(c, staged, r) : inspect_pacman(c, staged, r);
    fclose(detail);
    detail = NULL;
    if (rc != ULA_EXIT_OK) {
        free(dbuf);
        return rc;
    }
    printf("PACKAGE name=%s version=%s arch=%s\n", r->name[0] ? r->name : "?", r->version[0] ? r->version : "?",
           r->arch[0] ? r->arch : "?");
    printf("DEPENDS %s\n", r->depends[0] ? r->depends : "(none)");
    printf("FILES count=%d etc=%d systemd_units=%d kernel_modules_or_dkms=%d udev_rules=%d setuid=%d\n", r->files,
           r->etc_files, r->units, r->modules, r->udev, r->setuid);
    printf("SCRIPTS count=%d (they run as root during install; read them before approving)\n", r->scripts);
    fwrite(dbuf, 1, dlen, stdout);
    free(dbuf);
    return ULA_EXIT_OK;
}

/* ---- install ---------------------------------------------------------- */

static int do_install(const struct ctx *c, const char *staged, enum fmt f) {
    char bin[PATH_MAX];
    if (f == FMT_DEB) {
        if (!FMT_OK(bin, sizeof(bin), "%s/apt-get", c->bin_dir) || access(bin, X_OK) != 0) {
            fprintf(stderr, "apt-get not available for a .deb archive\n");
            return ULA_EXIT_UNAVAIL;
        }
        setenv("DEBIAN_FRONTEND", "noninteractive", 1);
        setenv("APT_LISTCHANGES_FRONTEND", "none", 1);
        setenv("NEEDRESTART_MODE", "a", 1);
        static char plan[262144];
        char *sim[] = { "apt-get", "install", "-s", "-y", "--no-download", (char *)staged, NULL };
        int src = ula_exec_capture(bin, sim, plan, sizeof(plan), -1);
        if (src != 0) {
            fprintf(stderr, "apt-get simulation failed (missing dependencies? install them with ula-pkg-install first)\n%s\n",
                    plan);
            return ULA_EXIT_ERR;
        }
        if (ula_pkg_plan_removes_essential(plan)) {
            fprintf(stderr, "SECURITY_DENY: installing this archive would remove an essential package\n");
            return ULA_EXIT_POLICY;
        }
        char *inst[] = { "apt-get", "install", "-y", "--no-download", (char *)staged, NULL };
        int irc = ula_exec_offline(bin, inst);
        if (irc == 126) return ULA_EXIT_UNAVAIL;
        return irc == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    if (!FMT_OK(bin, sizeof(bin), "%s/pacman", c->bin_dir) || access(bin, X_OK) != 0) {
        fprintf(stderr, "pacman not available for a .pkg.tar archive\n");
        return ULA_EXIT_UNAVAIL;
    }
    /* Offline: if a dependency is missing from the cache, pacman's download
     * fails before the transaction starts. Conflict questions default to No
     * under --noconfirm, so nothing installed is removed. */
    char *inst[] = { "pacman", "-U", "--noconfirm", "--needed", (char *)staged, NULL };
    int irc = ula_exec_offline(bin, inst);
    if (irc == 126) return ULA_EXIT_UNAVAIL;
    if (irc != 0) {
        fprintf(stderr, "pacman -U failed (missing dependencies? install them with ula-pkg-install first)\n");
        return ULA_EXIT_ERR;
    }
    return ULA_EXIT_OK;
}

static int valid_sha(const char *s) {
    if (!s || strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;
    if (argc < 3) {
        usage();
        return ULA_EXIT_USAGE;
    }
    const char *sub = argv[1];
    const char *want_sha = NULL;
    const char *archive = NULL;
    if (strcmp(sub, "inspect") == 0 && argc == 3) {
        archive = argv[2];
    } else if (strcmp(sub, "install") == 0 && argc == 5 && strcmp(argv[2], "--sha256") == 0) {
        want_sha = argv[3];
        archive = argv[4];
        if (!valid_sha(want_sha)) {
            fprintf(stderr, "--sha256 needs the 64-hex-digit hash printed by inspect\n");
            return ULA_EXIT_USAGE;
        }
    } else {
        usage();
        return ULA_EXIT_USAGE;
    }

    /* Nothing here needs the network: parsing is local, apt-get runs with
     * --no-download and installs happen in an empty network namespace. */
    ula_drop_proxy_env();

    struct ctx c;
    int rc = init_ctx(&c);
    if (rc != ULA_EXIT_OK) return rc;

    enum fmt f;
    char staged[PATH_MAX], sha[65], base[256];
    rc = stage_archive(&c, archive, &f, staged, sizeof(staged), sha, base, sizeof(base));
    if (rc != ULA_EXIT_OK) return rc;

    if (want_sha) {
        char lw[65];
        for (int i = 0; i < 65; i++) lw[i] = (char)tolower((unsigned char)want_sha[i]);
        if (strcmp(lw, sha) != 0) {
            fprintf(stderr, "SECURITY_DENY: archive changed since inspection (sha256 %s, approved %s)\n", sha, lw);
            unlink(staged);
            return ULA_EXIT_POLICY;
        }
    }

    struct report r;
    rc = inspect(&c, staged, f, base, sha, &r);
    if (rc == ULA_EXIT_OK && r.blocked_paths > 0) {
        fprintf(stderr, "SECURITY_DENY: %s%s\n", r.first_block, r.blocked_paths > 1 ? " (and more, see BLOCK lines)" : "");
        rc = ULA_EXIT_POLICY;
    }
    if (rc != ULA_EXIT_OK || !want_sha) {
        unlink(staged);
        if (rc == ULA_EXIT_OK) printf("PKG_LOCAL_INSPECT_OK archive=%s sha256=%s\n", base, sha);
        return rc;
    }

    rc = do_install(&c, staged, f);
    unlink(staged);
    if (rc == ULA_EXIT_OK) {
        printf("PKG_LOCAL_OK archive=%s sha256=%s name=%s version=%s status=installed scripts_network=none\n", base,
               sha, r.name, r.version);
    }
    return rc;
}
