/* ula-fw-install: install a device firmware file the AI obtained, via
 * ula-tierc-broker only.
 *
 * Firmware runs on a device, and most devices can read and write host
 * memory (DMA) unless an IOMMU confines them, so a malicious blob is close
 * to kernel code. No format check can tell good firmware from bad; the
 * boundary is the operator's approval (ulad always asks) plus provenance:
 * ulad shows whether ula-fetch downloaded this exact file, and from where.
 * This helper makes the approval binding and the change contained:
 *   - inspect copies the file into a root-owned staging directory, hashes
 *     it and reports its type, size and what it would shadow;
 *   - install takes that SHA-256 and refuses if the file changed since;
 *   - files go only into <firmware root>/updates/, which the kernel searches
 *     before the distribution's files and which no package owns: nothing
 *     the distribution installed is overwritten, and remove undoes it;
 *   - CPU microcode, AMD security-processor firmware and the Wi-Fi
 *     regulatory database are refused: those come from packages only.
 * ELF files are allowed (Qualcomm .mdt/.mbn firmware is ELF; the kernel
 * never runs firmware on the CPU); the type is reported instead.
 */
#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_pkg.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FW_BYTES (128LL * 1024 * 1024)
#define MAX_DEST_LEN 200
#define MAX_DEST_DEPTH 6
#define FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

struct ctx {
    int test_mode;
    const char *roots[4];
    char stage_dir[PATH_MAX];
    char fw_root[PATH_MAX];      /* resolved firmware root */
    char initramfs_tool[PATH_MAX]; /* test override, "" = detect */
    uid_t owner_uid;
    uid_t alt_owner_uid; /* ulad: files ula-fetch downloaded */
    int has_alt_owner;
};

static void usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-fw-install inspect --dest <rel-path> <file>\n"
        "  ula-fw-install install --sha256 <hex> --dest <rel-path> [--rebuild-initramfs] <file>\n"
        "  ula-fw-install remove --dest <rel-path> [--rebuild-initramfs]\n"
        "<rel-path> is the name the driver requests, e.g. iwlwifi-cc-a0-77.ucode or\n"
        "rtl_bt/rtl8761bu_fw.bin; the file goes to <firmware root>/updates/<rel-path>.\n");
}

static int init_ctx(struct ctx *c) {
    memset(c, 0, sizeof(*c));
    c->test_mode = geteuid() != 0;
    const char *fw = "/lib/firmware";
    if (c->test_mode) {
        const char *src = getenv("ULA_TEST_FW_SRC_ROOT");
        const char *st = getenv("ULA_TEST_FW_STAGE");
        const char *root = getenv("ULA_TEST_FW_ROOT");
        const char *tool = getenv("ULA_TEST_FW_INITRAMFS");
        if (!src || !st || !root) {
            fprintf(stderr, "ula-fw-install runs as root via ula-tierc-broker (tests: set ULA_TEST_FW_SRC_ROOT/_STAGE/_ROOT)\n");
            return ULA_EXIT_UNAVAIL;
        }
        c->roots[0] = src;
        snprintf(c->stage_dir, sizeof(c->stage_dir), "%s", st);
        if (tool) snprintf(c->initramfs_tool, sizeof(c->initramfs_tool), "%s", tool);
        fw = root;
        c->owner_uid = getuid();
    } else {
        c->roots[0] = "/home/ula";
        c->roots[1] = "/tmp/ula-work";
        c->roots[2] = "/var/lib/ula/workspace"; /* includes ula-fetch downloads */
        snprintf(c->stage_dir, sizeof(c->stage_dir), "/var/cache/ula/fw-stage");
        struct passwd *pw = getpwnam("ula");
        if (!pw) {
            fprintf(stderr, "user ula not found\n");
            return ULA_EXIT_UNAVAIL;
        }
        c->owner_uid = pw->pw_uid;
        pw = getpwnam("ulad");
        if (pw) {
            c->alt_owner_uid = pw->pw_uid;
            c->has_alt_owner = 1;
        }
    }
    if (!realpath(fw, c->fw_root)) {
        fprintf(stderr, "firmware directory %s missing\n", fw);
        return ULA_EXIT_UNAVAIL;
    }
    return ULA_EXIT_OK;
}

/* Firmware that must come from packages: CPU microcode (loaded into the
 * CPU itself), AMD PSP/SEV firmware, the signed Wi-Fi regulatory database. */
static const char *const blocked_prefixes[] = {
    "intel-ucode/", "amd-ucode/", "amd/", "regulatory.db", "updates/", NULL
};

