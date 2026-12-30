/* ula-fs-diag: what is on a block device and is it healthy, from its headers.
 *
 * --probe / --superblock need CAP_DAC_READ_SEARCH to open the node, which as
 * such would give access to all data on it. So one process reads and another
 * decodes:
 *   - the reader child has no capability left, only the open device. Its
 *     seccomp filter allows pread64() on that fd up to offset 1 MiB, write()
 *     to a pipe, and exit.
 *   - the parent drops all capabilities and the device before it decodes the
 *     headers, which whoever wrote the disk controls. It can read /sys only.
 * --raid and --lvm read /sys and need no capability. */
#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_signatures.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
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

#define HEADER_MAX (1024 * 1024)
#define TIMEOUT_S 30

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-fs-diag --probe <block-dev> | --superblock <block-dev> | --raid | --lvm\n");
}

/* ---- device name ------------------------------------------------------ */

static const char *skip_digits(const char *p) {
    const char *s = p;
    while (*p >= '0' && *p <= '9' && p - s < 4) p++;
    return p == s ? NULL : p;
}

/* Disks and partitions: sdXN, vdXN, hdXN, nvmeNnMpK, mmcblkNpK, mdNpK, loopNpK,
 * dm-N, and mapper/NAME. */
static int valid_device(const char *path) {
    if (strncmp(path, "/dev/", 5) != 0) return 0;
    const char *n = path + 5, *p;
    if (strncmp(n, "mapper/", 7) == 0) {
        p = n + 7;
        if (*p == '\0' || *p == '.' || strlen(p) > 127) return 0;
        for (; *p; p++) {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
                  strchr("._+-", *p))) return 0;
        }
        return 1;
    }
    if ((n[0] == 's' || n[0] == 'v' || n[0] == 'h') && n[1] == 'd') {
        p = n + 2;
        int letters = 0;
        while (*p >= 'a' && *p <= 'z') p++, letters++;
        if (letters < 1 || letters > 2) return 0;
        return *p == '\0' || ((p = skip_digits(p)) != NULL && *p == '\0');
    }
    if (strncmp(n, "dm-", 3) == 0) return (p = skip_digits(n + 3)) != NULL && *p == '\0';
    if (strncmp(n, "nvme", 4) == 0) {
        p = skip_digits(n + 4);
        if (!p || *p != 'n') return 0;
        p = skip_digits(p + 1);
    } else if (strncmp(n, "mmcblk", 6) == 0) {
        p = skip_digits(n + 6);
    } else if (strncmp(n, "loop", 4) == 0) {
        p = skip_digits(n + 4);
    } else if (strncmp(n, "md", 2) == 0) {
        p = skip_digits(n + 2);
    } else {
        return 0;
    }
    if (p && *p == 'p') p = skip_digits(p + 1);
    return p && *p == '\0';
}

static int read_line(const char *path, char *out, size_t sz) {
    out[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int ok = fgets(out, (int)sz, f) != NULL;
    fclose(f);
    out[strcspn(out, "\n")] = '\0';
    return ok ? 0 : -1;
}

/* The node must be the device the kernel lists under that name. */
static int is_listed_device(int fd, const char *kname) {
    struct stat st;
    char path[96], buf[32];
    unsigned int maj = 0, min = 0;
    if (fstat(fd, &st) != 0 || !S_ISBLK(st.st_mode)) return 0;
    snprintf(path, sizeof(path), "/sys/class/block/%.40s/dev", kname);
    return read_line(path, buf, sizeof(buf)) == 0 && sscanf(buf, "%u:%u", &maj, &min) == 2 &&
           maj == major(st.st_rdev) && min == minor(st.st_rdev);
}

/* Btrfs mounts have a device number of their own, so compare the source too. */
static int is_mounted(const char *dev, const char *node) {
    struct stat st;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return 0;
    char line[4096], num[32] = "-", a[160], b[160];
    if (stat(node, &st) == 0) snprintf(num, sizeof(num), " %u:%u ", major(st.st_rdev), minor(st.st_rdev));
    snprintf(a, sizeof(a), " %.150s ", dev);
    snprintf(b, sizeof(b), " %.150s ", node);
    int found = 0;
    while (!found && fgets(line, sizeof(line), f)) {
        char *tail = strstr(line, " - ");
        found = strstr(line, num) != NULL || (tail && (strstr(tail, a) || strstr(tail, b)));
    }
    fclose(f);
    return found;
}

/* ---- reader child ----------------------------------------------------- */

#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define KILL  BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS)
#define LOAD(off) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, (off))
#define ARG_LO(n) ((uint32_t)offsetof(struct seccomp_data, args[n]))
#define ARG_HI(n) (ARG_LO(n) + 4)

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "seccomp argument offsets and header decoding assume little endian"
#endif
/* Where the 64-bit offset of pread64(fd, buf, count, offset) is. */
#if __SIZEOF_LONG__ == 8
#define OFFSET_LO ARG_LO(3)
#define OFFSET_HI ARG_HI(3)
#elif defined(__arm__)
#define OFFSET_LO ARG_LO(4)
#define OFFSET_HI ARG_LO(5)
#else
#define OFFSET_LO ARG_LO(3)
#define OFFSET_HI ARG_LO(4)
#endif

static int install_reader_seccomp(int dev_fd, int out_fd) {
    struct sock_filter f[] = {
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_pread64, 0, 16),
        LOAD(ARG_LO(0)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)dev_fd, 0, 13),
        LOAD(OFFSET_HI),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 11),
        LOAD(ARG_HI(2)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 0, 9),
        LOAD(ARG_LO(2)),
        BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, HEADER_MAX, 7, 0),
        BPF_STMT(BPF_MISC | BPF_TAX, 0),
        LOAD(OFFSET_LO),
        BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, HEADER_MAX, 4, 0),
        BPF_STMT(BPF_ALU | BPF_ADD | BPF_X, 0), /* both <= 1 MiB: cannot overflow */
        BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, HEADER_MAX, 2, 0),
        ALLOW,
        KILL,
        KILL,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_write, 0, 4),
        LOAD(ARG_LO(0)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)out_fd, 0, 1),
        ALLOW,
        KILL,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
        ALLOW,
        KILL,
    };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

