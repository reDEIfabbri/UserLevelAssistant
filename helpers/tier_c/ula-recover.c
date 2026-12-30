/* ula-recover: copy a failing disk and find files in the copy, with the
 * distribution's ddrescue, testdisk and photorec, via ula-tierc-broker only.
 *
 * This helper chooses the commands and confines the tools (ula_tool.c): UID 0
 * without capabilities, no network, Landlock.
 *   - ddrescue may read the one device and write the one result directory;
 *     photorec and testdisk get no device at all, only the copy, read-only;
 *   - results always go to /var/lib/ula-recover/<name> (0700 root). The output
 *     has numbers only: no content, labels or file names;
 *   - a device in use, or a target on the same disk, is refused;
 *   - a continued copy has to come from the same disk;
 *   - a run can take many hours. A supervisor process owns it: it holds the
 *     lock, ends the tool when the target runs full or the operator stops it,
 *     and writes the outcome. The helper itself answers after TOTAL_S. */
#define _GNU_SOURCE
#include "ula_disk.h"
#include "ula_sandbox.h"
#include "ula_sha256.h"
#include "ula_tool.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/fs.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>

#define RECOVER_DIR "/var/lib/ula-recover"
#define MIB ((uint64_t)1024 * 1024)
#define RESERVE (1024 * MIB)      /* always left free on the target */
#define TOTAL_S 840               /* ulad waits 900 s */
#define RUN_S (14 * 24 * 3600)    /* one run; a copy can be continued */
#define MAX_FILES 500000
#define FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

static int test_mode;
static uint64_t reserve = RESERVE;
static int total_s = TOTAL_S;
static char root_dir[PATH_MAX / 4] = RECOVER_DIR;
static struct ula_tool_result res;

/* photorec's names of file types that people miss. "everything" would drown
 * them: 802 of 822 finds in a test image were wrong. mov covers mp4 and heic,
 * zip covers docx, xlsx and odt, doc is the old Office format. */
static const char *const file_types[] = { "jpg", "png", "gif", "tif", "riff", "mov", "mkv", "mp3", "ogg", "flac", "pdf", "doc",
                                          "zip", "txt", "sqlite", "psd", "xcf", "7z", "rar", "gz", "tar", "bz2", "orf", "raf" };
#define N_TYPES (sizeof(file_types) / sizeof(file_types[0]))
/* gz, bz2, tar and txt match a lot of system data; only on request. */
static const char default_types[] = "jpg,png,gif,tif,riff,mov,mkv,mp3,ogg,flac,pdf,doc,zip,sqlite,psd,xcf,7z,rar,orf,raf";

struct job {
    char name[40];
    char dir[PATH_MAX / 2];
    char img[PATH_MAX], map[PATH_MAX];
    int lock;
};

struct source {
    char node[PATH_MAX];
    char kname[64];
    int fd; /* O_EXCL: nobody can mount it meanwhile */
    uint64_t size;
    unsigned sector;
    char model[64], health[16], id[65];
    int has_serial;
};

struct progress {
    uint64_t rescued, bad, pending, total; /* bytes; pending: not tried yet */
    int valid;
};

static void usage(void) {
    fprintf(stderr, "Usage: ula-recover image [--dry-run] <block-dev> <name>\n"
                    "       ula-recover retry [--dry-run] <block-dev> <name>\n"
                    "       ula-recover partitions <name>\n"
                    "       ula-recover files [--dry-run] [--types <jpg,pdf,...>] <name>\n"
                    "       ula-recover status [<name>]\n"
                    "       ula-recover stop <name>\n"
                    "File types:");
    for (size_t i = 0; i < N_TYPES; i++) fprintf(stderr, " %s", file_types[i]);
    fputc('\n', stderr);
}

static long now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

/* ---- small files --------------------------------------------------------- */

static ssize_t read_small(const char *path, char *buf, size_t sz) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    ssize_t n = fd < 0 ? -1 : read(fd, buf, sz - 1);
    if (fd >= 0) close(fd);
    buf[n > 0 ? n : 0] = '\0';
    return n;
}

static int write_small(const struct job *j, const char *file, const char *text) {
    char tmp[PATH_MAX], path[PATH_MAX];
    if (!FMT_OK(path, sizeof(path), "%s/%s", j->dir, file) || !FMT_OK(tmp, sizeof(tmp), "%s/%s.new", j->dir, file)) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    int ok = write(fd, text, strlen(text)) == (ssize_t)strlen(text) && fsync(fd) == 0;
    close(fd);
    return ok && rename(tmp, path) == 0 ? 0 : -1;
}

/* Value of " key=" in a line that this helper wrote. */
static int field(const char *text, const char *key, char *out, size_t sz) {
    char k[32];
    snprintf(k, sizeof(k), " %s=", key);
    const char *p = strstr(text, k);
    out[0] = '\0';
    if (!p) return -1;
    p += strlen(k);
    size_t n = strcspn(p, " \n");
    if (n >= sz) return -1;
    memcpy(out, p, n);
    out[n] = '\0';
    return 0;
}

static void clean(char *s) {
    char *o = s;
    int gap = 0;
    for (char *p = s; *p; p++) {
        if (isalnum((unsigned char)*p) || strchr("-._+/()", *p)) {
            if (gap && o != s) *o++ = '_';
            *o++ = *p;
            gap = 0;
        } else gap = 1;
    }
    *o = '\0';
}

/* ---- the result directory ------------------------------------------------ */

static int valid_name(const char *n) {
    size_t len = strlen(n);
    if (len < 1 || len > 32 || n[0] == '-') return 0;
    for (; *n; n++) {
        if (!isalnum((unsigned char)*n) && *n != '_' && *n != '-') return 0;
    }
    return 1;
}

static int private_dir(const char *path, mode_t forbidden) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & forbidden) == 0;
}

