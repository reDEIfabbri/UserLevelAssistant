/* ula-fsck: check and repair an unmounted file system with the
 * distribution's own tool, via ula-tierc-broker only.
 *
 * The repair logic stays in e2fsck, xfs_repair, fsck.fat and btrfs. This
 * helper chooses the command, never passes options on, and confines the tool
 * (ula_tool.c): UID 0 without capabilities, no network, and Landlock access
 * to this one device and the undo directory.
 *   - repair names the file system's UUID, so an approval for one disk cannot
 *     hit another that took over its device name;
 *   - devices in use, RAID members and disks that report they are failing are
 *     refused;
 *   - what a repair overwrites is saved first: an e2fsck undo file for ext,
 *     a full copy for other file systems up to IMAGE_MAX. The report says if
 *     there is no way back;
 *   - saved data is removed by a later repair after UNDO_DAYS, as its plan says;
 *   - without a main ext superblock, a backup copy counts only if the root
 *     directory is where it says;
 *   - a repair is never killed half way. It keeps a lock on the device, which
 *     a second run finds. */
#define _GNU_SOURCE
#include "ula_pkg.h"
#include "ula_sandbox.h"
#include "ula_signatures.h"
#include "ula_tool.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <linux/fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define UNDO_DIR "/var/lib/ula-fsck"
#define SMART_DIAG "/usr/local/libexec/ula/ula-smart-diag"
#define MIB ((uint64_t)1024 * 1024)
#define IMAGE_MAX (2048 * MIB)
#define TOTAL_S 840 /* ulad waits 900 s */
#define UNDO_DAYS 30
#define CLOCK_FLOOR 1788220800 /* 2026-09-01, before the first release: an earlier date means that the clock was wrong */
#define FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

enum fs { FS_NONE, FS_EXT, FS_XFS, FS_BTRFS, FS_FAT };
static const struct {
    const char *name, *tool, *package;
} fs_info[] = {
    [FS_NONE] = { "unknown", "", "" },
    [FS_EXT] = { "ext", "e2fsck", "e2fsprogs" },
    [FS_XFS] = { "xfs", "xfs_repair", "xfsprogs" },
    [FS_BTRFS] = { "btrfs", "btrfs", "btrfs-progs" },
    [FS_FAT] = { "vfat", "fsck.fat", "dosfstools" },
};

struct target {
    char node[PATH_MAX]; /* resolved */
    char kname[64];
    int fd;
    uint64_t size;
    enum fs type;
    char uuid[40];
    int journal; /* ext: the journal has not been replayed */
    uint32_t backup, block_size; /* ext: the block of the backup superblock in use, 0 = the main one */
    char tool[PATH_MAX];
    char health[16];
};

static int test_mode;
static char undo_dir[PATH_MAX - 200] = UNDO_DIR;
static struct ula_tool_result res;

static void usage(void) {
    fprintf(stderr, "Usage: ula-fsck check <block-dev>\n"
                    "       ula-fsck repair --uuid <uuid> [--dry-run] <block-dev>\n");
}

/* ---- what is on the device --------------------------------------------- */