static uint8_t header[HEADER_MAX];

static void reader_child(int dev_fd, int out_fd) {
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ula_sandbox_keep_only_caps(0) != 0 ||
        install_reader_seccomp(dev_fd, out_fd) != 0) {
        _exit(ULA_EXIT_UNAVAIL);
    }
    for (off_t off = 0; off < HEADER_MAX;) {
        ssize_t n = pread(dev_fd, header, 65536, off);
        if (n < 0) _exit(ULA_EXIT_ERR);
        if (n == 0) break;
        for (ssize_t done = 0; done < n;) {
            ssize_t w = write(out_fd, header + done, (size_t)(n - done));
            if (w <= 0) _exit(ULA_EXIT_ERR);
            done += w;
        }
        off += n;
        if (n != 65536) break;
    }
    _exit(ULA_EXIT_OK);
}

/* ---- decoding --------------------------------------------------------- */

struct image {
    const uint8_t *b;
    size_t n;
};

/* Bytes at an offset, or NULL if they are not all there. */
static const uint8_t *at(const struct image *im, uint64_t off, size_t len) {
    return off <= im->n && len <= im->n - off ? im->b + off : NULL;
}

static int has(const struct image *im, uint64_t off, const char *magic, size_t len) {
    const uint8_t *p = at(im, off, len);
    return p && memcmp(p, magic, len) == 0;
}

static uint64_t le(const uint8_t *p, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

static uint64_t be(const uint8_t *p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; i++) v = (v << 8) | p[i];
    return v;
}

static uint32_t crc32c(uint32_t crc, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0x82F63B78U & (0U - (crc & 1)));
    }
    return crc;
}

/* Labels, names and paths come from the disk and end up in the prompt: keep
 * harmless characters only. Prints nothing for an empty text. */
static void put_text(const char *key, const uint8_t *p, size_t n) {
    char out[65];
    size_t k = 0;
    for (size_t i = 0; i < n && p[i] && k < sizeof(out) - 1; i++) {
        uint8_t c = p[i];
        int ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || strchr("._-+/:", c);
        if (ok) out[k++] = (char)c;
        else if (k > 0 && out[k - 1] != '_') out[k++] = '_';
    }
    while (k > 0 && out[k - 1] == '_') k--;
    out[k] = '\0';
    if (k > 0) printf(" %s=%s", key, out);
}

static void put_uuid(const char *key, const uint8_t *u) {
    printf(" %s=", key);
    for (int i = 0; i < 16; i++) printf("%s%02x", i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "", u[i]);
}

static void put_mib(const char *key, uint64_t units, uint64_t unit) {
    if (unit != 0 && units <= UINT64_MAX / unit) printf(" %s=%" PRIu64 "MiB", key, units * unit / HEADER_MAX);
}

static void put_time(const char *key, uint64_t secs) {
    time_t t = (time_t)secs;
    struct tm tm;
    char buf[32];
    if (secs == 0 || secs > UINT32_MAX || !gmtime_r(&t, &tm)) return;
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    printf(" %s=%s", key, buf);
}

struct ctx {
    const char *dev;   /* as given */
    const char *kname; /* sda2, dm-0 */
    int full;          /* --superblock */
    int mounted;
};

static void start_line(const struct ctx *c, const char *type) {
    printf("%s dev=%s type=%s", c->full ? "FS_SUPER" : "FS_PROBE", c->dev, type);
}