static int open_job(struct job *j, const char *name, int create) {
    memset(j, 0, sizeof(*j));
    j->lock = -1;
    snprintf(j->name, sizeof(j->name), "%s", name);
    if (create && mkdir(root_dir, 0700) != 0 && errno != EEXIST) {
        fprintf(stderr, "UNAVAILABLE: cannot create %s: %s\n", root_dir, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    snprintf(j->dir, sizeof(j->dir), "%s/%s", root_dir, name);
    snprintf(j->img, sizeof(j->img), "%s/disk.img", j->dir);
    snprintf(j->map, sizeof(j->map), "%s/disk.map", j->dir);
    if (!private_dir(root_dir, 022) && (create || access(root_dir, F_OK) == 0)) {
        fprintf(stderr, "UNAVAILABLE: %s must be a directory of root that nobody else can write\n", root_dir);
        return ULA_EXIT_UNAVAIL;
    }
    if (create && mkdir(j->dir, 0700) != 0 && errno != EEXIST) {
        fprintf(stderr, "UNAVAILABLE: cannot create %s: %s\n", j->dir, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    if (access(j->dir, F_OK) != 0) {
        if (!create) printf("RECOVER_NONE name=%s: there is no copy with this name (ula-recover status lists them)\n", name);
        return ULA_EXIT_ERR;
    }
    if (!private_dir(j->dir, 077)) {
        fprintf(stderr, "UNAVAILABLE: %s is not private to root. The target needs a Linux file system such as ext4, not FAT, exFAT or NTFS\n", j->dir);
        if (create) rmdir(j->dir); /* only if still empty */
        return ULA_EXIT_UNAVAIL;
    }
    return ULA_EXIT_OK;
}

/* 0: locked, 1: a run is going on, -1: error */
static int lock_job(struct job *j) {
    char path[PATH_MAX];
    if (!FMT_OK(path, sizeof(path), "%s/lock", j->dir)) return -1;
    j->lock = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (j->lock < 0) return -1;
    if (flock(j->lock, LOCK_EX | LOCK_NB) == 0) return 0;
    const int busy = errno == EWOULDBLOCK;
    close(j->lock);
    j->lock = -1;
    return busy ? 1 : -1;
}

static int is_running(const struct job *j) {
    struct job probe = *j;
    int r = lock_job(&probe);
    if (r == 0) close(probe.lock);
    return r == 1;
}

/* ---- progress ------------------------------------------------------------ */

/* ddrescue's map file: comments, one line with the current position, then
 * "position size status". */
static struct progress read_map(const char *path, uint64_t total) {
    struct progress p = { .total = total };
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
    if (!f) {
        if (fd >= 0) close(fd);
        return p;
    }
    char line[256];
    int first = 1;
    uint64_t end = 0;
    p.valid = 1;
    while (p.valid && fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (first) {
            first = 0;
            continue;
        }
        uint64_t pos, size;
        char st;
        if (sscanf(line, "0x%" SCNx64 " 0x%" SCNx64 " %c", &pos, &size, &st) != 3 || pos != end || size > UINT64_MAX - pos) p.valid = 0;
        else {
            end = pos + size;
            if (st == '+') p.rescued += size;
            else if (st == '-' || st == '/') p.bad += size;
            else if (st == '?' || st == '*') p.pending += size;
            else p.valid = 0;
        }
    }
    fclose(f);
    if (first || end > total) p.valid = 0;
    if (p.valid) p.pending += total - end;
    else p.rescued = p.bad = p.pending = 0;
    return p;
}

static uint64_t image_size(const struct job *j) {
    char path[PATH_MAX], text[512], v[32];
    if (!FMT_OK(path, sizeof(path), "%s/info", j->dir) || read_small(path, text, sizeof(text)) <= 0 || field(text, "size", v, sizeof(v)) != 0) return 0;
    return strtoull(v, NULL, 10);
}

struct ext_count {
    char ext[12];
    uint64_t n;
};

/* Counts what photorec found. Only the extensions leave this function, and
 * only short plain ones: names can come from inside the files. */
static uint64_t count_files(const char *dir, struct ext_count *ext, size_t max, size_t *used, uint64_t *bytes) {
    uint64_t total = 0;
    DIR *d = opendir(dir);
    *used = 0;
    *bytes = 0;
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (strncmp(e->d_name, "rec", 3) != 0) continue;
        int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        DIR *s = fd < 0 ? NULL : fdopendir(fd);
        if (!s) {
            if (fd >= 0) close(fd);
            continue;
        }
        for (struct dirent *f; (f = readdir(s)) != NULL;) {
            struct stat st;
            if (f->d_name[0] == '.' || strcmp(f->d_name, "report.xml") == 0) continue;
            if (fstatat(dirfd(s), f->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode)) continue;
            total++;
            *bytes += (uint64_t)st.st_size;
            const char *dot = strrchr(f->d_name, '.');
            char x[12] = "other";
            size_t n = dot ? strlen(dot + 1) : 0;
            if (n >= 1 && n <= 6) {
                size_t i = 0;
                for (; i < n && isalnum((unsigned char)dot[1 + i]); i++) x[i] = (char)tolower((unsigned char)dot[1 + i]);
                x[i] = '\0';
                if (i != n) strcpy(x, "other");
            }
            size_t k = 0;
            while (k < *used && strcmp(ext[k].ext, x) != 0) k++;
            if (k == *used) {
                if (*used == max) k = max - 1; /* the last one collects the rest */
                else {
                    strcpy(ext[k].ext, *used == max - 1 ? "other" : x);
                    ext[(*used)++].n = 0;
                }
            }
            ext[k].n++;
        }
        closedir(s);
    }
    if (d) closedir(d);
    return total;
}

static int by_count(const void *a, const void *b) {
    const struct ext_count *x = a, *y = b;
    return x->n < y->n ? 1 : x->n > y->n ? -1 : strcmp(x->ext, y->ext);
}

/* The newest files-<time> directory. */
static int newest_files_dir(const struct job *j, char *name, size_t sz) {
    DIR *d = opendir(j->dir);
    name[0] = '\0';
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) {
        if (strncmp(e->d_name, "files-", 6) == 0 && strlen(e->d_name) < sz && strcmp(e->d_name, name) > 0) strcpy(name, e->d_name);
    }
    if (d) closedir(d);
    return name[0] ? 0 : -1;
}

static void print_status(const struct job *j, int details) {
    char path[PATH_MAX], state[512], info[512], op[16], st[24], started[24], model[72], sub[64];
    snprintf(path, sizeof(path), "%s/state", j->dir);
    read_small(path, state, sizeof(state));
    snprintf(path, sizeof(path), "%s/info", j->dir);
    read_small(path, info, sizeof(info));
    if (field(state, "op", op, sizeof(op)) != 0) strcpy(op, "none");
    if (field(state, "state", st, sizeof(st)) != 0) strcpy(st, "not_started");
    const int running = is_running(j);
    /* The outcome is written before the lock is released. */
    if (running && strcmp(st, "running") != 0) strcpy(st, "starting");
    if (!running && strcmp(st, "running") == 0) strcpy(st, "interrupted");
    field(info, "model", model, sizeof(model));
    const uint64_t size = image_size(j);
    const struct progress p = read_map(j->map, size);
    printf("RECOVER name=%s op=%s state=%s", j->name, op, st);
    if (running && field(state, "started", started, sizeof(started)) == 0) {
        const long long min = ((long long)time(NULL) - atoll(started)) / 60;
        if (min >= 0) printf(" running_min=%lld", min);
    }
    printf(" disk_mib=%" PRIu64, size / MIB);
    if (p.valid) {
        /* Rounded down: 100.00 only if everything is there. */
        const uint64_t pct = p.total ? (uint64_t)((__uint128_t)p.rescued * 10000 / p.total) : 0;
        printf(" rescued_mib=%" PRIu64 " rescued_pct=%" PRIu64 ".%02" PRIu64 " bad_kib=%" PRIu64 " not_tried_mib=%" PRIu64, p.rescued / MIB,
               pct / 100, pct % 100, (p.bad + 1023) / 1024, (p.pending + MIB - 1) / MIB);
    } else printf(" copy=%s", access(j->map, F_OK) == 0 ? "map_unreadable" : "no_progress_yet");
    printf(" model=%s\n", model[0] ? model : "unknown");
    if (!details) return;
    if (newest_files_dir(j, sub, sizeof(sub)) == 0 && FMT_OK(path, sizeof(path), "%s/%s", j->dir, sub)) {
        struct ext_count ext[64];
        size_t used;
        uint64_t bytes, n = count_files(path, ext, sizeof(ext) / sizeof(ext[0]), &used, &bytes);
        printf("FILES found=%" PRIu64 " size_mib=%" PRIu64 " dir=%s\n", n, bytes / MIB, path);
        qsort(ext, used, sizeof(ext[0]), by_count);
        if (used) printf("TYPES");
        for (size_t i = 0; i < used && i < 20; i++) printf(" %s=%" PRIu64, ext[i].ext, ext[i].n);
        if (used) printf("%s\n", used > 20 ? " ..." : "");
        if (n && !running) printf("NOTE names, folders and dates are lost, and some files may be damaged. Only the operator can look at them, as root\n");
    }
    if (strcmp(st, "interrupted") == 0 || strcmp(st, "stopped") == 0)
        printf("NOTE %s\n", strcmp(op, "files") == 0 ? "a search cannot be continued; a new one starts from the beginning"
                                                     : "the same ula-recover command continues the copy");
    if (strcmp(st, "no_space") == 0)
        printf("NOTE stopped because less than %" PRIu64 " MiB were free in %s. The operator has to make room there\n", reserve / MIB, root_dir);
    if (strcmp(st, "too_many_files") == 0) printf("NOTE stopped after about %d files. Search for fewer types with --types\n", MAX_FILES);
    if (strcmp(st, "failed") == 0) printf("NOTE the tool ended with an error. If the disk has disappeared, it may have failed completely: ask the operator\n");
    if (!running && p.valid && p.pending == 0 && p.bad > 0 && strcmp(op, "files") != 0)
        printf("NOTE the rest could not be read. ula-recover files works on what was copied; retry tries the bad areas again, which strains the disk\n");
    if (!running && p.valid && p.bad > p.total / 10)
        printf("NOTE so much is unreadable that the disk may have dropped out during the copy. Ask the operator to check its cable and power before a retry\n");
}

/* ---- the source ---------------------------------------------------------- */

static int valid_path(const char *p) {
    if (strncmp(p, test_mode ? "/" : "/dev/", test_mode ? 1 : 5) != 0 || strlen(p) > 200 || strstr(p, "..")) return 0;
    for (; *p; p++) {
        if (!isalnum((unsigned char)*p) && !strchr("/._+-", *p)) return 0;
    }
    return 1;
}

/* Hashes what identifies the disk, not its device name, which can change. */
static void identify(struct source *s) {
    static const char *const attrs[] = { "device/model", "device/serial", "device/wwid", "wwid", "device/vpd_pg80", "device/cid", "dm/uuid", "md/uuid" };
    ula_sha256_ctx c;
    uint8_t sum[32];
    char path[PATH_MAX], sys[PATH_MAX], buf[512];
    ula_sha256_init(&c);
    ula_sha256_update(&c, &s->size, sizeof(s->size));
    snprintf(path, sizeof(path), "/sys/class/block/%.60s", s->kname);
    if (s->kname[0] && realpath(path, sys)) {
        char start[32];
        if (FMT_OK(path, sizeof(path), "%.4000s/start", sys) && read_small(path, start, sizeof(start)) > 0) {
            ula_sha256_update(&c, start, strlen(start));
            *strrchr(sys, '/') = '\0';
        }
        for (size_t i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++) {
            if (!FMT_OK(path, sizeof(path), "%.4000s/%s", sys, attrs[i])) continue;
            ssize_t n = read_small(path, buf, sizeof(buf));
            if (n <= 0) continue;
            ula_sha256_update(&c, attrs[i], strlen(attrs[i]));
            ula_sha256_update(&c, buf, (size_t)n);
            if (i == 0) snprintf(s->model, sizeof(s->model), "%.60s", buf);
            else s->has_serial = 1;
        }
    }
    clean(s->model);
    if (!s->model[0]) strcpy(s->model, "unknown");
    ula_sha256_final(&c, sum);
    for (int i = 0; i < 32; i++) sprintf(s->id + 2 * i, "%02x", sum[i]);
}

static int open_source(struct source *s, const char *path) {
    struct stat st;
    memset(s, 0, sizeof(*s));
    s->sector = 512;
    if (!realpath(path, s->node) || (!test_mode && strncmp(s->node, "/dev/", 5) != 0)) {
        fprintf(stderr, "UNAVAILABLE: no such device: %s\n", path);
        return ULA_EXIT_UNAVAIL;
    }
    /* Look before opening: opening some character devices has effects. */
    if (stat(s->node, &st) != 0 || !(S_ISBLK(st.st_mode) || (test_mode && S_ISREG(st.st_mode)))) {
        fprintf(stderr, "%s is not a block device\n", s->node);
        return ULA_EXIT_USAGE;
    }
    s->fd = open(s->node, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW | (S_ISBLK(st.st_mode) ? O_EXCL : 0));
    if (s->fd < 0 && errno == EBUSY) {
        printf("RECOVER_IN_USE dev=%s: mounted, part of a volume in use, or already being copied\n", s->node);
        printf("NOTE a disk that changes during the copy gives a useless copy. The running system's own disk needs a rescue system\n");
        return ULA_EXIT_ERR;
    }
    struct stat now;
    if (s->fd < 0 || fstat(s->fd, &now) != 0 || now.st_rdev != st.st_rdev || (now.st_mode & S_IFMT) != (st.st_mode & S_IFMT)) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s\n", s->node, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    if (S_ISREG(st.st_mode)) s->size = (uint64_t)st.st_size;
    else {
        char link[64], sys[PATH_MAX];
        int ss = 0;
        if (ioctl(s->fd, BLKGETSIZE64, &s->size) != 0) s->size = 0;
        if (ioctl(s->fd, BLKSSZGET, &ss) == 0 && ss >= 512 && ss <= 65536) s->sector = (unsigned)ss;
        snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", major(st.st_rdev), minor(st.st_rdev));
        if (realpath(link, sys)) snprintf(s->kname, sizeof(s->kname), "%.60s", strrchr(sys, '/') + 1);
    }
    if (s->size == 0) {
        printf("RECOVER_NO_MEDIUM dev=%s: it reports no size. Either no medium is inserted or the disk no longer works at all\n", s->node);
        return ULA_EXIT_ERR;
    }
    identify(s);
    ula_disk_health(s->kname, s->health);
    return ULA_EXIT_OK;
}

/* ---- the target ---------------------------------------------------------- */

struct place {
    char kname[64];   /* the device below the file system; empty if unknown */
    int own_mount;    /* the operator mounted something there */
    int btrfs;
    uint64_t avail;
};

static void find_place(struct place *p) {
    struct stat st, up;
    struct statvfs v;
    char link[PATH_MAX], sys[PATH_MAX];
    memset(p, 0, sizeof(*p));
    if (statvfs(root_dir, &v) == 0) p->avail = (uint64_t)v.f_bavail * v.f_frsize;
    if (stat(root_dir, &st) != 0) return;
    snprintf(link, sizeof(link), "%s/..", root_dir);
    p->own_mount = stat(link, &up) == 0 && up.st_dev != st.st_dev;
    dev_t dev = st.st_dev;
    if (major(dev) == 0) {
        /* btrfs has a device number of its own: ask the mount table. */
        struct statx sx;
        if (statx(AT_FDCWD, root_dir, 0, STATX_MNT_ID, &sx) != 0 || !(sx.stx_mask & STATX_MNT_ID)) return;
        FILE *f = fopen("/proc/self/mountinfo", "re");
        char line[8192], type[64], src[PATH_MAX];
        dev = 0;
        while (f && fgets(line, sizeof(line), f)) {
            const char *sep = strstr(line, " - ");
            if (strtoull(line, NULL, 10) != sx.stx_mnt_id || !sep || sscanf(sep + 3, "%63s %4095s", type, src) != 2) continue;
            p->btrfs = strcmp(type, "btrfs") == 0;
            if (stat(src, &st) == 0 && S_ISBLK(st.st_mode)) dev = st.st_rdev;
        }
        if (f) fclose(f);
        if (dev == 0) return;
    }
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", major(dev), minor(dev));
    if (realpath(link, sys)) snprintf(p->kname, sizeof(p->kname), "%.60s", strrchr(sys, '/') + 1);
}

/* A btrfs can lie on several devices: adds the others. */
static void add_btrfs(const char *kname, struct ula_disks *out) {
    char path[PATH_MAX];
    DIR *all = opendir("/sys/fs/btrfs");
    for (struct dirent *e; all && (e = readdir(all)) != NULL;) {
        snprintf(path, sizeof(path), "/sys/fs/btrfs/%.60s/devices/%.60s", e->d_name, kname);
        if (e->d_name[0] == '.' || access(path, F_OK) != 0) continue;
        *strrchr(path, '/') = '\0';
        DIR *d = opendir(path);
        for (struct dirent *m; d && (m = readdir(d)) != NULL;) {
            if (m->d_name[0] != '.') ula_disks_below(m->d_name, out, 0);
        }
        if (d) closedir(d);
    }
    if (all) closedir(all);
}

/* 1: source and target share a disk, 0: they do not, -1: unknown */
static int shares_disk(const struct ula_disks *a, const struct ula_disks *b) {
    for (int i = 0; i < a->n; i++) {
        for (int k = 0; k < b->n; k++) {
            if (strcmp(a->name[i], b->name[k]) == 0) return 1;
        }
    }
    return a->n == 0 || b->n == 0 || a->more || b->more ? -1 : 0;
}

/* ---- running a tool ------------------------------------------------------ */

static uint64_t free_now(void) {
    struct statvfs v;
    return statvfs(root_dir, &v) == 0 ? (uint64_t)v.f_bavail * v.f_frsize : 0;
}

static int rec_dirs(const char *dir) {
    int n = 0;
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d)) != NULL;) n += strncmp(e->d_name, "rec", 3) == 0;
    if (d) closedir(d);
    return n;
}