static int get(int fd, uint64_t off, uint8_t *buf, size_t n) {
    return pread(fd, buf, n, (off_t)off) == (ssize_t)n ? 0 : -1;
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void set_uuid(struct target *t, const uint8_t *u) {
    char *o = t->uuid;
    for (int i = 0; i < 16; i++) o += sprintf(o, "%s%02x", i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "", u[i]);
}

/* RAID superblocks 0.90 and 1.0 are at the end, so a mirror member looks like
 * the file system itself. */
static int is_raid_member(int fd, uint64_t size) {
    uint8_t b[4];
    uint64_t at[2] = { (size & ~(uint64_t)0xffff) - 0x10000, ((size / 512 - 16) & ~7ULL) * 512 };
    for (int i = 0; i < 2 && size > 0x20000; i++) {
        if (get(fd, at[i], b, 4) == 0 && (le32(b) == 0xa92b4efcU || le32(b) == 0xfc4e2ba9U)) return 1;
    }
    return 0;
}

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

/* Is this 128-byte inode the root directory? Its first block has to start with
 * the entries "." and "..", both inode 2. The mode alone proves nothing: one
 * in 16 random blocks looks like a directory. */
static int is_root_dir(int fd, const uint8_t *inode, uint32_t bs, uint64_t blocks) {
    static const uint8_t dot[] = { 2, 0, 0, 0, 12, 0, 1 }, dotdot[] = { 2, 0, 0, 0 };
    uint8_t b[60];
    uint64_t at = le32(inode + 40);
    if ((le16(inode) & 0xF000) != 0x4000 || le16(inode + 0x1A) == 0) return 0;
    if (le32(inode + 32) & 0x80000) { /* extents: follow the first one down the tree */
        memcpy(b, inode + 40, sizeof(b));
        for (int level = 0;; level++) {
            if (level > 5 || b[0] != 0x0a || b[1] != 0xf3 || le16(b + 2) == 0 || le32(b + 12) != 0) return 0;
            const int leaf = le16(b + 6) == 0;
            at = leaf ? le32(b + 20) | (uint64_t)le16(b + 18) << 32 : le32(b + 16) | (uint64_t)le16(b + 20) << 32;
            if (leaf) break;
            if (at == 0 || at >= blocks || get(fd, at * bs, b, sizeof(b)) != 0) return 0;
        }
    }
    if (at == 0 || at >= blocks || get(fd, at * bs, b, 24) != 0) return 0;
    return memcmp(b, dot, sizeof(dot)) == 0 && b[8] == '.' && memcmp(b + 12, dotdot, sizeof(dotdot)) == 0 && b[18] == 2 && b[20] == '.' && b[21] == '.';
}

/* The main ext superblock is gone: look for a backup copy where mkfs.ext4 puts
 * it. A copy can also be left over from an earlier format, below data that has
 * no signature (plain dm-crypt, a database). So it counts only if the root
 * directory is still where the copy says. Returns 1 if found, 0 if there is
 * none, -1 if there is one that does not fit. */
static int find_backup(struct target *t) {
    static const uint32_t groups[] = { 1, 3, 5, 7, 9 };
    int stale = 0;
    for (uint32_t bs = 1024; bs <= 4096; bs *= 2) {
        for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++) {
            const uint32_t first = bs == 1024, block = first + groups[i] * 8 * bs;
            uint8_t s[1024], d[64], inode[128];
            if (((uint64_t)block + 2) * bs > t->size || get(t->fd, (uint64_t)block * bs, s, sizeof(s)) != 0) continue;
            const uint32_t incompat = le32(s + 0x60), desc = incompat & 0x80 ? le16(s + 0xFE) : 32, isize = le32(s + 0x4C) ? le16(s + 0x58) : 128;
            const uint64_t blocks = le32(s + 0x04) | (incompat & 0x80 ? (uint64_t)le32(s + 0x150) << 32 : 0);
            if (s[0x38] != 0x53 || s[0x39] != 0xef || le32(s + 0x18) > 2 || 1024U << le32(s + 0x18) != bs || le16(s + 0x5A) != groups[i] ||
                le32(s + 0x14) != first || le32(s + 0x20) != 8 * bs)
                continue;
            stale = 1;
            /* 0x8: external journal; 0x10: the group descriptors are elsewhere */
            if (blocks > t->size / bs || (incompat & 0x18) || desc < 32 || desc > 1024 || isize < 128 || isize > bs) continue;
            if (get(t->fd, ((uint64_t)block + 1) * bs, d, sizeof(d)) != 0) continue;
            const uint64_t table = le32(d + 8) | (desc >= 64 ? (uint64_t)le32(d + 0x28) << 32 : 0);
            if (table == 0 || table >= blocks || get(t->fd, table * bs + isize, inode, sizeof(inode)) != 0) continue; /* inode 2 */
            if (!is_root_dir(t->fd, inode, bs, blocks)) continue;
            t->type = FS_EXT;
            t->backup = block;
            t->block_size = bs;
            set_uuid(t, s + 0x68);
            return 1;
        }
    }
    return stale ? -1 : 0;
}

