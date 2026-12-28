/* ula-smart-diag: disk health from SMART (SATA) and the NVMe health log.
 *
 * Reading SMART data needs capabilities that would also allow erasing the disk
 * (CAP_SYS_RAWIO: any SG_IO command, CAP_SYS_ADMIN: any NVMe admin command),
 * and seccomp cannot see the command inside the struct an ioctl points to. So
 * the process is split in two after the device has been opened:
 *   - the command child keeps one capability and the device fd. It sends only
 *     the read commands built in ata_command() / nvme_command() and copies the
 *     raw answers into a pipe. Its seccomp filter allows one ioctl request on
 *     that fd, write() to the pipe, and exit.
 *   - the parent drops all capabilities and the device fd before it reads and
 *     decodes the answers, which a broken or hostile disk controls. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/nvme_ioctl.h>
#include <linux/seccomp.h>
#include <scsi/sg.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef LANDLOCK_ACCESS_FS_IOCTL_DEV
#define LANDLOCK_ACCESS_FS_IOCTL_DEV (1ULL << 15)
#endif

#define CMD_TIMEOUT_MS 10000
#define TOTAL_TIMEOUT_S 50
#define DATA_MAX 4096
#define NVME_ERR_ENTRIES 8

enum query { Q_IDENTIFY, Q_STATUS, Q_VALUES, Q_THRESHOLDS, Q_ERRORS, Q_COUNT };

/* One answer in the pipe, always sent whole. */
struct answer {
    int32_t query;
    int32_t err;       /* errno of the ioctl, 0 if it was carried out */
    int32_t status;    /* SCSI status or NVMe status code */
    uint8_t sense[32];
    uint8_t data[DATA_MAX];
};

struct answers {
    int have[Q_COUNT];
    struct answer a[Q_COUNT];
};

struct wants {
    int health, attributes, errors;
};

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-smart-diag --device </dev/sdX|/dev/nvmeN|/dev/nvmeNnM> "
                    "[--health] [--attributes] [--error-log]\n");
}

/* ---- device name ------------------------------------------------------ */

static const char *skip_digits(const char *p) {
    const char *s = p;
    while (*p >= '0' && *p <= '9' && p - s < 4) p++;
    return p == s ? NULL : p;
}

/* Whole disks only: sdX, sdXY, hdX, nvmeN, nvmeNnM. Returns the name after
 * /dev/, or NULL. */
static const char *disk_name(const char *path, int *is_nvme) {
    if (strncmp(path, "/dev/", 5) != 0) return NULL;
    const char *name = path + 5, *p;
    *is_nvme = 0;
    if (strncmp(name, "sd", 2) == 0 || strncmp(name, "hd", 2) == 0) {
        p = name + 2;
        int n = 0;
        while (p[n] >= 'a' && p[n] <= 'z') n++;
        return p[n] == '\0' && (n == 1 || (n == 2 && name[0] == 's')) ? name : NULL;
    }
    if (strncmp(name, "nvme", 4) != 0) return NULL;
    *is_nvme = 1;
    p = skip_digits(name + 4);
    if (p && *p == 'n') p = skip_digits(p + 1);
    return p && *p == '\0' ? name : NULL;
}

/* The node must be the device the kernel lists under that name, so a node
 * with a misleading name cannot select another device. */
static int is_listed_device(int fd, const char *name) {
    static const char *const dirs[] = { "/sys/block", "/sys/class/nvme" };
    struct stat st;
    if (fstat(fd, &st) != 0) return 0;
    for (int i = 0; i < 2; i++) {
        if (i == 0 ? !S_ISBLK(st.st_mode) : !S_ISCHR(st.st_mode)) continue;
        char path[96], buf[32];
        unsigned int maj = 0, min = 0;
        snprintf(path, sizeof(path), "%s/%s/dev", dirs[i], name);
        FILE *f = fopen(path, "r");
        if (!f) return 0;
        int ok = fgets(buf, sizeof(buf), f) != NULL && sscanf(buf, "%u:%u", &maj, &min) == 2;
        fclose(f);
        return ok && maj == major(st.st_rdev) && min == minor(st.st_rdev);
    }
    return 0;
}