static void write_state(const struct job *j, const char *op, const char *state, long long started, int status) {
    char text[256];
    snprintf(text, sizeof(text), "RECOVER_STATE op=%s state=%s started=%lld ended=%lld status=%d\n", op, state, started,
             strcmp(state, "running") == 0 ? 0LL : (long long)time(NULL), status);
    (void)write_small(j, "state", text);
}

/* Owns one run: starts the tool, watches it, records the outcome. Holds the
 * lock until every process of the run is gone. files_dir: for photorec. */
static void supervise(const struct job *j, const char *op, const struct ula_tool *t, const char *files_dir) {
    char stop[PATH_MAX];
    const long long started = (long long)time(NULL);
    int null = open("/dev/null", O_RDWR | O_CLOEXEC);
    if (null < 0 || dup2(null, 0) < 0 || dup2(null, 1) < 0 || dup2(null, 2) < 0) _exit(1);
    setsid();
    signal(SIGPIPE, SIG_IGN);
    prctl(PR_SET_CHILD_SUBREAPER, 1);
    snprintf(stop, sizeof(stop), "%s/stop", j->dir);
    unlink(stop);
    write_state(j, op, "running", started, -1);
    pid_t self = getpid(), pid = fork();
    if (pid == 0) {
        setpgid(0, 0); /* the runner, the tool, and whatever the tool starts */
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != self) _exit(126);
        if (ula_tool_run(t, &res) != 0) _exit(126);
        _exit(res.running ? 125 : res.status < 0 || res.status > 124 ? 124 : res.status);
    }
    if (pid > 0) setpgid(pid, pid); /* both, so that it is done before the first kill */
    const char *why = NULL;
    int st = 0, done = pid < 0;
    while (!done) {
        for (int i = 0; i < 10 && !done; i++) {
            if (waitpid(pid, &st, WNOHANG) == pid) done = 1;
            else usleep(200000);
        }
        if (done) break;
        if (access(stop, F_OK) == 0) why = "stopped";
        else if (free_now() < reserve) why = "no_space";
        else if (files_dir && rec_dirs(files_dir) > MAX_FILES / 500) why = "too_many_files"; /* 500 in each */
        if (why) {
            kill(-pid, SIGKILL);
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
            }
            done = 1;
        }
    }
    while (waitpid(-1, NULL, 0) > 0 || errno == EINTR) {
    }
    const int status = pid >= 0 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    if (!why) why = status == 0 ? "finished" : status == 125 ? "time_limit" : free_now() < reserve ? "no_space" : "failed";
    unlink(stop);
    write_state(j, op, why, started, status);
    _exit(0);
}