static void report_ext(const struct ctx *c, const uint8_t *s) {
    uint32_t compat = (uint32_t)le(s + 0x5C, 4), incompat = (uint32_t)le(s + 0x60, 4), ro = (uint32_t)le(s + 0x64, 4);
    unsigned int state = (unsigned int)le(s + 0x3A, 2);
    uint64_t bs = le(s + 0x18, 4) <= 6 ? 1024ULL << le(s + 0x18, 4) : 0;
    uint64_t hi = (incompat & 0x80) ? 1 : 0;
    start_line(c, (incompat & (0x40 | 0x80 | 0x200)) || (ro & 0x400) ? "ext4" : (compat & 0x4) ? "ext3" : "ext2");
    put_uuid("uuid", s + 0x68);
    put_text("label", s + 0x78, 16);
    put_mib("size", le(s + 0x04, 4) | (hi * le(s + 0x150, 4)) << 32, bs);
    if (!c->full) {
        putchar('\n');
        return;
    }
    /* A mounted file system keeps its counter in the kernel. */
    uint64_t errors = le(s + 0x194, 4);
    char path[96], buf[32];
    snprintf(path, sizeof(path), "/sys/fs/ext4/%.40s/errors_count", c->kname);
    if (c->mounted && read_line(path, buf, sizeof(buf)) == 0) errors = strtoull(buf, NULL, 10);
    int bad_sum = !c->mounted && (ro & 0x400) && crc32c(~0U, s, 0x3FC) != (uint32_t)le(s + 0x3FC, 4);
    int replay = !c->mounted && (incompat & 0x4);
    if (!c->mounted) printf(" free=%" PRIu64 "%%", le(s + 4, 4) ? (le(s + 0x0C, 4) * 100) / le(s + 4, 4) : 0);
    printf(" state=%s errors=%" PRIu64, (state & 2) ? "errors" : c->mounted ? "mounted" : !(state & 1) ? "not_clean" : replay ? "journal_pending" : "clean",
           errors);
    printf(" mounts=%d", (int)le(s + 0x34, 2));
    put_text("last_mount", s + 0x88, 64);
    put_time("last_check", le(s + 0x40, 4));
    if (errors) {
        put_time("first_error", le(s + 0x198, 4));
        put_time("last_error", le(s + 0x1CC, 4));
    }
    putchar('\n');
    if (bad_sum) printf("WARN the superblock checksum is wrong: the header is damaged\n");
    if (errors || (state & 2)) printf("WARN the kernel recorded errors in this file system: it needs fsck while unmounted; check the disk with ula-smart-diag\n");
    else if (!(state & 1) && !c->mounted) printf("WARN not cleanly unmounted: it needs fsck\n");
    if (replay) printf("NOTE the journal is replayed at the next mount (after a crash or power loss)\n");
}

static void report_xfs(const struct ctx *c, const struct image *im) {
    const uint8_t *s = im->b;
    uint64_t bs = be(s + 4, 4);
    size_t sect = (size_t)be(s + 102, 2);
    int v5 = (be(s + 100, 2) & 0xF) == 5;
    start_line(c, "xfs");
    put_uuid("uuid", s + 32);
    put_text("label", s + 108, 12);
    put_mib("size", be(s + 8, 8), bs);
    if (!c->full) {
        putchar('\n');
        return;
    }
    if (!c->mounted && be(s + 8, 8) > 0 && be(s + 144, 8) <= be(s + 8, 8)) {
        printf(" free=%d%%", (int)((double)be(s + 144, 8) * 100 / (double)be(s + 8, 8)));
    }
    int repair = v5 && (be(s + 216, 4) & 0x10);
    printf(" state=%s\n", repair ? "needs_repair" : be(s + 126, 1) ? "mkfs_unfinished" : "not_recorded");
    if (repair) printf("WARN marked as needing xfs_repair; it cannot be mounted until then\n");
    if (v5 && !c->mounted && sect >= 512 && sect <= 4096 && sect <= im->n) {
        uint8_t copy[4096];
        memcpy(copy, s, sect);
        memset(copy + 224, 0, 4);
        if ((~crc32c(~0U, copy, sect)) != (uint32_t)le(s + 224, 4)) {
            printf("WARN the superblock checksum is wrong: the header is damaged\n");
        }
    }
}

static void report_btrfs(const struct ctx *c, const uint8_t *s) {
    start_line(c, "btrfs");
    put_uuid("uuid", s + 32);
    put_text("label", s + 299, 256);
    put_mib("size", le(s + 112, 8), 1);
    if (!c->full) {
        putchar('\n');
        return;
    }
    put_mib("used", le(s + 120, 8), 1);
    printf(" devices=%" PRIu64 " generation=%" PRIu64 " state=not_recorded\n", le(s + 136, 8), le(s + 72, 8));
    if (!c->mounted && le(s + 196, 2) == 0 && (~crc32c(~0U, s + 32, 4096 - 32)) != (uint32_t)le(s, 4)) {
        printf("WARN the superblock checksum is wrong: the header is damaged\n");
    }
    if (!c->mounted) {
        printf("NOTE error counters are available only while it is mounted\n");
        return;
    }
    char dir[96] = "/sys/fs/btrfs/";
    size_t k = strlen(dir);
    for (int i = 0; i < 16; i++) {
        k += (size_t)snprintf(dir + k, sizeof(dir) - k, "%s%02x", i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "", s[32 + i]);
    }
    snprintf(dir + k, sizeof(dir) - k, "/devinfo");
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) != NULL) {
        char path[400], line[64];
        if (!skip_digits(e->d_name)) continue;
        snprintf(path, sizeof(path), "%s/%s/error_stats", dir, e->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        printf("BTRFS_DEV id=%d", atoi(e->d_name));
        uint64_t total = 0;
        while (fgets(line, sizeof(line), f)) {
            char key[32];
            uint64_t v;
            if (sscanf(line, "%31[a-z_] %" SCNu64, key, &v) == 2) {
                printf(" %s=%" PRIu64, key, v);
                total += v;
            }
        }
        fclose(f);
        putchar('\n');
        if (total) printf("WARN btrfs device %d has recorded errors: run a scrub and check the disk with ula-smart-diag\n", atoi(e->d_name));
    }
    if (d) closedir(d);
}