/* ---- command child ---------------------------------------------------- */

/* ATA PASS-THROUGH(16) for the five read commands; nothing else can be built. */
static void ata_command(int fd, enum query q, struct answer *a) {
    uint8_t feature = 0, lba_low = 0, command = 0xB0 /* SMART */;
    switch (q) {
        case Q_IDENTIFY:   command = 0xEC; break;                 /* IDENTIFY DEVICE */
        case Q_STATUS:     feature = 0xDA; break;                 /* SMART RETURN STATUS */
        case Q_VALUES:     feature = 0xD0; break;                 /* SMART READ DATA */
        case Q_THRESHOLDS: feature = 0xD1; break;                 /* SMART READ THRESHOLDS */
        case Q_ERRORS:     feature = 0xD5; lba_low = 0x01; break; /* SMART READ LOG: summary error log */
        default: a->err = EINVAL; return;
    }
    int data = q != Q_STATUS;
    uint8_t cdb[16] = {
        0x85,
        (uint8_t)((data ? 4 : 3) << 1), /* PIO data-in, or non-data */
        data ? 0x0E : 0x20,             /* one sector from the device, or return the registers */
        0, feature, 0, (uint8_t)data, 0, lba_low, 0, 0, 0, 0, 0, command, 0
    };
    if (command == 0xB0) {
        cdb[10] = 0x4F; /* SMART signature */
        cdb[12] = 0xC2;
    }
    sg_io_hdr_t h;
    memset(&h, 0, sizeof(h));
    h.interface_id = 'S';
    h.dxfer_direction = data ? SG_DXFER_FROM_DEV : SG_DXFER_NONE;
    h.cmdp = cdb;
    h.cmd_len = sizeof(cdb);
    h.sbp = a->sense;
    h.mx_sb_len = sizeof(a->sense);
    h.dxferp = data ? a->data : NULL;
    h.dxfer_len = data ? 512 : 0;
    h.timeout = CMD_TIMEOUT_MS;
    if (ioctl(fd, SG_IO, &h) != 0) {
        a->err = errno;
    } else if (h.host_status != 0) {
        a->err = EIO;
    } else {
        a->status = h.status;
    }
}

/* NVMe Identify Controller and Get Log Page; nothing else can be built.
 * err_entries: how many error log entries the controller keeps, at most 8. */
static void nvme_command(int fd, enum query q, unsigned int err_entries, struct answer *a) {
    struct nvme_admin_cmd c;
    memset(&c, 0, sizeof(c));
    switch (q) {
        case Q_IDENTIFY:
            c.opcode = 0x06;
            c.cdw10 = 1;
            c.data_len = 4096;
            break;
        case Q_VALUES: /* SMART / Health Information */
            c.opcode = 0x02;
            c.nsid = 0xFFFFFFFFU;
            c.data_len = 512;
            c.cdw10 = 0x02 | ((512 / 4 - 1) << 16);
            break;
        case Q_ERRORS: /* Error Information */
            c.opcode = 0x02;
            c.nsid = 0xFFFFFFFFU;
            c.data_len = err_entries * 64;
            c.cdw10 = 0x01 | ((err_entries * 64 / 4 - 1) << 16);
            break;
        default: a->err = EINVAL; return;
    }
    c.addr = (uint64_t)(uintptr_t)a->data;
    c.timeout_ms = CMD_TIMEOUT_MS;
    int rc = ioctl(fd, NVME_IOCTL_ADMIN_CMD, &c);
    if (rc < 0) a->err = errno;
    else a->status = rc;
}

#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define KILL  BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS)
#define LOAD_ARG(n) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[n]))

/* The kernel uses only the low 32 bits of an fd and of an ioctl request. */
static int install_child_seccomp(int dev_fd, int out_fd, unsigned long request) {
    struct sock_filter f[] = {
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ioctl, 0, 6),
        LOAD_ARG(0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)dev_fd, 0, 3),
        LOAD_ARG(1),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)request, 0, 1),
        ALLOW,
        KILL,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_write, 0, 4),
        LOAD_ARG(0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)out_fd, 0, 1),
        ALLOW,
        KILL,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
        ALLOW,
        KILL,
    };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