/* Starts the run and waits for it, at most until total_s. */
static int run_job(struct job *j, const char *op, const struct ula_tool *t, const char *files_dir) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return ULA_EXIT_ERR;
    if (pid == 0) supervise(j, op, t, files_dir);
    close(j->lock); /* the supervisor has it now */
    j->lock = -1;
    if (t->hold_fd >= 0) close(t->hold_fd);
    const long end = now_s() + total_s;
    int st, running = 1;
    while (running && now_s() < end) {
        if (waitpid(pid, &st, WNOHANG) == pid) running = 0;
        else usleep(200000);
    }
    if (running) {
        printf("RECOVER_RUNNING name=%s: not finished after %d minutes and still going. ula-recover status %s shows the progress\n", j->name,
               total_s / 60, j->name);
        print_status(j, 1);
        return ULA_EXIT_ERR;
    }
    print_status(j, 1);
    char path[PATH_MAX], text[512], state[24];
    snprintf(path, sizeof(path), "%s/state", j->dir);
    read_small(path, text, sizeof(text));
    return field(text, "state", state, sizeof(state)) == 0 && strcmp(state, "finished") == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

static int need_tool(const char *name, const char *debian, const char *arch, char *out, size_t sz) {
    if (ula_tool_find(name, out, sz) == 0) return ULA_EXIT_OK;
    const char *package = access("/usr/bin/pacman", X_OK) == 0 ? arch : debian;
    printf("TOOL_MISSING tool=%s package=%s\n", name, package);
    printf("NOTE run: ula-pkg-install check -- %s. If it is available, request the install; otherwise make another plan\n", package);
    return ULA_EXIT_UNAVAIL;
}