static int identify(struct target *t) {
    uint8_t b[512];
    if (is_raid_member(t->fd, t->size)) {
        fprintf(stderr, "SECURITY_DENY: %s is a RAID member; check the array (ula-fs-diag --raid), not its parts\n", t->node);
        return ULA_EXIT_POLICY;
    }
    /* Repairing the wrong one of two formats destroys the right one. */
    static uint8_t start[ULA_SIG_BYTES];
    const size_t have = t->size < sizeof(start) ? (size_t)t->size : sizeof(start);
    if (get(t->fd, 0, start, have) != 0) {
        fprintf(stderr, "FSCK_ERR: cannot read %s\n", t->node);
        return ULA_EXIT_ERR;
    }
    const uint32_t sigs = ula_signatures(start, have);
    char names[200];
    if (ula_sig_count(sigs) > 1) {
        fprintf(stderr, "SECURITY_DENY: %s carries the signatures of several formats (%s) and a repair of the wrong one would destroy the data. Ask the operator which one is right; only they may erase the other signature (wipefs -o OFFSET, never -a)\n",
                t->node, ula_sig_names(sigs, names, sizeof(names)));
        return ULA_EXIT_POLICY;
    }
    if (sigs & ULA_SIG_CONTAINERS) {
        fprintf(stderr, "SECURITY_DENY: %s is not a file system but %s; a file system repair would destroy it\n", t->node, ula_sig_names(sigs, names, sizeof(names)));
        return ULA_EXIT_POLICY;
    }
    if (get(t->fd, 1024, b, 512) == 0 && b[0x38] == 0x53 && b[0x39] == 0xef) {
        if (le32(b + 0x60) & 0x8) {
            fprintf(stderr, "SECURITY_DENY: %s is an external journal, not a file system\n", t->node);
            return ULA_EXIT_POLICY;
        }
        t->type = FS_EXT;
        t->journal = (le32(b + 0x60) & 0x4) != 0;
        set_uuid(t, b + 0x68);
    } else if (get(t->fd, 65536, b, 512) == 0 && memcmp(b + 0x40, "_BHRfS_M", 8) == 0) {
        t->type = FS_BTRFS;
        set_uuid(t, b + 0x20);
    } else if (get(t->fd, 0, b, 512) == 0 && memcmp(b, "XFSB", 4) == 0) {
        t->type = FS_XFS;
        set_uuid(t, b + 32);
    } else if (get(t->fd, 0, b, 512) == 0 && b[510] == 0x55 && b[511] == 0xaa &&
               (memcmp(b + 0x52, "FAT32   ", 8) == 0 || memcmp(b + 0x36, "FAT1", 4) == 0)) {
        t->type = FS_FAT;
        uint32_t id = le32(b + (b[0x52] == 'F' ? 0x43 : 0x27));
        snprintf(t->uuid, sizeof(t->uuid), "%04X-%04X", id >> 16, id & 0xffff);
    } else {
        /* Not behind a boot sector or a partition table: that is a new use of the disk. */
        const int other = sigs != 0 || (have >= 4104 && (memcmp(start + 510, "\x55\xaa", 2) == 0 || memcmp(start + 512, "EFI PART", 8) == 0 ||
                                                         memcmp(start + 4096, "EFI PART", 8) == 0));
        const int found = other ? 0 : find_backup(t);
        if (found > 0) return ULA_EXIT_OK;
        printf("FSCK dev=%s type=unknown\n", t->node);
        if (found < 0)
            printf("NOTE there is an ext backup superblock, but no root directory where it says: probably left over from an earlier format, or damaged beyond this helper. Ask the operator what was on it\n");
        printf("NOTE no ext, xfs, btrfs or vfat file system found here; see ula-fs-diag --probe\n");
        return ULA_EXIT_ERR;
    }
    return ULA_EXIT_OK;
}

/* ---- the device --------------------------------------------------------- */