static void report_md(const struct ctx *c, const uint8_t *s) {
    int32_t level = (int32_t)le(s + 72, 4);
    start_line(c, "linux_raid_member");
    put_uuid("array_uuid", s + 16);
    put_text("name", s + 32, 32);
    if (level == -1) printf(" level=linear");
    else printf(" level=raid%d", level);
    printf(" disks=%d", (int)le(s + 92, 4));
    if (c->full) {
        printf(" events=%" PRIu64, le(s + 200, 8));
        put_time("updated", le(s + 192, 5));
    }
    printf("\nNOTE part of a RAID array; see --raid for its state\n");
}

/* LVM2 metadata is text: vgname { ... seqno = N ... logical_volumes { lv { */
static void report_lvm_text(const char *t, size_t n) {
    size_t i = 0, k = 0;
    int depth = 0, in_lvs = 0, count = 0, missing = 0;
    char word[129] = "", vg[129] = "";
    while (i < n && t[i]) {
        char ch = t[i];
        if (ch == '"') {
            size_t j = i + 1;
            while (j < n && t[j] && t[j] != '"') j += t[j] == '\\' ? 2 : 1;
            if (j - i == 8 && j < n && memcmp(t + i + 1, "MISSING", 7) == 0) missing = 1;
            i = j + 1;
            continue;
        }
        if (ch == '#') {
            while (i < n && t[i] && t[i] != '\n') i++;
            continue;
        }
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || strchr("._+-", ch)) {
            for (k = 0; i < n && t[i] && !strchr(" \t\n={}[]\"#,", t[i]); i++) {
                if (k < sizeof(word) - 1) word[k++] = t[i];
            }
            word[k] = '\0';
            continue;
        }
        if (ch == '{') {
            if (depth == 0) memcpy(vg, word, sizeof(vg));
            if (depth == 1) in_lvs = strcmp(word, "logical_volumes") == 0;
            if (depth == 0) {
                printf("LVM_VG");
                put_text("name", (const uint8_t *)vg, sizeof(vg));
                putchar('\n');
            } else if (depth == 2 && in_lvs && count++ < 32) {
                printf("LVM_LV");
                put_text("name", (const uint8_t *)word, sizeof(word));
                putchar('\n');
            }
            depth++;
        } else if (ch == '}') {
            if (depth > 0) depth--;
            if (depth == 0 && vg[0]) break;
        }
        i++;
    }
    if (count > 32) printf("NOTE %d more logical volumes\n", count - 32);
    if (missing) printf("WARN the volume group is missing a physical volume\n");
}

static int report_lvm(const struct ctx *c, const struct image *im) {
    for (int sector = 0; sector < 4; sector++) {
        uint64_t base = 512ULL * (uint64_t)sector;
        if (!has(im, base, "LABELONE", 8) || !has(im, base + 24, "LVM2 001", 8)) continue;
        uint64_t pos = base + le(im->b + base + 20, 4);
        const uint8_t *pv = at(im, pos, 40);
        start_line(c, "lvm2_physical_volume");
        if (pv) {
            put_text("pv_uuid", pv, 32);
            put_mib("size", le(pv + 32, 8), 1);
        }
        putchar('\n');
        if (!pv || !c->full) return 1;
        /* Two zero-terminated lists of (offset, size): data, then metadata. */
        pos += 40;
        int list = 0;
        for (int i = 0; i < 32; i++, pos += 16) {
            const uint8_t *loc = at(im, pos, 16);
            if (!loc) break;
            uint64_t off = le(loc, 8);
            if (off == 0) {
                if (++list == 2) break;
                continue;
            }
            if (list == 0) continue;
            const uint8_t *m = at(im, off, 64);
            if (!m || memcmp(m + 4, " LVM2 x[5A%r0N*>", 16) != 0) continue;
            uint64_t area = le(m + 32, 8), text = le(m + 40, 8), len = le(m + 48, 8);
            if (text == 0 || len == 0) {
                printf("NOTE no volume group on it yet\n");
                break;
            }
            /* The area is a ring; text that wraps or lies past 1 MiB is not shown. */
            if (text > area || len > area - text || !at(im, off + text, (size_t)len)) {
                printf("NOTE its volume group description is outside the readable header; see --lvm for active volumes\n");
                break;
            }
            report_lvm_text((const char *)im->b + off + text, (size_t)len);
            break;
        }
        return 1;
    }
    return 0;
}