static int busy(const struct job *j) {
    printf("RECOVER_BUSY name=%s: a copy or search is still running\n", j->name);
    print_status(j, 1);
    return ULA_EXIT_ERR;
}

/* ---- image, retry -------------------------------------------------------- */

static int do_copy(const char *dev, const char *name, int retry, int dry_run) {
    static struct source s;
    struct job j;
    char tool[PATH_MAX], path[PATH_MAX], info[512], id[80], sector[16];
    int rc = need_tool("ddrescue", "gddrescue", "ddrescue", tool, sizeof(tool));
    if (rc != ULA_EXIT_OK) return rc;
    /* First, because its device cannot be opened while a copy runs. */
    snprintf(path, sizeof(path), "%s/%s", root_dir, name);
    const int existed = access(path, F_OK) == 0;
    if (retry && !existed) {
        printf("RECOVER_NONE name=%s: there is no copy with this name. Start with ula-recover image\n", name);
        return ULA_EXIT_ERR;
    }
    if ((rc = open_job(&j, name, 1)) != ULA_EXIT_OK) return rc;
    rc = lock_job(&j);
    if (rc != 0) return rc == 1 ? busy(&j) : ULA_EXIT_ERR;
    if ((rc = open_source(&s, dev)) != ULA_EXIT_OK) goto out;

    struct place p;
    struct ula_disks from = { .n = 0 }, to = { .n = 0 };
    find_place(&p);
    ula_disks_below(s.kname, &from, 0);
    ula_disks_below(p.kname, &to, 0);
    if (p.btrfs) add_btrfs(p.kname, &to);
    const int shared = shares_disk(&from, &to);
    if (shared == 1) {
        fprintf(stderr, "SECURITY_DENY: %s is on the disk that is to be copied. The operator has to mount a file system of another disk there\n", root_dir);
        rc = ULA_EXIT_POLICY;
        goto out;
    }

    snprintf(path, sizeof(path), "%s/info", j.dir);
    const int known = read_small(path, info, sizeof(info)) > 0;
    if (known ? (field(info, "id", id, sizeof(id)) != 0 || strcmp(id, s.id) != 0) : (access(j.img, F_OK) == 0 || retry)) {
        fprintf(stderr, "SECURITY_DENY: the copy %s came from a different disk%s. Use another name\n", name, known ? "" : " or is incomplete");
        rc = ULA_EXIT_POLICY;
        goto out;
    }
    const struct progress pr = read_map(j.map, s.size);
    if (access(j.map, F_OK) == 0 && !pr.valid) {
        printf("RECOVER_MAP_DAMAGED name=%s: the progress of this copy cannot be read. Use another name to start again\n", name);
        rc = ULA_EXIT_ERR;
        goto out;
    }
    if (pr.valid && pr.pending == 0 && (pr.bad == 0 || !retry)) {
        close(j.lock);
        print_status(&j, 1);
        printf("NOTE this copy was made earlier; nothing was read from %s now\n", s.node);
        if (!s.has_serial) printf("WARN this device has no serial number, so it could be another one of the same size. If in doubt, copy it under a new name\n");
        printf("NEXT ula-recover partitions %s, or ula-recover files %s\n", name, name);
        return ULA_EXIT_OK;
    }
    struct stat st;
    const uint64_t have = stat(j.img, &st) == 0 ? (uint64_t)st.st_blocks * 512 : 0;
    const uint64_t need = (s.size > have ? s.size - have : 0) + reserve;
    if (p.avail < need) {
        printf("RECOVER_NO_SPACE dir=%s free_mib=%" PRIu64 " needed_mib=%" PRIu64 "\n", root_dir, p.avail / MIB, (need + MIB - 1) / MIB);
        printf("NOTE ask the operator to mount a large enough disk at %s (ext4 or another Linux file system)\n", root_dir);
        rc = ULA_EXIT_ERR;
        goto out;
    }
    if (dry_run) {
        printf("RECOVER_PLAN op=%s dev=%s model=%s size_mib=%" PRIu64 " disk_health=%s name=%s\n", retry ? "retry" : "image", s.node, s.model,
               s.size / MIB, s.health, name);
        printf("TARGET %s free_mib=%" PRIu64 " (%s)\n", j.dir, p.avail / MIB, p.own_mount ? "a file system mounted there" : "on the system's own file system");
        if (pr.valid) printf("CONTINUE an earlier copy: rescued_mib=%" PRIu64 " bad_kib=%" PRIu64 " not_tried_mib=%" PRIu64 "\n", pr.rescued / MIB,
                             (pr.bad + 1023) / 1024, (pr.pending + MIB - 1) / MIB);
        printf("NOTE the disk is only read, never written. The copy holds everything on it, also private files; only root can open it\n");
        if (strcmp(s.health, "FAILED") == 0 || retry)
            printf("WARN %s, and every read can make it worse. For data that cannot be replaced, a data recovery company may be the better choice\n",
                   retry ? "reading bad areas again strains the disk" : "the disk reports that it is failing");
        if (shared < 0) printf("WARN it is not known which disk %s is on. Make sure that it is not the one to be copied\n", root_dir);
        if (!s.has_serial) printf("WARN this device has no serial number: a later continuation cannot tell it from another one of the same size\n");
        rc = ULA_EXIT_OK;
        goto out;
    }
    if (!known) {
        snprintf(info, sizeof(info), "RECOVER_INFO size=%" PRIu64 " id=%s model=%s\n", s.size, s.id, s.model);
        if (write_small(&j, "info", info) != 0) {
            printf("RECOVER_ERR cannot write to %s: %s\n", j.dir, strerror(errno));
            rc = ULA_EXIT_ERR;
            goto out;
        }
    }
    snprintf(sector, sizeof(sector), "%u", s.sector);
    char *image[] = { "ddrescue", "-q", "-n", "-S", "-b", sector, "--mapfile-interval=5", s.node, j.img, j.map, NULL };
    char *again[] = { "ddrescue", "-q", "-r1", "-S", "-b", sector, "--mapfile-interval=5", "-d", s.node, j.img, j.map, NULL };
    if (test_mode) again[7] = s.node, again[8] = j.img, again[9] = j.map, again[10] = NULL; /* tmpfs has no direct reads */
    struct ula_landlock_rule rules[] = { { s.node, ula_ll_ro_dev_mask(), 0 }, { j.dir, ula_ll_rw_mask(), 0 } };
    struct ula_tool t = { .bin = tool, .argv = retry ? again : image, .rules = rules, .n_rules = 2, .hold_fd = s.fd, .timeout_s = RUN_S };
    return run_job(&j, retry ? "retry" : "image", &t, NULL);
out:
    if (!existed && rc != ULA_EXIT_OK) dry_run = 1;
    if (!existed && dry_run) { /* leave nothing behind */
        snprintf(path, sizeof(path), "%s/lock", j.dir);
        unlink(path);
        rmdir(j.dir);
    }
    return rc;
}