static void command_child(int dev_fd, int out_fd, int is_nvme, const struct wants *w) {
    static struct answer a;
    uint64_t cap = 1ULL << (is_nvme ? CAP_SYS_ADMIN : CAP_SYS_RAWIO);
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ula_sandbox_set_effective_caps(cap) != 0 ||
        ula_sandbox_keep_only_caps(cap) != 0 ||
        install_child_seccomp(dev_fd, out_fd, is_nvme ? NVME_IOCTL_ADMIN_CMD : SG_IO) != 0) {
        _exit(ULA_EXIT_UNAVAIL);
    }
    unsigned int err_entries = 1;
    for (int q = 0; q < Q_COUNT; q++) {
        if (q == Q_ERRORS && !w->errors) continue;
        if (is_nvme && (q == Q_STATUS || q == Q_THRESHOLDS)) continue;
        memset(&a, 0, sizeof(a));
        a.query = q;
        if (is_nvme) nvme_command(dev_fd, (enum query)q, err_entries, &a);
        else ata_command(dev_fd, (enum query)q, &a);
        /* The one byte of device data used here, clamped: Error Log Page
         * Entries. Asking for more than the controller has is an error. */
        if (is_nvme && q == Q_IDENTIFY && a.err == 0 && a.status == 0) {
            err_entries = a.data[262] + 1U;
            if (err_entries > NVME_ERR_ENTRIES) err_entries = NVME_ERR_ENTRIES;
        }
        const uint8_t *p = (const uint8_t *)&a;
        for (size_t left = sizeof(a); left > 0;) {
            ssize_t n = write(out_fd, p, left);
            if (n <= 0) _exit(ULA_EXIT_ERR);
            p += n;
            left -= (size_t)n;
        }
    }
    _exit(ULA_EXIT_OK);
}

/* ---- parent: decode --------------------------------------------------- */

/* What reading a pipe, printing and exiting need; everything else (open,
 * ioctl, sockets, exec) fails with EPERM. */
static int install_parent_seccomp(void) {
    static const int allowed[] = {
        __NR_read, __NR_write, __NR_close, __NR_exit_group, __NR_exit, __NR_wait4,
        __NR_fstat, __NR_brk, __NR_mmap, __NR_munmap, __NR_rt_sigreturn, __NR_restart_syscall,
#ifdef __NR_newfstatat
        __NR_newfstatat,
#endif
    };
    struct sock_filter f[2 * sizeof(allowed) / sizeof(allowed[0]) + 1];
    size_t n = 0;
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)allowed[i], 0, 1);
        f[n++] = (struct sock_filter)ALLOW;
    }
    f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
    return ula_sandbox_install_seccomp_prog(f, n);
}