static int valid_path(const char *p) {
    if (strncmp(p, test_mode ? "/" : "/dev/", test_mode ? 1 : 5) != 0 || strlen(p) > 200 || strstr(p, "..")) return 0;
    for (; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("/._+-", *p))) return 0;
    }
    return 1;
}

static int open_target(struct target *t, const char *path) {
    struct stat st;
    if (!valid_path(path)) {
        usage();
        return ULA_EXIT_USAGE;
    }
    if (!realpath(path, t->node) || (!test_mode && strncmp(t->node, "/dev/", 5) != 0)) {
        fprintf(stderr, "UNAVAILABLE: no such device: %s\n", path);
        return ULA_EXIT_UNAVAIL;
    }
    if (test_mode && (strncmp(t->node, undo_dir, strlen(undo_dir)) != 0 || t->node[strlen(undo_dir)] != '/')) return ULA_EXIT_POLICY;
    t->fd = open(t->node, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (t->fd < 0 || fstat(t->fd, &st) != 0) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s\n", t->node, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    if (test_mode && S_ISREG(st.st_mode)) {
        t->size = (uint64_t)st.st_size;
    } else if (!S_ISBLK(st.st_mode) || ioctl(t->fd, BLKGETSIZE64, &t->size) != 0) {
        fprintf(stderr, "%s is not a block device\n", t->node);
        return ULA_EXIT_USAGE;
    } else {
        char link[64], sys[PATH_MAX];
        snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", major(st.st_rdev), minor(st.st_rdev));
        if (realpath(link, sys)) snprintf(t->kname, sizeof(t->kname), "%.60s", strrchr(sys, '/') + 1);
    }
    /* udev takes a shared lock while it probes a device. */
    int locked = -1;
    for (int i = 0; i < 20 && (locked = flock(t->fd, LOCK_EX | LOCK_NB)) != 0; i++) usleep(250000);
    if (locked != 0) {
        printf("FSCK_BUSY dev=%s: another check or repair of it is still running. Try again later\n", t->node);
        return ULA_EXIT_ERR;
    }
    /* The kernel refuses O_EXCL if the device is mounted in any namespace,
     * is swap, or belongs to a RAID array, LVM or an encrypted volume. */
    int ex = S_ISBLK(st.st_mode) ? open(t->node, O_RDONLY | O_CLOEXEC | O_EXCL) : dup(t->fd);
    if (ex < 0) {
        printf("FSCK_IN_USE dev=%s: %s\n", t->node, errno == EBUSY ? "mounted, or part of a volume in use" : strerror(errno));
        printf("NOTE a file system must be unmounted for a check. The running system's own disk needs a rescue system\n");
        return ULA_EXIT_ERR;
    }
    close(ex);
    return identify(t);
}

/* Asks ula-smart-diag about every disk under kname; the worst answer counts. */
static void disk_health(const char *kname, char *out, int depth) {
    char path[PATH_MAX], sys[PATH_MAX], dev[96], text[4096];
    if (kname[0] == '\0' || depth > 4) return;
    snprintf(path, sizeof(path), "/sys/class/block/%.60s/slaves", kname);
    DIR *d = opendir(path);
    int below = 0;
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (e->d_name[0] == '.') continue;
        below = 1;
        disk_health(e->d_name, out, depth + 1);
    }
    if (d) closedir(d);
    if (below) return;
    snprintf(path, sizeof(path), "/sys/class/block/%.60s", kname);
    if (!realpath(path, sys)) return;
    snprintf(path, sizeof(path), "/sys/class/block/%.60s/partition", kname);
    if (access(path, F_OK) == 0) *strrchr(sys, '/') = '\0';
    snprintf(dev, sizeof(dev), "/dev/%.60s", strrchr(sys, '/') + 1);
    /* Only SATA and NVMe disks have an answer. */
    if (strncmp(dev, "/dev/sd", 7) != 0 && strncmp(dev, "/dev/nvme", 9) != 0) return;
    char *argv[] = { SMART_DIAG, "--device", dev, "--health", NULL };
    if (access(SMART_DIAG, X_OK) != 0 || ula_exec_capture(SMART_DIAG, argv, text, sizeof(text), -1) < 0) return;
    if (strstr(text, " health=FAILED")) strcpy(out, "FAILED");
    else if (strstr(text, " health=PASSED") && strcmp(out, "FAILED") != 0) strcpy(out, "PASSED");
}