/* ---- partitions ---------------------------------------------------------- */

struct row {
    uint64_t start, size; /* sectors */
    char type[32], fs[16];
};

/* testdisk's rows: a name, then "start end size" in sectors, or for a DOS
 * table "C H S  C H S size". What follows in [ ] is a label and is dropped. */
static int parse_rows(const char *text, struct row *rows, int max) {
    unsigned heads = 255, spt = 63, c;
    int n = 0, after_row = 0;
    const char *geo = strstr(text, " - CHS ");
    if (geo && sscanf(geo, " - CHS %u %u %u", &c, &heads, &spt) != 3) heads = 255, spt = 63;
    for (const char *p = text; *p;) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[256];
        snprintf(line, sizeof(line), "%.*s", (int)(len < 255 ? len : 255), p);
        p += len + (nl != NULL);
        char *cut = strchr(line, '[');
        if (cut) *cut = '\0';
        /* Every row is indented; the header with the geometry is not. */
        if (line[0] != ' ') {
            after_row = 0;
            continue;
        }
        /* Numbers from the right. */
        uint64_t num[7];
        int k = 0;
        char *e = line + strlen(line);
        while (k < 7) {
            while (e > line && e[-1] == ' ') e--;
            char *s = e;
            while (s > line && isdigit((unsigned char)s[-1])) s--;
            if (s == e || s == line || s[-1] != ' ') break;
            num[k++] = strtoull(s, NULL, 10);
            e = s;
        }
        if (k != 3 && k != 7) {
            /* The line below a partition names its file system. */
            if (after_row && strncmp(line, "     ", 5) == 0 && isalnum((unsigned char)line[5])) {
                size_t len_fs = strcspn(line + 5, " ,");
                if (len_fs < sizeof(rows[0].fs)) snprintf(rows[n - 1].fs, sizeof(rows[0].fs), "%.*s", (int)len_fs, line + 5);
                clean(rows[n - 1].fs);
            }
            after_row = 0;
            continue;
        }
        after_row = 0;
        *e = '\0';
        char *s = line;
        while (*s == ' ' || isdigit((unsigned char)*s)) s++;
        if (strchr("*PLED", *s) && *s && s[1] == ' ') s += 2;
        while (*s == ' ') s++;
        if (!isalpha((unsigned char)*s)) continue;
        struct row r = { .size = num[0], .start = num[2] };
        if (k == 7) {
            if (num[4] == 0) continue;
            r.start = (num[6] * heads + num[5]) * spt + num[4] - 1;
        }
        snprintf(r.type, sizeof(r.type), "%.31s", s);
        clean(r.type);
        if (r.size == 0 || r.type[0] == '\0' || r.start > UINT64_MAX / 1024 || r.size > UINT64_MAX / 1024) continue;
        int seen = 0;
        for (int i = 0; i < n; i++) seen |= rows[i].start == r.start && rows[i].size == r.size;
        if (seen || n == max) continue;
        rows[n++] = r;
        after_row = 1;
    }
    return n;
}