static void dirty_line(const struct ctx *c, int dirty, int failed) {
    if (!c->full) {
        putchar('\n');
        return;
    }
    printf(" state=%s\n", failed ? "errors" : dirty ? "dirty" : "clean");
    if (failed) printf("WARN disk errors were recorded in this file system: check it with ula-smart-diag\n");
    if (dirty && !c->mounted) printf("WARN not cleanly unmounted: it needs a file system check\n");
}

/* UTF-16, of which only plain ASCII is kept */
static void put_text16(const char *key, const uint8_t *p, size_t units) {
    uint8_t a[65] = {0};
    for (size_t i = 0; i < units && i < sizeof(a) - 1 && (p[2 * i] || p[2 * i + 1]); i++) a[i] = p[2 * i + 1] || p[2 * i] > '~' ? '?' : p[2 * i];
    put_text(key, a, sizeof(a));
}

/* The label of a ZFS disk has a list of name/value pairs (XDR, big endian) at
 * 16 KiB. Only the top level is read: the pool's name, ID and state. */
static void report_zfs(const struct ctx *c, const struct image *im) {
    static const char *const states[] = { "active", "exported", "destroyed", "spare", "l2cache" };
    start_line(c, "zfs_member");
    uint64_t pos = 16384 + 12;
    if (!has(im, 16384, "\1", 1)) pos = im->n;
    for (int i = 0; i < 64; i++) {
        const uint8_t *p = at(im, pos, 12);
        uint64_t size = p ? be(p, 4) : 0, len = p ? be(p + 8, 4) : 0, pad = (len + 3) & ~3ULL;
        if (size < 20 || size > 65536 || len > 64 || 20 + pad > size || !(p = at(im, pos, (size_t)size))) break;
        const uint8_t *type = p + 12 + pad, *v = type + 8;
        uint64_t left = size - 20 - pad;
        if (len == 4 && memcmp(p + 12, "name", 4) == 0 && be(type, 4) == 9 && left >= 4 && be(v, 4) <= left - 4) put_text("pool", v + 4, (size_t)be(v, 4));
        if (len == 9 && memcmp(p + 12, "pool_guid", 9) == 0 && be(type, 4) == 8 && left >= 8) printf(" pool_guid=%" PRIu64, be(v, 8));
        if (len == 5 && memcmp(p + 12, "state", 5) == 0 && be(type, 4) == 8 && left >= 8 && be(v, 8) < 5) printf(" state=%s", states[be(v, 8)]);
        pos += size;
    }
    printf("\nNOTE part of a ZFS pool; \"active\" means in use or not exported. Its health is known only to ZFS (zpool status)\n");
}