static int prepare(struct target *t, const char *path) {
    memset(t, 0, sizeof(*t));
    t->fd = -1;
    int rc = open_target(t, path);
    if (rc != ULA_EXIT_OK) return rc;
    strcpy(t->health, "unknown");
    disk_health(t->kname, t->health, 0);
    if (ula_tool_find(fs_info[t->type].tool, t->tool, sizeof(t->tool)) != 0) {
        printf("TOOL_MISSING type=%s tool=%s package=%s\n", fs_info[t->type].name, fs_info[t->type].tool, fs_info[t->type].package);
        printf("NOTE run: ula-pkg-install check -- %s. If it is available, request the install; otherwise make another plan\n",
               fs_info[t->type].package);
        return ULA_EXIT_UNAVAIL;
    }
    return ULA_EXIT_OK;
}

/* ---- running the tools --------------------------------------------------- */

static int seconds_left(void) {
    static time_t start;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (start == 0) start = ts.tv_sec;
    int left = TOTAL_S - (int)(ts.tv_sec - start);
    return left > 1 ? left : 1;
}

static int run(const struct target *t, char *const argv[], int write, const char *undo) {
    struct ula_landlock_rule rules[] = {
        { t->node, write ? ula_ll_rw_mask() : ula_ll_ro_dev_mask(), 0 },
        { "/sys/dev/block", ula_ll_ro_mask(), 1 },
        { "/sys/devices", ula_ll_ro_mask(), 1 },
        { undo, ula_ll_rw_mask(), 0 },
    };
    struct ula_tool tool = { .bin = t->tool, .argv = argv, .rules = rules, .n_rules = undo ? 4 : 3,
                             .hold_fd = t->fd, .timeout_s = seconds_left(), .must_finish = write };
    return ula_tool_run(&tool, &res);
}

static int said(const char *what) {
    return strstr(res.head, what) != NULL || strstr(res.tail, what) != NULL;
}

/* Runs the read-only check. Returns "clean", "errors", "log_not_replayed", or
 * NULL if there is no answer. */
static const char *check_state(struct target *t) {
    char block[16], size[16];
    snprintf(block, sizeof(block), "%" PRIu32, t->backup);
    snprintf(size, sizeof(size), "%" PRIu32, t->block_size);
    char *plain[] = { "e2fsck", "-fn", t->node, NULL };
    char *backup[] = { "e2fsck", "-fn", "-b", block, "-B", size, t->node, NULL };
    char **ext = t->backup ? backup : plain;
    char *xfs[] = { "xfs_repair", "-n", t->node, NULL };
    char *btr[] = { "btrfs", "check", "--readonly", t->node, NULL };
    char *fat[] = { "fsck.fat", "-n", t->node, NULL };
    char **argv = t->type == FS_EXT ? ext : t->type == FS_XFS ? xfs : t->type == FS_BTRFS ? btr : fat;
    if (run(t, argv, 0, NULL) != 0 || res.running || res.status < 0) return NULL;
    if (t->type == FS_XFS && said("valuable metadata changes in a log")) return "log_not_replayed";
    if (t->backup && (res.status == 0 || res.status == 4)) return "main_superblock_lost";
    if (res.status == 0) return "clean";
    /* A tool that could not do its work must not look like a damaged file
     * system: except for e2fsck, both can end with status 1. */
    if (t->type == FS_EXT) return res.status == 4 ? "errors" : NULL;
    if (res.status != 1) return NULL;
    if (t->type == FS_XFS && said("Phase 1")) return "errors";
    if (t->type == FS_FAT && said("Leaving filesystem unchanged")) return "errors";
    if (t->type == FS_BTRFS && !said("is missing") && (said("error(s) found") || said("cannot open file system"))) return "errors";
    return NULL;
}