/* testdisk's log, from the search up to the directory listings: names in
 * those come from the disk. NULL if there was no search. */
static char *search_log(const char *path) {
    static char log[MIB];
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    size_t n = 0;
    for (ssize_t r; fd >= 0 && n < sizeof(log) - 1 && (r = read(fd, log + n, sizeof(log) - 1 - n)) > 0;) n += (size_t)r;
    if (fd >= 0) close(fd);
    for (size_t i = 0; i < n; i++) {
        if (log[i] == '\0') log[i] = '?';
    }
    log[n] = '\0';
    char *from = strstr(log, "\nsearch_part()\n");
    if (!from) return NULL;
    static const char *const ends[] = { "\nDirectory ", "\ninterface_write()" };
    for (int i = 0; i < 2; i++) {
        char *end = strstr(from, ends[i]);
        if (end) end[1] = '\0';
    }
    return from;
}

static void print_rows(const char *source, const struct row *rows, int n, uint64_t size) {
    for (int i = 0; i < n; i++) {
        printf("PART source=%s start_sector=%" PRIu64 " size_mib=%" PRIu64 " type=%s fs=%s%s\n", source, rows[i].start, rows[i].size * 512 / MIB,
               rows[i].type, rows[i].fs[0] ? rows[i].fs : "unknown", (rows[i].start + rows[i].size) * 512 > size ? " beyond_end=yes" : "");
    }
}