/* Returns ULA_EXIT_OK, or ULA_EXIT_ERR if nothing known was found. */
static int report_device(const struct ctx *c, const struct image *im) {
    const uint8_t *p;
    /* Containers first: old file system headers may survive under them. */
    static const uint64_t md_at[] = { 4096, 0 };
    for (int i = 0; i < 2; i++) {
        p = at(im, md_at[i], 256);
        if (p && le(p, 4) == 0xA92B4EFC && le(p + 4, 4) == 1) {
            report_md(c, p);
            return ULA_EXIT_OK;
        }
    }
    if (has(im, 0, "LUKS\xba\xbe", 6) && (p = at(im, 0, 592)) != NULL) {
        int v = (int)be(p + 6, 2);
        start_line(c, v == 2 ? "luks2" : "luks1");
        put_text("uuid", p + 168, 40);
        if (v == 2) put_text("label", p + 24, 48);
        printf("\nNOTE encrypted; the file system inside is visible only through its open /dev/mapper device\n");
        return ULA_EXIT_OK;
    }
    if (report_lvm(c, im)) return ULA_EXIT_OK;
    const uint32_t sigs = ula_signatures(im->b, im->n);
    if (ula_sig_count(sigs) > 1) {
        char names[200];
        /* The kernel has decided for a mounted one; its details follow. */
        if (!c->mounted) {
            start_line(c, "ambiguous");
            printf(" candidates=%s\n", ula_sig_names(sigs, names, sizeof(names)));
        }
        printf("WARN it carries the signatures of several formats (%s): all but one are left over from earlier use. Do not repair, mount or format it before the operator has said which one is right\n",
               ula_sig_names(sigs, names, sizeof(names)));
        if (!c->mounted) return ULA_EXIT_OK;
    }
    if (sigs & ULA_SIG_BITLOCKER) {
        start_line(c, "bitlocker");
        printf("\nNOTE encrypted by Windows; it must not be repaired as the FAT or NTFS volume that other tools may take it for\n");
        return ULA_EXIT_OK;
    }
    p = at(im, 1024, 1024);
    if (p && le(p + 0x38, 2) == 0xEF53) {
        report_ext(c, p);
        return ULA_EXIT_OK;
    }
    if (has(im, 0, "XFSB", 4) && im->n >= 512) {
        report_xfs(c, im);
        return ULA_EXIT_OK;
    }
    if (has(im, 65536 + 64, "_BHRfS_M", 8) && (p = at(im, 65536, 4096)) != NULL) {
        report_btrfs(c, p);
        return ULA_EXIT_OK;
    }
    if (p && im->n >= 2048 && le(im->b + 1024, 4) == 0xF2F52010) {
        start_line(c, "f2fs");
        put_uuid("uuid", im->b + 1024 + 108);
        put_text16("label", im->b + 1024 + 124, 64);
        put_mib("size", le(im->b + 1024 + 36, 8), 4096);
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (has(im, 4086, "SWAPSPACE2", 10)) {
        start_line(c, "swap");
        put_uuid("uuid", im->b + 1024 + 12);
        put_text("label", im->b + 1024 + 28, 16);
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (has(im, 32769, "CD001", 5) && (p = at(im, 32768, 2048)) != NULL) {
        start_line(c, "iso9660");
        put_text("label", p + 40, 32);
        put_mib("size", le(p + 80, 4), 2048);
        putchar('\n');
        if (ula_sig_udf(im->b, im->n)) printf("NOTE also readable as UDF\n");
        return ULA_EXIT_OK;
    }
    if (sigs & ULA_SIG_UDF) {
        start_line(c, "udf");
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (sigs & ULA_SIG_ZFS) {
        report_zfs(c, im);
        return ULA_EXIT_OK;
    }
    if ((sigs & ULA_SIG_JFS) && (p = at(im, 32768, 168)) != NULL) {
        start_line(c, "jfs");
        put_uuid("uuid", p + 136);
        put_text("label", p + 152, 16);
        putchar('\n');
        return ULA_EXIT_OK;
    }
    p = at(im, 1024, 1024);
    if (p && (sigs & ULA_SIG_EROFS)) {
        start_line(c, "erofs");
        put_uuid("uuid", p + 48);
        put_text("label", p + 64, 16);
        if (p[12] >= 9 && p[12] <= 16) put_mib("size", le(p + 36, 4), 1ULL << p[12]);
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (p && (sigs & ULA_SIG_NILFS2)) {
        start_line(c, "nilfs2");
        put_uuid("uuid", p + 152);
        put_text("label", p + 168, 64);
        put_mib("size", le(p + 32, 8), 1);
        if (c->full && !c->mounted) printf(" state=%s", (le(p + 116, 2) & 2) ? "errors" : (le(p + 116, 2) & 1) ? "clean" : "not_clean");
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (has(im, 0, "hsqs", 4)) {
        start_line(c, "squashfs");
        putchar('\n');
        return ULA_EXIT_OK;
    }
    p = at(im, 0, 512);
    if (p && memcmp(p + 3, "NTFS    ", 8) == 0) {
        start_line(c, "ntfs");
        printf(" uuid=%016" PRIX64, le(p + 72, 8));
        put_mib("size", le(p + 40, 8), le(p + 11, 2));
        printf("%s\n", c->full ? " state=not_recorded" : "");
        return ULA_EXIT_OK;
    }
    if (p && memcmp(p + 3, "EXFAT   ", 8) == 0) {
        start_line(c, "exfat");
        printf(" uuid=%04X-%04X", (unsigned int)le(p + 102, 2), (unsigned int)le(p + 100, 2));
        dirty_line(c, (int)(le(p + 106, 2) & 2), (int)(le(p + 106, 2) & 4));
        return ULA_EXIT_OK;
    }
    if (p && p[510] == 0x55 && p[511] == 0xAA) {
        int fat32 = memcmp(p + 82, "FAT32", 5) == 0;
        if (fat32 || memcmp(p + 54, "FAT1", 4) == 0) {
            const uint8_t *v = p + (fat32 ? 67 : 39);
            start_line(c, "vfat");
            printf(" uuid=%04X-%04X", (unsigned int)le(v + 2, 2), (unsigned int)le(v, 2));
            if (memcmp(v + 4, "NO NAME", 7) != 0) put_text("label", v + 4, 11);
            dirty_line(c, p[fat32 ? 65 : 37] & 1, p[fat32 ? 65 : 37] & 2);
            return ULA_EXIT_OK;
        }
        int gpt = has(im, 512, "EFI PART", 8) || has(im, 4096, "EFI PART", 8);
        int used = 0;
        for (int i = 0; i < 4; i++) used += p[446 + 16 * i + 4] != 0;
        if (gpt || used) {
            start_line(c, gpt ? "partition_table_gpt" : "partition_table_mbr");
            printf("\nNOTE a whole disk with partitions; probe a partition instead (names: ula-fs ls /sys/block/%s)\n", c->kname);
            return ULA_EXIT_OK;
        }
    }
    size_t zero = 0;
    while (zero < im->n && im->b[zero] == 0) zero++;
    if (im->n > 0 && zero == im->n) printf("FS_UNKNOWN dev=%s: the first %zu KiB are empty (not formatted, or wiped)\n", c->dev, im->n / 1024);
    else printf("FS_UNKNOWN dev=%s: no known file system, RAID, LVM or encryption header (damaged, encrypted without header, or an unsupported type)\n", c->dev);
    return ULA_EXIT_ERR;
}

/* ---- --raid, --lvm: from /sys ------------------------------------------ */

static int sys_attr(const char *name, const char *attr, char *out, size_t sz) {
    char path[400];
    snprintf(path, sizeof(path), "/sys/block/%.64s/%.200s", name, attr);
    return read_line(path, out, sz);
}

static int report_raid(void) {
    DIR *d = opendir("/sys/block");
    struct dirent *e;
    int found = 0;
    while (d && (e = readdir(d)) != NULL) {
        char level[32], state[32], disks[32], degraded[32], action[32], done[64], mismatch[32], dir[128];
        if (strncmp(e->d_name, "md", 2) != 0 || sys_attr(e->d_name, "md/array_state", state, sizeof(state)) != 0) continue;
        found++;
        (void)sys_attr(e->d_name, "md/level", level, sizeof(level));
        (void)sys_attr(e->d_name, "md/raid_disks", disks, sizeof(disks));
        (void)sys_attr(e->d_name, "md/degraded", degraded, sizeof(degraded));
        (void)sys_attr(e->d_name, "md/sync_action", action, sizeof(action));
        (void)sys_attr(e->d_name, "md/sync_completed", done, sizeof(done));
        (void)sys_attr(e->d_name, "md/mismatch_cnt", mismatch, sizeof(mismatch));
        printf("RAID dev=/dev/%s level=%s state=%s disks=%d missing=%d", e->d_name, level[0] ? level : "-", state,
               atoi(disks), atoi(degraded));
        if (action[0]) printf(" action=%s", action);
        uint64_t a = 0, b = 0;
        if (sscanf(done, "%" SCNu64 " / %" SCNu64, &a, &b) == 2 && b > 0) printf(" progress=%d%%", (int)((double)a * 100 / (double)b));
        if (mismatch[0]) printf(" mismatches=%s", mismatch);
        putchar('\n');
        if (atoi(degraded) > 0) printf("WARN /dev/%s runs without %d of its disks: replace or re-add them\n", e->d_name, atoi(degraded));
        snprintf(dir, sizeof(dir), "/sys/block/%.64s/md", e->d_name);
        DIR *m = opendir(dir);
        struct dirent *f;
        while (m && (f = readdir(m)) != NULL) {
            char attr[300], st[64], errs[32];
            if (strncmp(f->d_name, "dev-", 4) != 0) continue;
            snprintf(attr, sizeof(attr), "md/%.200s/state", f->d_name);
            (void)sys_attr(e->d_name, attr, st, sizeof(st));
            snprintf(attr, sizeof(attr), "md/%.200s/errors", f->d_name);
            (void)sys_attr(e->d_name, attr, errs, sizeof(errs));
            printf("RAID_MEMBER dev=/dev/%s state=%s errors=%s\n", f->d_name + 4, st[0] ? st : "-", errs[0] ? errs : "-");
            if (strstr(st, "faulty")) printf("WARN /dev/%s failed; check it with ula-smart-diag\n", f->d_name + 4);
        }
        if (m) closedir(m);
    }
    if (d) closedir(d);
    if (!d) return ULA_EXIT_UNAVAIL;
    if (!found) printf("RAID none (no Linux software RAID array is active)\n");
    return ULA_EXIT_OK;
}

static int report_lvs(void) {
    DIR *d = opendir("/sys/block");
    struct dirent *e;
    int found = 0;
    while (d && (e = readdir(d)) != NULL) {
        char name[160], uuid[160], size[32], susp[16], dir[128];
        if (strncmp(e->d_name, "dm-", 3) != 0 || sys_attr(e->d_name, "dm/uuid", uuid, sizeof(uuid)) != 0 ||
            strncmp(uuid, "LVM-", 4) != 0) continue;
        found++;
        (void)sys_attr(e->d_name, "dm/name", name, sizeof(name));
        (void)sys_attr(e->d_name, "size", size, sizeof(size));
        (void)sys_attr(e->d_name, "dm/suspended", susp, sizeof(susp));
        printf("LVM_ACTIVE dev=/dev/%s", e->d_name);
        put_text("name", (const uint8_t *)name, sizeof(name));
        put_mib("size", strtoull(size, NULL, 10), 512);
        snprintf(dir, sizeof(dir), "/sys/block/%.64s/slaves", e->d_name);
        DIR *s = opendir(dir);
        struct dirent *f;
        const char *sep = " on=";
        while (s && (f = readdir(s)) != NULL) {
            if (f->d_name[0] == '.') continue;
            printf("%s%s", sep, f->d_name);
            sep = ",";
        }
        if (s) closedir(s);
        printf("%s\n", atoi(susp) ? " suspended=yes" : "");
    }
    if (d) closedir(d);
    if (!d) return ULA_EXIT_UNAVAIL;
    if (!found) printf("LVM none active (for inactive volumes: --superblock on the physical volume)\n");
    return ULA_EXIT_OK;
}

/* ---- main ------------------------------------------------------------- */

static int inspect(const char *dev, int full) {
    if (!valid_device(dev)) {
        fprintf(stderr, "Not a block device name this tool accepts (examples: /dev/sda2, /dev/nvme0n1p2, /dev/vda1, "
                        "/dev/md0, /dev/mapper/vg-root)\n");
        return ULA_EXIT_USAGE;
    }
    /* /dev/mapper/NAME is a link to ../dm-N; no other link is followed. */
    char node[64];
    struct stat st;
    if (lstat(dev, &st) != 0) {
        fprintf(stderr, "UNAVAILABLE: %s: %s\n", dev, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    if (strlen(dev) >= sizeof(node) && !S_ISLNK(st.st_mode)) return ULA_EXIT_USAGE;
    snprintf(node, sizeof(node), "%.63s", dev);
    if (strncmp(dev, "/dev/mapper/", 12) == 0) {
        char link[64];
        ssize_t n = readlink(dev, link, sizeof(link) - 1);
        link[n > 0 ? n : 0] = '\0';
        if (strncmp(link, "../dm-", 6) == 0) snprintf(node, sizeof(node), "/dev/%.50s", link + 3);
        if (strncmp(node, "/dev/dm-", 8) != 0 || !valid_device(node)) {
            fprintf(stderr, "SECURITY_DENY: %s is not a device-mapper link\n", dev);
            return ULA_EXIT_POLICY;
        }
    }
    struct ctx c = { dev, node + 5, full, is_mounted(dev, node) };
    if (lstat(node, &st) != 0 || !S_ISBLK(st.st_mode)) {
        fprintf(stderr, "SECURITY_DENY: %s is not a block device\n", node);
        return ULA_EXIT_POLICY;
    }
    struct ula_landlock_rule rules[] = {
        { "/sys", ula_ll_ro_mask(), 0 },
        { node, LANDLOCK_ACCESS_FS_READ_FILE, 0 },
    };
    if (ula_sandbox_apply_landlock(rules, 2) != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE |
                                    ULA_SECCOMP_DENY_ADMIN) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    (void)ula_sandbox_set_effective_caps(1ULL << CAP_DAC_READ_SEARCH);
    int fd = open(node, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    int err = errno;
    if (ula_sandbox_keep_only_caps(0) != 0) return ULA_EXIT_UNAVAIL;
    if (fd < 0) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s%s\n", node, strerror(err),
                err == EACCES ? " (file capability missing?)" : "");
        return ULA_EXIT_UNAVAIL;
    }
    if (!is_listed_device(fd, c.kname)) {
        fprintf(stderr, "SECURITY_DENY: %s is not the device the kernel lists as %s\n", node, c.kname);
        return ULA_EXIT_POLICY;
    }
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return ULA_EXIT_ERR;
    pid_t child = fork();
    if (child < 0) return ULA_EXIT_ERR;
    if (child == 0) reader_child(fd, pfd[1]);
    (void)alarm(TIMEOUT_S); /* a hung disk ends both processes */
    close(fd);
    close(pfd[1]);
    if (ula_sandbox_apply_landlock(rules, 1) != 0) { /* /sys only */
        (void)kill(child, SIGKILL);
        return ULA_EXIT_UNAVAIL;
    }
    struct image im = { header, 0 };
    int wst = 0;
    while (im.n < sizeof(header)) {
        ssize_t n = read(pfd[0], header + im.n, sizeof(header) - im.n);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        im.n += (size_t)n;
    }
    close(pfd[0]);
    if (waitpid(child, &wst, 0) != child || !WIFEXITED(wst) || WEXITSTATUS(wst) != 0) {
        fprintf(stderr, "READ_ERROR dev=%s: the disk could not read its own header; check it with ula-smart-diag\n", dev);
        return ULA_EXIT_ERR;
    }
    return report_device(&c, &im);
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;
    /* Permitted, but effective only for the one open(). */
    if (ula_sandbox_keep_only_caps(1ULL << CAP_DAC_READ_SEARCH) != 0 || ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    static const char *const denied[] = {
        "-y", "-p", "--repair", "--fix", "--check", "--write", "--format", "--wipe", "--resize", "--dump", "--offset", "--read", NULL
    };
    for (int i = 1; i < argc; i++) {
        for (int d = 0; denied[d]; d++) {
            if (strcmp(argv[i], denied[d]) == 0) {
                fprintf(stderr, "SECURITY_DENY: '%s' blocked; ula-fs-diag only reports what the headers say\n", argv[i]);
                return ULA_EXIT_POLICY;
            }
        }
    }
    int rc;
    if (argc == 3 && (strcmp(argv[1], "--probe") == 0 || strcmp(argv[1], "--superblock") == 0)) {
        rc = inspect(argv[2], argv[1][2] == 's');
    } else if (argc == 2 && (strcmp(argv[1], "--raid") == 0 || strcmp(argv[1], "--lvm") == 0)) {
        struct ula_landlock_rule sys[] = { { "/sys", ula_ll_ro_mask(), 0 } };
        if (ula_sandbox_keep_only_caps(0) != 0 || ula_sandbox_apply_landlock(sys, 1) != 0 ||
            ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE |
                                        ULA_SECCOMP_DENY_ADMIN) != 0) {
            return ULA_EXIT_UNAVAIL;
        }
        rc = argv[1][2] == 'r' ? report_raid() : report_lvs();
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