static int no_answer(const struct target *t, const char *what) {
    if (res.running) printf("FSCK_TIMEOUT dev=%s: the check was stopped after %d minutes; nothing was changed\n", t->node, TOTAL_S / 60);
    else printf("FSCK_FAILED dev=%s: %s ended with status %d during the %s\n", t->node, fs_info[t->type].tool, res.status, what);
    ula_tool_print(&res, "TOOL", 10);
    return ULA_EXIT_ERR;
}

static void state_line(const struct target *t, const char *state) {
    printf("FSCK dev=%s type=%s uuid=%s size_mib=%" PRIu64 " state=%s disk_health=%s\n", t->node, fs_info[t->type].name, t->uuid,
           t->size / MIB, state, t->health);
}

static void backup_note(const struct target *t) {
    if (t->backup)
        printf("WARN the main superblock is destroyed; this comes from the backup copy in block %" PRIu32 " (block size %" PRIu32 "). "
               "Repair only if this really was an ext file system: a copy can be left over from an earlier format\n", t->backup, t->block_size);
}

#define LOG_NOTE "NOTE XFS still has unwritten changes in its log. Mount and unmount it once, then check again. " \
                 "This helper never discards the log, because that loses data\n"

static int do_check(struct target *t) {
    const char *state = check_state(t);
    if (!state) return no_answer(t, "check");
    state_line(t, state);
    backup_note(t);
    if (strcmp(t->health, "FAILED") == 0) printf("WARN the disk reports that it is failing: copy the data to another disk first; repair is refused\n");
    if (strcmp(state, "clean") == 0) return ULA_EXIT_OK;
    ula_tool_print(&res, "TOOL", 10);
    if (strcmp(state, "log_not_replayed") == 0) printf(LOG_NOTE);
    else if (t->type == FS_BTRFS) printf("NOTE btrfs repair is not offered: its manual lists it as dangerous. Mount it read-only and copy the data\n");
    else {
        if (t->journal) printf("NOTE its journal is not replayed yet, so some of these errors may be harmless\n");
        printf("NEXT ula-fsck repair --uuid %s %s\n", t->uuid, t->node);
    }
    return ULA_EXIT_OK;
}

/* ---- repair -------------------------------------------------------------- */

static int prepare_undo_dir(void) {
    struct stat st;
    if (mkdir(undo_dir, 0700) != 0 && errno != EEXIST) return -1;
    return lstat(undo_dir, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 022) == 0 ? 0 : -1;
}

/* Undo files of repairs more than UNDO_DAYS ago: counts them, or removes them.
 * After that time the file system has been in use, and an undo would destroy it. */
static int old_undo(int delete, uint64_t *bytes) {
    const time_t now = time(NULL);
    int n = 0;
    *bytes = 0;
    DIR *d = now < CLOCK_FLOOR ? NULL : opendir(undo_dir);
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        const char *end = strrchr(e->d_name, '.');
        struct stat st;
        if (!end || (strcmp(end, ".img") != 0 && strcmp(end, ".e2undo") != 0) || !strstr(e->d_name, "Z.")) continue;
        if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()) continue;
        if (st.st_mtime < CLOCK_FLOOR || now - st.st_mtime <= UNDO_DAYS * 86400) continue;
        if (delete && unlinkat(dirfd(d), e->d_name, 0) != 0) continue;
        n++;
        *bytes += (uint64_t)st.st_blocks * 512;
    }
    if (d) closedir(d);
    return n;
}