static int do_partitions(const char *name) {
    struct job j;
    char tool[PATH_MAX];
    int rc = need_tool("testdisk", "testdisk", "testdisk", tool, sizeof(tool));
    if (rc != ULA_EXIT_OK || (rc = open_job(&j, name, 0)) != ULA_EXIT_OK) return rc;
    rc = lock_job(&j);
    if (rc != 0) return rc == 1 ? busy(&j) : ULA_EXIT_ERR;
    if (access(j.img, F_OK) != 0) {
        printf("RECOVER_NONE name=%s: nothing has been copied yet\n", name);
        return ULA_EXIT_ERR;
    }
    const uint64_t size = image_size(&j);
    char work[PATH_MAX], log[PATH_MAX];
    if (!FMT_OK(work, sizeof(work), "%s/testdisk", j.dir) || !FMT_OK(log, sizeof(log), "%s/testdisk.log", work) ||
        (mkdir(work, 0700) != 0 && errno != EEXIST)) {
        printf("RECOVER_ERR cannot write to %s: %s\n", j.dir, strerror(errno));
        return ULA_EXIT_ERR;
    }
    unlink(log);
    struct ula_landlock_rule rules[] = { { j.img, ula_ll_ro_mask(), 0 }, { work, ula_ll_rw_mask(), 0 } };
    char *list[] = { "testdisk", "/list", j.img, NULL };
    /* The search looks for file systems, so it also works for a lost DOS
     * table; as "gpt" it logs plain sector numbers. No command writes. */
    char *search[] = { "testdisk", "/log", "/cmd", j.img, "partition_gpt,analyze,list", NULL };
    struct ula_tool t = { .bin = tool, .argv = list, .rules = rules, .n_rules = 2, .hold_fd = -1, .cwd = work, .timeout_s = 60 };
    static struct row rows[64];
    printf("PARTITIONS name=%s disk_mib=%" PRIu64 "\n", name, size / MIB);
    if (ula_tool_run(&t, &res) != 0 || res.running || res.status != 0) {
        printf("RECOVER_FAILED testdisk could not read the partition table (status %d)\n", res.status);
        return ULA_EXIT_ERR;
    }
    const int in_table = parse_rows(res.head, rows, 64);
    print_rows("table", rows, in_table, size);
    t.argv = search;
    t.timeout_s = total_s - 120;
    const int ran = ula_tool_run(&t, &res) == 0 && !res.running && res.status == 0;
    char *text = ran ? search_log(log) : NULL;
    unlink(log); /* it has labels and file names */
    rmdir(work);
    if (!text) {
        printf("NOTE the search for lost partitions did not finish\n");
        return in_table ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    const int found = parse_rows(text, rows, 64);
    print_rows("search", rows, found, size);
    if (in_table + found == 0) printf("NOTE no partition found. The disk may be encrypted, empty, or have one file system without a partition table\n");
    else if (in_table == 0) printf("NOTE the partition table is lost or empty, or there never was one. The search can also find partitions of an earlier use of the disk\n");
    return ULA_EXIT_OK;
}

/* ---- files --------------------------------------------------------------- */

static int known_type(const char *s, size_t n) {
    for (size_t i = 0; i < N_TYPES; i++) {
        if (strlen(file_types[i]) == n && strncmp(file_types[i], s, n) == 0) return 1;
    }
    return 0;
}

static int valid_types(const char *t) {
    if (strlen(t) > 200) return 0;
    for (;;) {
        size_t n = strcspn(t, ",");
        if (!known_type(t, n)) return 0;
        if (t[n] == '\0') return 1;
        t += n + 1;
    }
}

static void photorec_script(const char *types, char *out, size_t sz) {
    size_t used = (size_t)snprintf(out, sz, "partition_none,options,fileopt,everything,disable");
    for (const char *p = types;;) {
        size_t n = strcspn(p, ",");
        used += (size_t)snprintf(out + used, sz - used, ",%.*s,enable", (int)n, p);
        if (p[n] == '\0') break;
        p += n + 1;
    }
    snprintf(out + used, sz - used, ",wholespace,search");
}

static int do_files(const char *name, const char *types, int dry_run) {
    struct job j;
    struct place p;
    char tool[PATH_MAX], dir[PATH_MAX], rec[PATH_MAX], stamp[32], script[1024];
    int rc = need_tool("photorec", "testdisk", "testdisk", tool, sizeof(tool));
    if (rc != ULA_EXIT_OK || (rc = open_job(&j, name, 0)) != ULA_EXIT_OK) return rc;
    rc = lock_job(&j);
    if (rc != 0) return rc == 1 ? busy(&j) : ULA_EXIT_ERR;
    const struct progress pr = read_map(j.map, image_size(&j));
    if (access(j.img, F_OK) != 0 || (pr.valid && pr.rescued == 0)) {
        printf("RECOVER_NONE name=%s: nothing has been copied yet\n", name);
        return ULA_EXIT_ERR;
    }
    find_place(&p);
    if (p.avail < 2 * reserve) {
        printf("RECOVER_NO_SPACE dir=%s free_mib=%" PRIu64 " needed_mib=%" PRIu64 "\n", root_dir, p.avail / MIB, 2 * reserve / MIB);
        return ULA_EXIT_ERR;
    }
    if (dry_run) {
        printf("RECOVER_PLAN op=files name=%s types=%s\n", name, types);
        printf("TARGET %s free_mib=%" PRIu64 " (%s)\n", j.dir, p.avail / MIB, p.own_mount ? "a file system mounted there" : "on the system's own file system");
        printf("NOTE the search reads only the copy. It stops when less than %" PRIu64 " MiB are free. The assistant sees only how many files of each type were found\n", reserve / MIB);
        if (pr.valid && pr.pending) printf("WARN the copy is not complete: not_tried_mib=%" PRIu64 "\n", (pr.pending + MIB - 1) / MIB);
        if (pr.valid && p.avail < pr.rescued) printf("WARN the found files can need up to %" PRIu64 " MiB, more than is free\n", pr.rescued / MIB);
        return ULA_EXIT_OK;
    }
    time_t now = time(NULL);
    struct tm tm;
    strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", gmtime_r(&now, &tm));
    if (!FMT_OK(dir, sizeof(dir), "%s/files-%s", j.dir, stamp) || !FMT_OK(rec, sizeof(rec), "%s/rec", dir) || mkdir(dir, 0700) != 0) {
        printf("RECOVER_ERR cannot create a directory in %s: %s\n", j.dir, strerror(errno));
        return ULA_EXIT_ERR;
    }
    photorec_script(types, script, sizeof(script));
    char *argv[] = { "photorec", "/d", rec, "/cmd", j.img, script, NULL };
    struct ula_landlock_rule rules[] = { { j.img, ula_ll_ro_mask(), 0 }, { dir, ula_ll_rw_mask(), 0 } };
    struct ula_tool t = { .bin = tool, .argv = argv, .rules = rules, .n_rules = 2, .hold_fd = -1, .timeout_s = RUN_S };
    return run_job(&j, "files", &t, dir);
}

/* ---- status, stop -------------------------------------------------------- */

static int do_status(const char *name) {
    struct job j;
    if (name) {
        int rc = open_job(&j, name, 0);
        if (rc == ULA_EXIT_OK) print_status(&j, 1);
        return rc;
    }
    DIR *d = opendir(root_dir);
    int n = 0;
    for (struct dirent *e; d && n < 50 && (e = readdir(d)) != NULL;) {
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%.60s/info", root_dir, e->d_name);
        if (!valid_name(e->d_name) || access(path, F_OK) != 0 || open_job(&j, e->d_name, 0) != ULA_EXIT_OK) continue;
        print_status(&j, 0);
        n++;
    }
    if (d) closedir(d);
    if (n == 0) printf("RECOVER_NONE no copies in %s\n", root_dir);
    return ULA_EXIT_OK;
}

static int do_stop(const char *name) {
    struct job j;
    int rc = open_job(&j, name, 0);
    if (rc != ULA_EXIT_OK) return rc;
    if (is_running(&j)) {
        if (write_small(&j, "stop", "stop\n") != 0) {
            printf("RECOVER_ERR cannot write to %s: %s\n", j.dir, strerror(errno));
            return ULA_EXIT_ERR;
        }
        for (int i = 0; i < 300 && is_running(&j); i++) usleep(200000);
        if (is_running(&j)) {
            /* A process that waits for a dying disk cannot be killed. */
            printf("RECOVER_STOPPING name=%s: it ends as soon as the disk answers\n", name);
            return ULA_EXIT_ERR;
        }
    }
    print_status(&j, 1);
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        int min, max, dry;
    } cmds[] = { { "image", 2, 2, 1 }, { "retry", 2, 2, 1 }, { "partitions", 1, 1, 0 }, { "files", 1, 1, 1 }, { "status", 0, 1, 0 }, { "stop", 1, 1, 0 } };
    const char *pos[2] = { NULL, NULL }, *types = NULL;
    int dry_run = 0, n = 0, c = -1;
    for (size_t i = 0; argc > 1 && i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        if (strcmp(argv[1], cmds[i].name) == 0) c = (int)i;
    }
    int ok = c >= 0;
    for (int i = 2; ok && i < argc; i++) {
        if (strcmp(argv[i], "--dry-run") == 0 && cmds[c].dry) dry_run = 1;
        else if (strcmp(argv[i], "--types") == 0 && c == 3 && !types && i + 1 < argc) types = argv[++i];
        else if (argv[i][0] != '-' && n < 2) pos[n++] = argv[i];
        else ok = 0;
    }
    if (ok) ok = n >= cmds[c].min && n <= cmds[c].max && (n == 0 || valid_name(pos[n - 1])) && (!types || valid_types(types));
    /* Tests use image files and a directory of their own. */
    const char *dir = geteuid() != 0 ? getenv("ULA_TEST_RECOVER_DIR") : NULL;
    test_mode = dir != NULL;
    if (!ok || (c <= 1 && !valid_path(pos[0]))) {
        usage();
        return ULA_EXIT_USAGE;
    }
    if (geteuid() != 0) {
        const char *mib = getenv("ULA_TEST_RECOVER_RESERVE_MIB"), *sec = getenv("ULA_TEST_RECOVER_SECONDS");
        char real[PATH_MAX];
        if (!dir || !realpath(dir, real) || !FMT_OK(root_dir, sizeof(root_dir), "%s", real)) {
            fprintf(stderr, "ula-recover runs as root via ula-tierc-broker (tests: set ULA_TEST_RECOVER_DIR)\n");
            return ULA_EXIT_UNAVAIL;
        }
        if (mib) reserve = strtoull(mib, NULL, 10) * MIB;
        if (sec) total_s = atoi(sec);
    }
    umask(077);
    if (c <= 1) return do_copy(pos[0], pos[1], c == 1, dry_run);
    if (c == 2) return do_partitions(pos[0]);
    if (c == 3) return do_files(pos[0], types ? types : default_types, dry_run);
    return c == 4 ? do_status(pos[0]) : do_stop(pos[0]);
}