static int valid_dest(const char *rel) {
    size_t len = strlen(rel);
    if (len == 0 || len > MAX_DEST_LEN || rel[len - 1] == '/') return 0;
    int depth = 1;
    int seg_start = 1;
    for (size_t i = 0; i < len; i++) {
        char ch = rel[i];
        if (ch == '/') {
            if (seg_start) return 0; /* empty segment or leading slash */
            depth++;
            seg_start = 1;
            continue;
        }
        if (seg_start && ch == '.') return 0; /* no ".", "..", hidden names */
        if (!(isalnum((unsigned char)ch) || ch == '.' || ch == '_' || ch == '-' || ch == '+')) return 0;
        seg_start = 0;
    }
    return depth <= MAX_DEST_DEPTH;
}

static int blocked_dest(const char *rel) {
    for (size_t i = 0; blocked_prefixes[i]; i++) {
        if (strncmp(rel, blocked_prefixes[i], strlen(blocked_prefixes[i])) == 0) return 1;
    }
    return 0;
}

static const char *file_type(const char *path) {
    unsigned char m[8] = { 0 };
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "unknown";
    ssize_t n = read(fd, m, sizeof(m));
    close(fd);
    if (n >= 4 && memcmp(m, "\x7f" "ELF", 4) == 0) return "elf";
    if (n >= 4 && memcmp(m, "\x28\xb5\x2f\xfd", 4) == 0) return "zstd";
    if (n >= 6 && memcmp(m, "\xfd" "7zXZ\0", 6) == 0) return "xz";
    if (n >= 2 && m[0] == 0x1f && m[1] == 0x8b) return "gzip";
    if (n >= 2 && m[0] == '#' && m[1] == '!') return "script-text";
    int text = n > 0;
    for (ssize_t i = 0; i < n; i++) {
        if (!(isprint(m[i]) || isspace(m[i]))) text = 0;
    }
    return text ? "text" : "data";
}

/* Opens <fw_root>/updates/<dir part of rel>, creating directories (0755)
 * and refusing symlinks on the way. Returns a dirfd or -1. */