static int copy_device(const struct target *t, const char *file) {
    static uint8_t buf[MIB];
    static const uint8_t zero[MIB];
    int out = open(file, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    int ok = out >= 0 && ftruncate(out, (off_t)t->size) == 0;
    for (uint64_t off = 0; ok && off < t->size; off += MIB) {
        size_t n = t->size - off < MIB ? (size_t)(t->size - off) : MIB;
        ok = get(t->fd, off, buf, n) == 0 && (memcmp(buf, zero, n) == 0 || pwrite(out, buf, n, (off_t)off) == (ssize_t)n);
    }
    ok = ok && fsync(out) == 0;
    if (out >= 0) close(out);
    if (!ok && out >= 0) unlink(file);
    return ok ? 0 : -1;
}

static int do_repair(struct target *t, const char *uuid, int dry_run) {
    if (strcasecmp(uuid, t->uuid) != 0) {
        fprintf(stderr, "SECURITY_DENY: %s has the UUID %s, not %s. Check again which device it is\n", t->node, t->uuid, uuid);
        return ULA_EXIT_POLICY;
    }
    if (t->type == FS_BTRFS) {
        fprintf(stderr, "SECURITY_DENY: btrfs repair is not offered: its manual lists it as dangerous. Mount it read-only and copy the data\n");
        return ULA_EXIT_POLICY;
    }
    if (strcmp(t->health, "FAILED") == 0) {
        fprintf(stderr, "SECURITY_DENY: the disk under %s reports that it is failing. A repair can destroy what is still readable: "
                        "copy the data to another disk first\n", t->node);
        return ULA_EXIT_POLICY;
    }
    struct statvfs vfs;
    if (prepare_undo_dir() != 0 || statvfs(undo_dir, &vfs) != 0) {
        fprintf(stderr, "UNAVAILABLE: %s is not a private directory of root\n", undo_dir);
        return ULA_EXIT_UNAVAIL;
    }
    uint64_t old_bytes;
    const int old = old_undo(0, &old_bytes);
    uint64_t avail = (uint64_t)vfs.f_bavail * vfs.f_frsize + old_bytes; /* they go first */
    uint64_t need = t->type == FS_EXT ? 256 * MIB + t->size / 1000 : t->size + 256 * MIB;
    int image = t->type != FS_EXT && t->size <= IMAGE_MAX;
    int undo = t->type == FS_EXT || image;
    if (undo && avail < need) {
        printf("FSCK_NO_SPACE dir=%s free_mib=%" PRIu64 " needed_mib=%" PRIu64 ": no room to save what the repair overwrites\n",
               undo_dir, avail / MIB, need / MIB);
        printf("NOTE the operator can delete saved files of earlier repairs there; this helper removes them after %d days\n", UNDO_DAYS);
        return ULA_EXIT_ERR;
    }
    char file[PATH_MAX], stamp[32], *base = strrchr(t->node, '/') + 1;
    time_t now = time(NULL);
    struct tm tm;
    strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", gmtime_r(&now, &tm));
    if (!FMT_OK(file, sizeof(file), "%s/%.80s-%s-%s.%s", undo_dir, base, t->uuid, stamp, image ? "img" : "e2undo")) return ULA_EXIT_ERR;

    char block[16], size[16];
    snprintf(block, sizeof(block), "%" PRIu32, t->backup);
    snprintf(size, sizeof(size), "%" PRIu32, t->block_size);
    char *plain[] = { "e2fsck", "-fy", "-z", file, t->node, NULL };
    char *backup[] = { "e2fsck", "-fy", "-z", file, "-b", block, "-B", size, t->node, NULL };
    char **ext = t->backup ? backup : plain;
    char *xfs[] = { "xfs_repair", t->node, NULL };
    char *fat[] = { "fsck.fat", "-a", "-w", t->node, NULL };
    char **argv = t->type == FS_EXT ? ext : t->type == FS_XFS ? xfs : fat;
    if (dry_run) {
        printf("REPAIR_PLAN dev=%s type=%s uuid=%s size_mib=%" PRIu64 " disk_health=%s tool=%s\n", t->node, fs_info[t->type].name,
               t->uuid, t->size / MIB, t->health, t->tool);
        if (undo) printf("UNDO %s in %s (free_mib=%" PRIu64 ")\n", image ? "full copy of the device" : "file with every overwritten block", undo_dir, avail / MIB);
        else printf("UNDO none: too large to copy first. What the repair changes cannot be taken back\n");
        backup_note(t);
        if (old) printf("CLEANUP %d saved files of repairs more than %d days ago are deleted (%" PRIu64 " MiB)\n", old, UNDO_DAYS, old_bytes / MIB);
        printf("NOTE a repair can remove damaged files or move them to lost+found. A backup is safer than any undo\n");
        return ULA_EXIT_OK;
    }
    if (old && old_undo(1, &old_bytes) > 0) printf("CLEANUP saved files of repairs more than %d days ago deleted (%" PRIu64 " MiB)\n", UNDO_DAYS, old_bytes / MIB);
    if (image && copy_device(t, file) != 0) {
        printf("FSCK_FAILED dev=%s: could not save a copy first (%s); nothing was changed\n", t->node, strerror(errno));
        return ULA_EXIT_ERR;
    }
    if (run(t, argv, 1, t->type == FS_EXT ? undo_dir : NULL) != 0) return no_answer(t, "repair");
    int rc = ULA_EXIT_ERR;
    if (res.running) {
        printf("REPAIR_RUNNING dev=%s: not finished after %d minutes and still going. Do not unplug or mount it; run ula-fsck check later\n",
               t->node, TOTAL_S / 60);
    } else if (t->type == FS_XFS && res.status == 2 && said("log")) {
        state_line(t, "log_not_replayed");
        printf(LOG_NOTE);
    } else {
        int status = res.status;
        static struct ula_tool_result repair;
        repair = res;
        /* The main superblock has to be back: e2fsck alone would quietly take a backup again. */
        uint8_t magic[2] = { 0, 0 };
        if (t->backup && get(t->fd, 1024 + 0x38, magic, 2) == 0 && magic[0] == 0x53 && magic[1] == 0xef) t->backup = 0;
        const char *state = check_state(t);
        state_line(t, state ? state : "not_verified");
        printf("REPAIR tool=%s status=%d\n", fs_info[t->type].tool, status);
        ula_tool_print(&repair, "TOOL", 10);
        if (state && strcmp(state, "clean") == 0) rc = ULA_EXIT_OK;
        else printf("NOTE the file system is not clean. Do not repeat the repair blindly: copy the data off first\n");
    }
    if (undo && access(file, F_OK) == 0) {
        printf("UNDO_FILE %s\n", file);
        if (res.running) printf("NOTE wait until ula-fsck check no longer reports FSCK_BUSY before you undo anything\n");
        if (image) printf("NOTE to undo, as root and unmounted: dd if=%s of=%s bs=1M conv=fsync\n", file, t->node);
        else printf("NOTE to undo, as root and unmounted: e2undo %s %s\n", file, t->node);
    }
    return rc;
}

int main(int argc, char **argv) {
    const char *dev = NULL, *uuid = NULL;
    int dry_run = 0, repair;
    if (argc < 3 || (strcmp(argv[1], "check") != 0 && strcmp(argv[1], "repair") != 0)) {
        usage();
        return ULA_EXIT_USAGE;
    }
    repair = argv[1][0] == 'r';
    for (int i = 2; i < argc; i++) {
        if (repair && strcmp(argv[i], "--dry-run") == 0) dry_run = 1;
        else if (repair && !uuid && strcmp(argv[i], "--uuid") == 0 && i + 1 < argc) uuid = argv[++i];
        else if (!dev && argv[i][0] != '-') dev = argv[i];
        else {
            usage();
            return ULA_EXIT_USAGE;
        }
    }
    if (!dev || (repair && !uuid)) {
        usage();
        return ULA_EXIT_USAGE;
    }
    if (geteuid() != 0) {
        /* Tests use image files in a directory of their own. */
        const char *dir = getenv("ULA_TEST_FSCK_DIR");
        char real[PATH_MAX];
        if (!dir || !realpath(dir, real) || !FMT_OK(undo_dir, sizeof(undo_dir), "%s", real)) {
            fprintf(stderr, "ula-fsck runs as root via ula-tierc-broker (tests: set ULA_TEST_FSCK_DIR)\n");
            return ULA_EXIT_UNAVAIL;
        }
        test_mode = 1;
    }
    umask(077);
    (void)seconds_left();
    static struct target t;
    int rc = prepare(&t, dev);
    if (rc != ULA_EXIT_OK) return rc;
    return repair ? do_repair(&t, uuid, dry_run) : do_check(&t);
}