static uint64_t le(const uint8_t *p, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

/* NVMe counters are 128 bit; saturate. */
static uint64_t le128(const uint8_t *p) {
    return le(p + 8, 8) != 0 ? UINT64_MAX : le(p, 8);
}

/* The model name is text chosen by the device and ends up in the prompt:
 * keep letters, digits and a few separators. The serial number, which sits
 * next to it, is never read. swap: ATA strings store each byte pair swapped. */
static void model_name(const uint8_t *src, int swap, char out[41]) {
    int n = 0;
    for (int i = 0; i < 40; i++) {
        uint8_t c = src[swap ? i ^ 1 : i];
        int ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                 c == '.' || c == '-' || c == '/' || c == '+';
        if (ok) out[n++] = (char)c;
        else if (n > 0 && out[n - 1] != '_') out[n++] = '_';
    }
    while (n > 0 && out[n - 1] == '_') n--;
    out[n] = '\0';
    if (n == 0) strcpy(out, "unknown");
}

static int usable(const struct answers *s, enum query q) {
    return s->have[q] && s->a[q].err == 0 && s->a[q].status == 0;
}

static int checksum_ok(const uint8_t *sector) {
    uint8_t sum = 0;
    for (int i = 0; i < 512; i++) sum = (uint8_t)(sum + sector[i]);
    return sum == 0;
}

static const char *attr_name(int id) {
    switch (id) {
        case 1:   return "raw_read_error_rate";
        case 3:   return "spin_up_time";
        case 4:   return "start_stop_count";
        case 5:   return "reallocated_sectors";
        case 7:   return "seek_error_rate";
        case 9:   return "power_on_hours";
        case 10:  return "spin_retry_count";
        case 12:  return "power_cycles";
        case 184: return "end_to_end_errors";
        case 187: return "reported_uncorrectable";
        case 188: return "command_timeouts";
        case 190: return "airflow_temperature";
        case 192: return "power_off_retracts";
        case 193: return "load_cycles";
        case 194: return "temperature";
        case 196: return "reallocation_events";
        case 197: return "pending_sectors";
        case 198: return "offline_uncorrectable";
        case 199: return "interface_crc_errors";
        case 241: return "total_written";
        case 242: return "total_read";
        default:  return "vendor_specific";
    }
}

/* The entry with this ID in a table of 30 entries of 12 bytes, or NULL. */
static const uint8_t *attr_find(const uint8_t *table, int id) {
    for (int i = 0; i < 30; i++) {
        if (table[2 + 12 * i] == id) return table + 2 + 12 * i;
    }
    return NULL;
}

/* 1 = passed, 0 = failing, -1 = not reported. The verdict is in the LBA
 * registers, returned in the sense data (descriptor or fixed format). */
static int ata_verdict(const struct answer *a) {
    const uint8_t *s = a->sense;
    int mid, high;
    if (a->err != 0) return -1;
    if ((s[0] & 0x7F) == 0x72 && s[8] == 0x09) {
        mid = s[17];
        high = s[19];
    } else if ((s[0] & 0x7F) == 0x70) {
        mid = s[10];
        high = s[11];
    } else {
        return -1;
    }
    if (mid == 0x4F && high == 0xC2) return 1;
    if (mid == 0xF4 && high == 0x2C) return 0;
    return -1;
}

static void warn_count(const char *what, uint64_t n, const char *meaning) {
    if (n > 0) printf("WARN %s=%" PRIu64 ": %s\n", what, n, meaning);
}

static int report_ata(const char *dev, const struct wants *w, const struct answers *s) {
    if (!usable(s, Q_IDENTIFY)) {
        fprintf(stderr, "SMART_UNSUPPORTED dev=%s: no answer to ATA commands (SAS disk, or a USB bridge or "
                        "RAID controller that does not pass them on)\n", dev);
        return ULA_EXIT_ERR;
    }
    const uint8_t *id = s->a[Q_IDENTIFY].data;
    char model[41];
    model_name(id + 54, 1, model);
    if ((le(id + 164, 2) & 1) == 0 || (le(id + 170, 2) & 1) == 0) {
        printf("SMART dev=%s model=%s health=UNKNOWN: SMART is %s on this disk\n", dev, model,
               (le(id + 164, 2) & 1) == 0 ? "not supported" : "turned off");
        return ULA_EXIT_ERR;
    }
    const uint8_t *values = usable(s, Q_VALUES) && checksum_ok(s->a[Q_VALUES].data) ? s->a[Q_VALUES].data : NULL;
    const uint8_t *limits = usable(s, Q_THRESHOLDS) && checksum_ok(s->a[Q_THRESHOLDS].data)
                                ? s->a[Q_THRESHOLDS].data : NULL;

    /* A pre-failure attribute at or below its threshold means failing, also
     * when the disk's own verdict does not get through. */
    int verdict = s->have[Q_STATUS] ? ata_verdict(&s->a[Q_STATUS]) : -1;
    int below = 0;
    for (int i = 0; values && limits && i < 30; i++) {
        const uint8_t *v = values + 2 + 12 * i;
        const uint8_t *t = v[0] ? attr_find(limits, v[0]) : NULL;
        if (t && t[1] != 0 && (v[1] & 1) && v[3] <= t[1]) below = v[0];
    }
    if (below) verdict = 0;
    else if (verdict < 0 && values && limits) verdict = 1;

    if (w->health) {
        printf("SMART dev=%s model=%s health=%s", dev, model,
               verdict == 1 ? "PASSED" : verdict == 0 ? "FAILED" : "UNKNOWN");
        uint64_t realloc = 0, pending = 0, offline = 0, crc = 0;
        if (values) {
            const uint8_t *v = attr_find(values, 194);
            if (!v) v = attr_find(values, 190);
            if (v) printf(" temp=%dC", v[5]);
            static const struct { int id; const char *key; } keys[] = {
                { 5, "reallocated" }, { 197, "pending" }, { 198, "uncorrectable" }, { 199, "crc_errors" }, { 9, "power_on_hrs" },
            };
            uint64_t *const keep[] = { &realloc, &pending, &offline, &crc, NULL };
            for (int i = 0; i < 5; i++) {
                if (!(v = attr_find(values, keys[i].id))) continue;
                uint64_t raw = le(v + 5, 4); /* the upper raw bytes are vendor data */
                printf(" %s=%" PRIu64, keys[i].key, raw);
                if (keep[i]) *keep[i] = raw;
            }
        }
        putchar('\n');
        if (verdict == 0) {
            printf("WARN the disk reports that it is failing%s%s: back up its data and replace it\n",
                   below ? "; below threshold: " : "", below ? attr_name(below) : "");
        }
        warn_count("pending", pending, "sectors that could not be read; the files in them may be damaged");
        warn_count("uncorrectable", offline, "sectors the disk could not repair");
        warn_count("reallocated", realloc, "bad sectors were replaced; watch whether the number grows");
        warn_count("crc_errors", crc, "transfer errors since manufacture, usually the SATA cable or connector");
    }
    if (w->attributes) {
        if (!values) printf("ATTR unavailable (no valid answer)\n");
        for (int i = 0; values && i < 30; i++) {
            const uint8_t *v = values + 2 + 12 * i;
            if (v[0] == 0) continue;
            const uint8_t *t = limits ? attr_find(limits, v[0]) : NULL;
            printf("ATTR id=%d name=%s value=%d worst=%d", v[0], attr_name(v[0]), v[3], v[4]);
            if (t) printf(" threshold=%d", t[1]);
            printf(" type=%s raw=%" PRIu64 "\n", (v[1] & 1) ? "prefail" : "old_age", le(v + 5, 6));
        }
    }
    if (w->errors) {
        const uint8_t *log = usable(s, Q_ERRORS) && checksum_ok(s->a[Q_ERRORS].data) ? s->a[Q_ERRORS].data : NULL;
        if (!log) {
            printf("ERRLOG unavailable (no valid answer)\n");
        } else {
            printf("ERRLOG total=%d\n", (int)le(log + 452, 2));
            /* log[1] is the newest of five entries used as a ring. */
            for (int i = 0; log[1] >= 1 && log[1] <= 5 && i < 5; i++) {
                const uint8_t *e = log + 2 + 90 * ((log[1] - 1 - i + 5) % 5) + 60;
                if (e[1] == 0 && e[7] == 0) continue;
                printf("ERR at_hrs=%d error=0x%02x status=0x%02x lba=%" PRIu64 "%s%s\n", (int)le(e + 28, 2), e[1], e[7],
                       le(e + 3, 3) | ((uint64_t)(e[6] & 0x0F) << 24),
                       (e[1] & 0x40) ? " unreadable_sector" : "", (e[1] & 0x80) ? " interface_crc" : "");
            }
        }
    }
    return verdict == 1 ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

static int report_nvme(const char *dev, const struct wants *w, const struct answers *s) {
    if (!usable(s, Q_VALUES)) {
        fprintf(stderr, "SMART_UNSUPPORTED dev=%s: the controller did not return its health log (status 0x%x)\n",
                dev, s->have[Q_VALUES] ? (unsigned int)s->a[Q_VALUES].status : 0U);
        return ULA_EXIT_ERR;
    }
    static const char *const bits[] = {
        "spare blocks are low", "temperature out of range", "reliability degraded by media errors",
        "read-only mode", "backup for volatile memory failed", "persistent memory region read-only",
    };
    const uint8_t *d = s->a[Q_VALUES].data;
    char model[41] = "unknown";
    if (usable(s, Q_IDENTIFY)) model_name(s->a[Q_IDENTIFY].data + 24, 0, model);
    if (w->health) {
        printf("SMART dev=%s model=%s health=%s", dev, model, d[0] == 0 ? "PASSED" : "FAILED");
        if (le(d + 1, 2) != 0) printf(" temp=%dC", (int)le(d + 1, 2) - 273);
        printf(" spare=%d%% used=%d%% media_errors=%" PRIu64 " power_on_hrs=%" PRIu64 "\n",
               d[3], d[5], le128(d + 160), le128(d + 128));
        for (int i = 0; i < 6; i++) {
            if (d[0] & (1 << i)) printf("WARN the disk reports: %s\n", bits[i]);
        }
        if (d[0] & ~2) printf("WARN back up its data and replace it\n");
        warn_count("media_errors", le128(d + 160), "data the disk could not read or verify");
        if (d[5] >= 100) printf("WARN used=%d%%: past the rated write endurance\n", d[5]);
    }
    if (w->attributes) {
        printf("ATTR critical_warning=0x%02x spare=%d%% spare_threshold=%d%% used=%d%%\n", d[0], d[3], d[4], d[5]);
        static const struct { int off; const char *key; } c[] = {
            { 32, "data_units_read" }, { 48, "data_units_written" }, { 64, "host_reads" }, { 80, "host_writes" },
            { 96, "busy_minutes" }, { 112, "power_cycles" }, { 128, "power_on_hours" }, { 144, "unsafe_shutdowns" },
            { 160, "media_errors" }, { 176, "error_log_entries" },
        };
        for (size_t i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
            printf("ATTR %s=%" PRIu64 "%s\n", c[i].key, le128(d + c[i].off), i < 2 ? " (x 512000 bytes)" : "");
        }
    }
    if (w->errors) {
        if (!usable(s, Q_ERRORS)) {
            printf("ERRLOG unavailable (no valid answer)\n");
        } else {
            printf("ERRLOG total=%" PRIu64 "\n", le128(d + 176));
            for (int i = 0; i < NVME_ERR_ENTRIES; i++) {
                const uint8_t *e = s->a[Q_ERRORS].data + 64 * i;
                if (le(e, 8) == 0) continue;
                unsigned int st = (unsigned int)le(e + 12, 2) >> 1;
                printf("ERR n=%" PRIu64 " queue=%d status_type=%u status_code=0x%02x lba=%" PRIu64 " nsid=%" PRIu64 "%s\n",
                       le(e, 8), (int)le(e + 8, 2), (st >> 8) & 7, st & 0xFF, le(e + 16, 8), le(e + 24, 4),
                       ((st >> 8) & 7) == 2 && (st & 0xFF) == 0x81 ? " unreadable_sector" : "");
            }
        }
    }
    return d[0] == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

/* ---- main ------------------------------------------------------------- */

/* Reads whole answers until EOF. Returns -1 if one is cut off or invalid. */
static int read_answers(int fd, struct answers *s) {
    static struct answer a;
    for (;;) {
        size_t got = 0;
        while (got < sizeof(a)) {
            ssize_t n = read(fd, (uint8_t *)&a + got, sizeof(a) - got);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) return -1;
            if (n == 0) break;
            got += (size_t)n;
        }
        if (got == 0) return 0;
        if (got != sizeof(a) || a.query < 0 || a.query >= Q_COUNT) return -1;
        s->a[a.query] = a;
        s->have[a.query] = 1;
    }
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;

    /* No capability is effective except in the steps below that need one. */
    if (ula_sandbox_keep_only_caps((1ULL << CAP_DAC_READ_SEARCH) | (1ULL << CAP_SYS_RAWIO) | (1ULL << CAP_SYS_ADMIN)) != 0 ||
        ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }

    static const char *const denied[] = {
        "-t", "--test", "-X", "--abort", "-s", "--smart", "--set", "-o", "-S", "--format", "--erase", "--sanitize",
        "--write", "--read-sector", "--firmware", "--raw", NULL
    };
    const char *dev = NULL;
    struct wants w = { 0, 0, 0 };
    for (int i = 1; i < argc; i++) {
        for (int d = 0; denied[d]; d++) {
            if (strcmp(argv[i], denied[d]) == 0) {
                fprintf(stderr, "SECURITY_DENY: '%s' blocked; ula-smart-diag only reads health data\n", argv[i]);
                return ULA_EXIT_POLICY;
            }
        }
        if (strcmp(argv[i], "--device") == 0 && i + 1 < argc && !dev) {
            dev = argv[++i];
        } else if (strcmp(argv[i], "--health") == 0) {
            w.health = 1;
        } else if (strcmp(argv[i], "--attributes") == 0) {
            w.attributes = 1;
        } else if (strcmp(argv[i], "--error-log") == 0) {
            w.errors = 1;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }
    if (!dev) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (!w.health && !w.attributes && !w.errors) w.health = 1;
    int is_nvme = 0;
    const char *name = disk_name(dev, &is_nvme);
    if (!name) {
        fprintf(stderr, "Not a whole SATA or NVMe disk (expected /dev/sdX, /dev/nvmeN or /dev/nvmeNnM; "
                        "no partitions, virtio or MMC disks)\n");
        return ULA_EXIT_USAGE;
    }

    struct stat st;
    if (lstat(dev, &st) != 0) {
        fprintf(stderr, "UNAVAILABLE: %s: %s\n", dev, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    if (!S_ISBLK(st.st_mode) && !S_ISCHR(st.st_mode)) {
        fprintf(stderr, "SECURITY_DENY: %s is not a device node\n", dev);
        return ULA_EXIT_POLICY;
    }
    struct ula_landlock_rule rules[] = {
        { "/sys", ula_ll_ro_mask(), 0 },
        { dev, LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_IOCTL_DEV, 0 },
    };
    if (ula_sandbox_apply_landlock(rules, 2) != 0) return ULA_EXIT_UNAVAIL;
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE |
                                    ULA_SECCOMP_DENY_ADMIN) != 0) {
        return ULA_EXIT_UNAVAIL;
    }

    /* Disk nodes are root:disk 0660 (NVMe controllers root:root 0600). */
    (void)ula_sandbox_set_effective_caps(1ULL << CAP_DAC_READ_SEARCH);
    int dev_fd = open(dev, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    int err = errno;
    if (ula_sandbox_set_effective_caps(0) != 0) return ULA_EXIT_UNAVAIL;
    if (dev_fd < 0) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s%s\n", dev, strerror(err),
                err == EACCES ? " (file capabilities missing?)" : "");
        return ULA_EXIT_UNAVAIL;
    }
    if (!is_listed_device(dev_fd, name)) {
        fprintf(stderr, "SECURITY_DENY: %s is not the disk the kernel lists as %s\n", dev, name);
        return ULA_EXIT_POLICY;
    }

    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return ULA_EXIT_ERR;
    pid_t child = fork();
    if (child < 0) return ULA_EXIT_ERR;
    if (child == 0) command_child(dev_fd, pfd[1], is_nvme, &w);

    (void)alarm(TOTAL_TIMEOUT_S); /* a hung disk ends both processes */
    close(dev_fd);
    close(pfd[1]);
    if (ula_sandbox_keep_only_caps(0) != 0 || install_parent_seccomp() != 0) {
        (void)kill(child, SIGKILL);
        return ULA_EXIT_UNAVAIL;
    }
    static struct answers s;
    int rc = read_answers(pfd[0], &s), wst = 0;
    if (waitpid(child, &wst, 0) != child || rc != 0 || !WIFEXITED(wst) || WEXITSTATUS(wst) != 0) {
        fprintf(stderr, "UNAVAILABLE: reading %s failed\n", dev);
        return ULA_EXIT_UNAVAIL;
    }
    for (int q = 0; q < Q_COUNT; q++) {
        if (s.have[q] && (s.a[q].err == EPERM || s.a[q].err == EACCES)) {
            fprintf(stderr, "UNAVAILABLE: the kernel refused to query %s (missing %s?)\n", dev,
                    is_nvme ? "cap_sys_admin" : "cap_sys_rawio");
            return ULA_EXIT_UNAVAIL;
        }
    }
    rc = is_nvme ? report_nvme(dev, &w, &s) : report_ata(dev, &w, &s);
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