static int open_dest_dir(const struct ctx *c, const char *rel, int create, const char **leaf) {
    int dfd = open(c->fw_root, O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (dfd < 0) return -1;
    char buf[MAX_DEST_LEN + 16];
    snprintf(buf, sizeof(buf), "updates/%s", rel);
    char *p = buf;
    char *slash;
    while ((slash = strchr(p, '/')) != NULL) {
        *slash = '\0';
        if (create && mkdirat(dfd, p, 0755) != 0 && errno != EEXIST) {
            close(dfd);
            return -1;
        }
        int next = openat(dfd, p, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(dfd);
        if (next < 0) return -1;
        dfd = next;
        p = slash + 1;
    }
    *leaf = rel + (p - buf) - strlen("updates/");
    return dfd;
}

static int same_content(int a, int b) {
    char ba[65536], bb[65536];
    for (;;) {
        ssize_t na = read(a, ba, sizeof(ba));
        if (na < 0) return 0;
        ssize_t got = 0;
        while (got < na) {
            ssize_t nb = read(b, bb + got, (size_t)(na - got));
            if (nb <= 0) return 0;
            got += nb;
        }
        if (na == 0) return read(b, bb, 1) == 0;
        if (memcmp(ba, bb, (size_t)na) != 0) return 0;
    }
}

/* What is at the destination now: 0 nothing, 1 same content as staged,
 * 2 another regular file (written by ULA earlier), -1 something unsafe. */
static int dest_state(const struct ctx *c, const char *rel, const char *staged) {
    const char *leaf = NULL;
    int dfd = open_dest_dir(c, rel, 0, &leaf);
    if (dfd < 0) return 0;
    struct stat st;
    int rc;
    if (fstatat(dfd, leaf, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        rc = 0;
    } else if (!S_ISREG(st.st_mode)) {
        rc = -1;
    } else {
        char dpath[64];
        snprintf(dpath, sizeof(dpath), "/proc/self/fd/%d", dfd);
        int rdir = open(dpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        int cur = rdir >= 0 ? openat(rdir, leaf, O_RDONLY | O_NOFOLLOW | O_CLOEXEC) : -1;
        int stg = open(staged, O_RDONLY | O_CLOEXEC);
        rc = (cur >= 0 && stg >= 0 && same_content(cur, stg)) ? 1 : 2;
        if (cur >= 0) close(cur);
        if (stg >= 0) close(stg);
        if (rdir >= 0) close(rdir);
    }
    close(dfd);
    return rc;
}

/* The distribution file this one shadows, if any (plain or compressed). */
static void shadowed(const struct ctx *c, const char *rel, char *out, size_t out_sz) {
    static const char *const sfx[] = { "", ".zst", ".xz", NULL };
    snprintf(out, out_sz, "none");
    for (size_t i = 0; sfx[i]; i++) {
        char p[PATH_MAX + MAX_DEST_LEN + 8];
        struct stat st;
        if (FMT_OK(p, sizeof(p), "%s/%s%s", c->fw_root, rel, sfx[i]) && lstat(p, &st) == 0) {
            if (!FMT_OK(out, out_sz, "%s", p)) out[0] = '\0';
            return;
        }
    }
}

static int write_dest(const struct ctx *c, const char *rel, const char *staged) {
    const char *leaf = NULL;
    int dfd = open_dest_dir(c, rel, 1, &leaf);
    if (dfd < 0) {
        fprintf(stderr, "cannot create %s/updates/ directories for %s: %s\n", c->fw_root, rel, strerror(errno));
        return ULA_EXIT_ERR;
    }
    /* open_dest_dir returned an O_PATH fd; reopen it for *at() writes. */
    char dpath[64];
    snprintf(dpath, sizeof(dpath), "/proc/self/fd/%d", dfd);
    int wdir = open(dpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    close(dfd);
    if (wdir < 0) return ULA_EXIT_ERR;
    char tmp[64];
    snprintf(tmp, sizeof(tmp), ".ula-fw-%ld", (long)getpid());
    int out = openat(wdir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    int in = open(staged, O_RDONLY | O_CLOEXEC);
    int ok = out >= 0 && in >= 0;
    char buf[65536];
    ssize_t n = 0;
    while (ok && (n = read(in, buf, sizeof(buf))) > 0) {
        if (write(out, buf, (size_t)n) != n) ok = 0;
    }
    if (n < 0) ok = 0;
    if (in >= 0) close(in);
    if (out >= 0) {
        if (fchmod(out, 0644) != 0 || fsync(out) != 0) ok = 0;
        if (close(out) != 0) ok = 0;
    }
    if (ok && renameat(wdir, tmp, wdir, leaf) != 0) ok = 0;
    if (!ok) {
        (void)unlinkat(wdir, tmp, 0);
        fprintf(stderr, "writing %s/updates/%s failed: %s\n", c->fw_root, rel, strerror(errno));
    }
    close(wdir);
    return ok ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

static const char *rebuild_initramfs(const struct ctx *c) {
    if (c->test_mode) {
        if (!c->initramfs_tool[0]) return "unavailable";
        char *argv[] = { (char *)c->initramfs_tool, NULL };
        return ula_exec_status(c->initramfs_tool, argv) == 0 ? "updated" : "failed";
    }
    if (access("/usr/sbin/update-initramfs", X_OK) == 0) {
        char *argv[] = { "update-initramfs", "-u", "-k", "all", NULL };
        return ula_exec_status("/usr/sbin/update-initramfs", argv) == 0 ? "updated" : "failed";
    }
    if (access("/usr/bin/mkinitcpio", X_OK) == 0) {
        char *argv[] = { "mkinitcpio", "-P", NULL };
        return ula_exec_status("/usr/bin/mkinitcpio", argv) == 0 ? "updated" : "failed";
    }
    if (access("/usr/bin/dracut", X_OK) == 0) {
        char *argv[] = { "dracut", "--regenerate-all", "--force", NULL };
        return ula_exec_status("/usr/bin/dracut", argv) == 0 ? "updated" : "failed";
    }
    return "unavailable";
}

static int valid_sha(const char *s) {
    if (!s || strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

static int cmd_remove(const struct ctx *c, const char *rel, int initramfs) {
    const char *leaf = NULL;
    int dfd = open_dest_dir(c, rel, 0, &leaf);
    struct stat st;
    if (dfd < 0 || fstatat(dfd, leaf, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (dfd >= 0) close(dfd);
        printf("FW_REMOVED dest=%s/updates/%s status=absent\n", c->fw_root, rel);
        return ULA_EXIT_OK;
    }
    char dpath[64];
    snprintf(dpath, sizeof(dpath), "/proc/self/fd/%d", dfd);
    int wdir = open(dpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    close(dfd);
    if (wdir < 0 || !S_ISREG(st.st_mode) || unlinkat(wdir, leaf, 0) != 0) {
        fprintf(stderr, "cannot remove %s/updates/%s\n", c->fw_root, rel);
        if (wdir >= 0) close(wdir);
        return ULA_EXIT_ERR;
    }
    close(wdir);
    const char *ir = initramfs ? rebuild_initramfs(c) : "not-requested";
    printf("FW_REMOVED dest=%s/updates/%s status=removed initramfs=%s\n", c->fw_root, rel, ir);
    return strcmp(ir, "failed") == 0 ? ULA_EXIT_ERR : ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;
    ula_drop_proxy_env();
    if (argc < 2) {
        usage();
        return ULA_EXIT_USAGE;
    }
    const char *sub = argv[1];
    const char *dest = NULL, *want_sha = NULL, *src = NULL;
    int initramfs = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--dest") == 0 && i + 1 < argc) {
            dest = argv[++i];
        } else if (strcmp(argv[i], "--sha256") == 0 && i + 1 < argc) {
            want_sha = argv[++i];
        } else if (strcmp(argv[i], "--rebuild-initramfs") == 0) {
            initramfs = 1;
        } else if (argv[i][0] != '-' && !src) {
            src = argv[i];
        } else {
            usage();
            return ULA_EXIT_USAGE;
        }
    }
    int is_inspect = strcmp(sub, "inspect") == 0, is_install = strcmp(sub, "install") == 0,
        is_remove = strcmp(sub, "remove") == 0;
    if (!dest || !(is_inspect || is_install || is_remove) || (is_remove ? (src || want_sha) : !src) ||
        (is_inspect && (want_sha || initramfs)) || (is_install && !want_sha)) {
        usage();
        return ULA_EXIT_USAGE;
    }
    if (want_sha && !valid_sha(want_sha)) {
        fprintf(stderr, "--sha256 needs the 64-hex-digit hash printed by inspect\n");
        return ULA_EXIT_USAGE;
    }
    if (!valid_dest(dest)) {
        fprintf(stderr, "invalid --dest %s (relative path of [A-Za-z0-9._+-] segments, no leading dots)\n", dest);
        return ULA_EXIT_USAGE;
    }
    if (blocked_dest(dest)) {
        fprintf(stderr, "SECURITY_DENY: %s must come from a distribution package (CPU microcode, AMD PSP "
                        "firmware and regulatory.db are never installed by ULA)\n", dest);
        return ULA_EXIT_POLICY;
    }

    struct ctx c;
    int rc = init_ctx(&c);
    if (rc != ULA_EXIT_OK) return rc;
    if (is_remove) return cmd_remove(&c, dest, initramfs);

    struct ula_stage_req rq = {
        .roots = c.roots,
        .owner_uid = c.owner_uid,
        .alt_owner_uid = c.alt_owner_uid,
        .has_alt_owner = c.has_alt_owner,
        .stage_dir = c.stage_dir,
        .stage_must_be_root = !c.test_mode,
        .ext = ".fw",
        .max_bytes = MAX_FW_BYTES,
    };
    char staged[PATH_MAX], sha[65], base[256];
    rc = ula_stage_copy(&rq, src, staged, sizeof(staged), sha, base, sizeof(base));
    if (rc != ULA_EXIT_OK) return rc;

    if (want_sha) {
        char lw[65];
        for (int i = 0; i < 65; i++) lw[i] = (char)tolower((unsigned char)want_sha[i]);
        if (strcmp(lw, sha) != 0) {
            fprintf(stderr, "SECURITY_DENY: file changed since inspection (sha256 %s, approved %s)\n", sha, lw);
            unlink(staged);
            return ULA_EXIT_POLICY;
        }
    }

    struct stat st;
    long long size = stat(staged, &st) == 0 ? (long long)st.st_size : -1;
    int ds = dest_state(&c, dest, staged);
    if (ds < 0) {
        fprintf(stderr, "SECURITY_DENY: %s/updates/%s exists and is not a regular file\n", c.fw_root, dest);
        unlink(staged);
        return ULA_EXIT_POLICY;
    }
    char shadow[PATH_MAX + MAX_DEST_LEN + 8];
    shadowed(&c, dest, shadow, sizeof(shadow));
    const char *status = ds == 0 ? "new" : ds == 1 ? "same" : "replaces-earlier-ula-file";

    if (is_inspect) {
        printf("FW_INSPECT src=%s sha256=%s size=%lld type=%s\n", base, sha, size, file_type(staged));
        printf("FW_TARGET dest=%s/updates/%s status=%s shadows=%s\n", c.fw_root, dest, status, shadow);
        printf("FW_INSPECT_OK src=%s sha256=%s\n", base, sha);
        unlink(staged);
        return ULA_EXIT_OK;
    }

    if (ds != 1) rc = write_dest(&c, dest, staged);
    unlink(staged);
    if (rc != ULA_EXIT_OK) return rc;
    const char *ir = initramfs ? rebuild_initramfs(&c) : "not-requested";
    printf("FW_OK dest=%s/updates/%s sha256=%s status=%s shadows=%s initramfs=%s\n", c.fw_root, dest, sha,
           ds == 1 ? "unchanged" : "installed", shadow, ir);
    if (strcmp(ir, "failed") == 0) {
        fprintf(stderr, "firmware installed, but rebuilding the initramfs failed\n");
        return ULA_EXIT_ERR;
    }
    if (initramfs && strcmp(ir, "unavailable") == 0) {
        fprintf(stderr, "firmware installed; no initramfs tool (update-initramfs, mkinitcpio, dracut) found\n");
        return ULA_EXIT_UNAVAIL;
    }
    return ULA_EXIT_OK;
}
