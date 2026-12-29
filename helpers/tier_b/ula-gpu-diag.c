/* ula-gpu-diag: graphics cards, their connectors, clocks, display setup and
 * stuck rings. Read-only, and never what is on the screen.
 *
 * Tier B, cap_dac_read_search=p.
 *
 *   ula-gpu-diag --list
 *   ula-gpu-diag --card <0..7> [--clocks | --edid | --hangcheck | --framebuffer]
 *
 * Connectors, EDID and most clocks are world-readable in sysfs. Only a few
 * files in debugfs (0700 root) need the capability. They are opened one by one:
 * Landlock has a rule for each of those files and none for their directory,
 * where raw video memory and files that reset the card just by being read lie
 * next to them. The capability is effective for that one open and then gone.
 *
 * Monitor serial numbers, names of programs and kernel addresses stay out. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <linux/capability.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CAP_READ (1ULL << CAP_DAC_READ_SEARCH)
#define MAX_CARD 7

static const char *sys_class = "/sys/class/drm";
static const char *debug_dri = "/sys/kernel/debug/dri";

/* The only files in debugfs this helper knows, each harmless to read. */
static const char *const clock_files[] = {"radeon_pm_info", "pstate", NULL}; /* radeon, nouveau */
static const char *const ring_files[] = {"amdgpu_fence_info", "radeon_fence_info", "virtio-gpu-irq-fence", "i915_hangcheck_info", NULL};
static const char *const state_files[] = {"state", NULL};

static void clean(char *s) {
    for (; *s; s++)
        if (!isprint((unsigned char)*s) || *s == '"' || *s == '\\') *s = '?';
}
/* First size-1 bytes of a file without the last newlines; the length or -1. */
static ssize_t read_file(const char *path, char *buf, size_t size) {
    buf[0] = '\0';
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t n = 0;
    for (ssize_t r; n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) != 0;) {
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) break;
        n += (size_t)r;
    }
    close(fd);
    buf[n] = '\0';
    return (ssize_t)n;
}
__attribute__((format(printf, 3, 4))) static int text(char *buf, size_t size, const char *fmt, ...) {
    char path[PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(path, sizeof(path), fmt, ap);
    va_end(ap);
    buf[0] = '\0';
    if (n < 0 || (size_t)n >= sizeof(path)) return -1;
    ssize_t len = read_file(path, buf, size);
    if (len < 0) return -1;
    while (len > 0 && buf[len - 1] == '\n') buf[--len] = '\0';
    return 0;
}
static char *next_line(char **p) {
    if (!*p || !**p) return NULL;
    return strsep(p, "\n");
}

static int card_exists(int card) {
    char t[64];
    return text(t, sizeof(t), "%s/card%d/dev", sys_class, card) == 0;
}
static void driver_of(int card, char *drv, size_t size) {
    char path[PATH_MAX], link[PATH_MAX];
    snprintf(path, sizeof(path), "%s/card%d/device/driver", sys_class, card);
    ssize_t n = readlink(path, link, sizeof(link) - 1);
    link[n > 0 ? n : 0] = '\0';
    const char *base = strrchr(link, '/');
    snprintf(drv, size, "%.60s", base ? base + 1 : "-");
    clean(drv);
}

static int by_name(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}
/* Names of the connectors of a card ("HDMI-A-1"). */
static int connectors(int card, char *names[], int max) {
    char prefix[16];
    int n = 0;
    size_t len = (size_t)snprintf(prefix, sizeof(prefix), "card%d-", card);
    DIR *dir = opendir(sys_class);
    if (!dir) return 0;
    for (struct dirent *e; n < max && (e = readdir(dir));)
        if (strncmp(e->d_name, prefix, len) == 0 && (names[n] = strdup(e->d_name + len))) n++;
    closedir(dir);
    qsort(names, (size_t)n, sizeof(names[0]), by_name);
    return n;
}

static void report_card(int card, int details) {
    char drv[64], ven[32], dev[32], slot[64] = "-", up[1024], *names[32];
    driver_of(card, drv, sizeof(drv));
    int pci = text(ven, sizeof(ven), "%s/card%d/device/vendor", sys_class, card) == 0 &&
              text(dev, sizeof(dev), "%s/card%d/device/device", sys_class, card) == 0;
    if (text(up, sizeof(up), "%s/card%d/device/uevent", sys_class, card) == 0) {
        char *s = strstr(up, "PCI_SLOT_NAME=");
        if (s) sscanf(s, "PCI_SLOT_NAME=%63s", slot);
    }
    clean(slot);
    printf("GPU card=%d drv=%s pci=%s", card, drv, slot);
    if (pci) printf(" id=%04lx:%04lx", strtoul(ven, NULL, 16) & 0xffff, strtoul(dev, NULL, 16) & 0xffff);
    char power[32];
    if (text(power, sizeof(power), "%s/card%d/device/power_state", sys_class, card) == 0 && power[0]) {
        clean(power);
        printf(" power=%s", power);
    }
    int n = connectors(card, names, 32);
    if (!details) printf(" connectors=[");
    else printf("\n");
    for (int i = 0; i < n; i++) {
        char status[32], enabled[32], dpms[32], modes[4096];
        (void)text(status, sizeof(status), "%s/card%d-%s/status", sys_class, card, names[i]);
        (void)text(enabled, sizeof(enabled), "%s/card%d-%s/enabled", sys_class, card, names[i]);
        (void)text(dpms, sizeof(dpms), "%s/card%d-%s/dpms", sys_class, card, names[i]);
        (void)text(modes, sizeof(modes), "%s/card%d-%s/modes", sys_class, card, names[i]);
        int count = 0;
        for (char *p = modes; *p; p++) count += p == modes || p[-1] == '\n';
        modes[strcspn(modes, "\n")] = '\0';
        clean(names[i]), clean(status), clean(enabled), clean(dpms), clean(modes);
        if (details) {
            printf("CONNECTOR name=%s status=%s enabled=%s dpms=%s modes=%d first=%s\n", names[i], status[0] ? status : "?",
                   enabled[0] ? enabled : "?", dpms[0] ? dpms : "?", count, modes[0] ? modes : "-");
        } else {
            printf("%s%s:%s", i ? "," : "", names[i], status[0] ? status : "?");
            if (modes[0]) printf("(%s)", modes);
        }
        free(names[i]);
    }
    if (!details) printf("]\n");
}

/* ---- EDID ---- */

static void report_edid(const char *name, const unsigned char *e, size_t len) {
    static const unsigned char magic[8] = {0, 255, 255, 255, 255, 255, 255, 0};
    if (len < 128) {
        printf("EDID connector=%s bytes=%zu status=too_short\n", name, len);
        return;
    }
    int header = memcmp(e, magic, 8) == 0, bad = 0;
    for (size_t b = 0; b + 128 <= len; b += 128) {
        unsigned sum = 0;
        for (size_t i = 0; i < 128; i++) sum += e[b + i];
        bad += (sum & 255) != 0;
    }
    size_t want = 128 * ((size_t)e[126] + 1);
    printf("EDID connector=%s bytes=%zu status=%s header=%s bad_checksums=%d extensions=%u%s", name, len,
           header && !bad && want == len ? "ok" : "damaged", header ? "ok" : "bad", bad, e[126], want == len ? "" : " (length does not match)");
    if (!header) {
        printf("\n");
        return;
    }
    unsigned v = (unsigned)e[8] << 8 | e[9];
    char ven[4] = {(char)('@' + (v >> 10 & 31)), (char)('@' + (v >> 5 & 31)), (char)('@' + (v & 31)), '\0'}, model[14] = "";
    clean(ven);
    for (int d = 72; d <= 108; d += 18) {
        if (e[d] || e[d + 1] || e[d + 3] != 0xFC) continue; /* 0xFF would be the serial number */
        memcpy(model, e + d + 5, 13);
        model[13] = '\0';
        model[strcspn(model, "\n")] = '\0';
        clean(model);
    }
    printf(" version=%u.%u vendor=%s product=0x%04x year=%u model=\"%s\" input=%s size_cm=%ux%u", e[18], e[19], ven,
           (unsigned)(e[10] | e[11] << 8), 1990U + e[17], model, e[20] & 0x80 ? "digital" : "analog", e[21], e[22]);
    unsigned clock = (unsigned)(e[54] | e[55] << 8);
    if (clock) {
        unsigned w = e[56] | (e[58] & 0xF0U) << 4, wb = e[57] | (e[58] & 0x0FU) << 8;
        unsigned h = e[59] | (e[61] & 0xF0U) << 4, hb = e[60] | (e[61] & 0x0FU) << 8;
        double total = (double)(w + wb) * (h + hb);
        printf(" preferred=%ux%u", w, h);
        if (total > 0) printf("@%.1fHz", clock * 10000.0 / total);
    }
    printf("\n");
}
static int edid_mode(int card) {
    char *names[32];
    int n = connectors(card, names, 32), seen = 0;
    for (int i = 0; i < n; i++) {
        static unsigned char edid[32769];
        char path[PATH_MAX], status[32];
        (void)text(status, sizeof(status), "%s/card%d-%s/status", sys_class, card, names[i]);
        snprintf(path, sizeof(path), "%s/card%d-%s/edid", sys_class, card, names[i]);
        ssize_t len = read_file(path, (char *)edid, sizeof(edid));
        clean(names[i]);
        if (len > 0) {
            report_edid(names[i], edid, (size_t)len);
            seen++;
        } else if (strcmp(status, "connected") == 0) {
            printf("EDID connector=%s bytes=0 status=missing (connected, but the monitor did not answer: cable, adapter or monitor)\n", names[i]);
            seen++;
        }
        free(names[i]);
    }
    if (!seen) printf("EDID none (no monitor connected)\n");
    return ULA_EXIT_OK;
}

/* ---- clocks ---- */

static long number(const char *fmt_dir, int card, const char *name) {
    char t[64], *end;
    if (text(t, sizeof(t), "%s/card%d/%s/%s", sys_class, card, fmt_dir, name) != 0) return -1;
    long v = strtol(t, &end, 10);
    return end == t ? -1 : v;
}
static int intel_clocks(int card) {
    static const char *const i915[] = {"rps_act_freq_mhz", "rps_cur_freq_mhz", "rps_min_freq_mhz", "rps_max_freq_mhz", "rps_RP0_freq_mhz"};
    static const char *const old[] = {"gt_act_freq_mhz", "gt_cur_freq_mhz", "gt_min_freq_mhz", "gt_max_freq_mhz", "gt_RP0_freq_mhz"};
    static const char *const xe[] = {"act_freq", "cur_freq", "min_freq", "max_freq", "rp0_freq"};
    static const char *const why[] = {"pl1", "pl2", "pl4", "prochot", "ratl", "thermal", "vr_tdc", "vr_thermalert"};
    int found = 0;
    for (int gt = 0; gt < 4; gt++) {
        char dir[64];
        const char *const *f = i915;
        snprintf(dir, sizeof(dir), "gt/gt%d", gt);
        if (number(dir, card, f[1]) < 0) {
            f = xe;
            snprintf(dir, sizeof(dir), "device/tile0/gt%d/freq0", gt);
            if (number(dir, card, f[1]) < 0) {
                if (gt > 0) continue;
                f = old;
                strcpy(dir, ".");
                if (number(dir, card, f[1]) < 0) continue;
            }
        }
        printf("CLOCK name=gt%d now_mhz=%ld requested_mhz=%ld min_mhz=%ld max_mhz=%ld hardware_max_mhz=%ld throttled=", gt, number(dir, card, f[0]),
               number(dir, card, f[1]), number(dir, card, f[2]), number(dir, card, f[3]), number(dir, card, f[4]));
        int known = 0, n = 0;
        for (size_t i = 0; i < sizeof(why) / sizeof(why[0]); i++) {
            char name[64];
            snprintf(name, sizeof(name), f == xe ? "throttle/reason_%s" : "throttle_reason_%s", why[i]);
            long v = number(dir, card, name);
            known |= v >= 0;
            if (v > 0) printf("%s%s", n++ ? "," : "", why[i]);
        }
        printf("%s\n", n ? "" : known ? "no" : "unknown");
        found = 1;
    }
    return found;
}
/* "0: 300Mhz\n1: 1000Mhz *": the levels, the current one with a star. */
static int amd_clock(const char *name, char *levels) {
    long low = -1, high = -1, now = -1;
    for (char *p = levels, *l; (l = next_line(&p));) {
        long v;
        if (sscanf(l, "%*[0-9A-Za-z]: %ld", &v) != 1 || v < 0) continue;
        if (low < 0 || v < low) low = v;
        if (v > high) high = v;
        if (strchr(l, '*')) now = v;
    }
    if (low < 0) return 0;
    printf("CLOCK name=%s now_mhz=", name);
    if (now < 0) printf("unknown");
    else printf("%ld", now);
    printf(" min_mhz=%ld max_mhz=%ld\n", low, high);
    return 1;
}
static int amd_clocks(int card) {
    char t[2048];
    int found = 0;
    if (text(t, sizeof(t), "%s/card%d/device/pp_dpm_sclk", sys_class, card) == 0) found |= amd_clock("core", t);
    if (text(t, sizeof(t), "%s/card%d/device/pp_dpm_mclk", sys_class, card) == 0) found |= amd_clock("memory", t);
    if (!found) return 0;
    long busy = number("device", card, "gpu_busy_percent");
    if (busy >= 0) printf("LOAD gpu_percent=%ld\n", busy);
    if (text(t, sizeof(t), "%s/card%d/device/power_dpm_force_performance_level", sys_class, card) == 0 && t[0]) {
        t[strcspn(t, "\n")] = '\0';
        clean(t);
        printf("LEVEL performance=%.40s\n", t);
    }
    return 1;
}
/* Short tables in the driver's own words. */
static void report_table(const char *name, char *t) {
    printf("TABLE source=%s\n", name);
    int n = 0, more = 0;
    for (char *l; (l = next_line(&t));) {
        char safe[200];
        for (char *c = l; *c; c++)
            if (*c == '\t') *c = ' ';
        clean(l);
        if (!l[strspn(l, " ")]) continue;
        if (n == 24) {
            more++;
            continue;
        }
        ula_scrub_kptr_line(l, safe, sizeof(safe));
        printf("| %s\n", safe);
        n++;
    }
    if (more) printf("TABLE_CUT lines=%d\n", more);
}

/* ---- rings ---- */

struct ring {
    char name[48];
    uint64_t done, sent;
    int have;
};
/* amdgpu and radeon: "--- ring 0 (gfx) ---", "Last signaled fence 0x..",
 * "Last emitted 0x..", then more counters we skip. virtio: "fence <done> <sent>". */
static int parse_rings(char *t, struct ring *r, int max) {
    int n = 0;
    for (char *l; (l = next_line(&t));) {
        unsigned id;
        uint64_t a, b;
        char name[32] = "";
        if (sscanf(l, "--- ring %u (%31[^)])", &id, name) >= 1) {
            if (n == max) break;
            memset(&r[n], 0, sizeof(r[n]));
            clean(name);
            if (name[0]) snprintf(r[n].name, sizeof(r[n].name), "%s", name);
            else snprintf(r[n].name, sizeof(r[n].name), "ring%u", id);
            n++;
        } else if (n && !(r[n - 1].have & 1) && sscanf(l, "Last signaled fence %" SCNx64, &a) == 1) {
            r[n - 1].done = a;
            r[n - 1].have |= 1;
        } else if (n && !(r[n - 1].have & 2) && sscanf(l, "Last emitted %" SCNx64, &a) == 1) {
            r[n - 1].sent = a;
            r[n - 1].have |= 2;
        } else if (n == 0 && max > 0 && sscanf(l, "fence %" SCNu64 " %" SCNu64, &a, &b) == 2) {
            r[0] = (struct ring){.name = "control", .done = a, .sent = b, .have = 3};
            return 1;
        }
    }
    return n;
}
static const char *ring_state(const struct ring *before, const struct ring *after) {
    if (after->have != 3) return "unknown";
    if (after->done == after->sent) return "idle";
    return before->have == 3 && before->done != before->sent && before->done == after->done ? "stuck" : "busy";
}
static void report_rings(const struct ring *before, int nb, const struct ring *after, int na) {
    int stuck = 0;
    for (int i = 0; i < na; i++) {
        static const struct ring none;
        const struct ring *b = i < nb && strcmp(before[i].name, after[i].name) == 0 ? &before[i] : &none;
        const char *s = ring_state(b, &after[i]);
        int is_stuck = strcmp(s, "stuck") == 0;
        stuck += is_stuck;
        if (is_stuck || strcmp(s, "busy") == 0 || na <= 20)
            printf("RING name=%s state=%s done=%" PRIu64 " sent=%" PRIu64 "\n", after[i].name, s, after[i].done, after[i].sent);
    }
    printf("RINGS count=%d stuck=%d\n", na, stuck);
    if (stuck) printf("NOTE stuck: work was waiting and nothing finished within a second. A very long job looks the same: run it again\n");
}

/* ---- display setup ---- */

/* The value of "key=value", or NULL. */
static const char *value(const char *line, const char *key) {
    size_t n = strlen(key);
    line += strspn(line, " \t");
    return strncmp(line, key, n) == 0 && line[n] == '=' ? line + n + 1 : NULL;
}
static void report_state(char *t) {
    enum { NONE, PLANE, CRTC, CONNECTOR } in = NONE;
    char id[64] = "", crtc[64] = "", fb[32] = "", format[16] = "", size[32] = "", pos[48] = "", enable[8] = "", active[8] = "", mode[96] = "";
    int planes = 0, unused = 0;
    for (;;) {
        char *l = next_line(&t);
        if (!l || (*l && !isspace((unsigned char)*l))) {
            if (in == PLANE) {
                planes++;
                if (atoi(fb) == 0) unused++;
                else printf("PLANE name=%s crtc=%s format=%s size=%s crtc_pos=%s\n", id, crtc, format[0] ? format : "?", size[0] ? size : "?", pos);
            } else if (in == CRTC) {
                printf("CRTC name=%s enable=%s active=%s mode=%s\n", id, enable, active, mode[0] ? mode : "-");
            } else if (in == CONNECTOR) {
                printf("CONNECTOR name=%s crtc=%s\n", id, crtc);
            }
            if (!l) break;
            id[0] = crtc[0] = fb[0] = format[0] = size[0] = pos[0] = enable[0] = active[0] = mode[0] = '\0';
            in = sscanf(l, "plane[%*d]: %63[^\n]", id) == 1 ? PLANE : sscanf(l, "crtc[%*d]: %63[^\n]", id) == 1 ? CRTC : sscanf(l, "connector[%*d]: %63[^\n]", id) == 1 ? CONNECTOR : NONE;
            clean(id);
            continue;
        }
        clean(l + strspn(l, "\t"));
        const char *v;
#define KEEP(key, to) \
    if (!to[0] && (v = value(l, key))) snprintf(to, sizeof(to), "%.*s", (int)sizeof(to) - 1, v)
        KEEP("crtc", crtc);
        KEEP("fb", fb);
        KEEP("size", size);
        KEEP("crtc-pos", pos);
        KEEP("enable", enable);
        KEEP("active", active);
        if (!format[0] && (v = value(l, "format"))) snprintf(format, sizeof(format), "%.*s", (int)strcspn(v, " "), v);
        /* mode: "1280x800": 75 107300 1280 ...  (the quotes are ? by now) */
        char *m = strstr(l, "mode: ?");
        int hz;
        char shown[40];
        if (!mode[0] && m && sscanf(m, "mode: ?%39[^?]?: %d", shown, &hz) == 2) snprintf(mode, sizeof(mode), "%s@%dHz", shown, hz);
    }
    printf("PLANES count=%d unused=%d\n", planes, unused);
}

/* ---- the one privileged step ---- */

/* Confine the process and open the first file of the list that exists. The
 * capability is gone when this returns. fd or -1; *err: why, 0 if there is none. */
static int confine(int card, const char *const *files, int *err) {
    struct ula_landlock_rule rules[2 + 4] = {{"/sys/class/drm", ula_ll_ro_mask(), 1}, {"/sys/devices", ula_ll_ro_mask(), 1}};
    static char paths[4][PATH_MAX];
    size_t n = 0;
    for (; files && files[n] && n < 4; n++) {
        snprintf(paths[n], sizeof(paths[n]), "%s/%d/%s", debug_dri, card, files[n]);
        rules[2 + n] = (struct ula_landlock_rule){paths[n], ula_ll_ro_mask(), 1};
    }
    int fd = -1;
    *err = 0;
    if (n) (void)ula_sandbox_set_effective_caps(CAP_READ);
    int sandbox = ula_sandbox_apply_landlock(rules, 2 + n);
    int why = errno;
    if (sandbox == 0 && (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE) != 0 || ula_sandbox_files_read_only() != 0)) {
        sandbox = -1;
        why = errno;
    }
    for (size_t i = 0; sandbox == 0 && i < n && fd < 0; i++) {
        fd = open(paths[i], O_RDONLY | O_CLOEXEC);
        if (fd < 0 && errno != ENOENT) *err = errno;
    }
    if (ula_sandbox_keep_only_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        exit(ULA_EXIT_UNAVAIL);
    }
    if (sandbox != 0) {
        /* Without the capability not even the rules can be made. */
        if (why != EACCES) {
            fprintf(stderr, "GPU_UNAVAIL: cannot confine the process: %s\n", strerror(why));
            exit(ULA_EXIT_UNAVAIL);
        }
        *err = why;
        return -1;
    }
    return fd;
}
static ssize_t from_start(int fd, char *buf, size_t size) {
    size_t n = 0;
    if (lseek(fd, 0, SEEK_SET) != 0) return -1;
    for (ssize_t r; n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) != 0;) {
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) return -1;
        n += (size_t)r;
    }
    buf[n] = '\0';
    return (ssize_t)n;
}
/* Which of the files is it? */
static const char *file_name(int fd) {
    static char link[PATH_MAX];
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(path, link, sizeof(link) - 1);
    link[n > 0 ? n : 0] = '\0';
    const char *base = strrchr(link, '/');
    return base ? base + 1 : "debugfs";
}
static int no_debugfs(int err, const char *what) {
    if (err) fprintf(stderr, "GPU_UNAVAIL: cannot read %s: %s (debugfs is closed by kernel lockdown, or the helper lacks its capability)\n", debug_dri, strerror(err));
    else fprintf(stderr, "GPU_UNAVAIL: this driver or kernel offers no %s (or debugfs is not mounted)\n", what);
    return ULA_EXIT_UNAVAIL;
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-gpu-diag --list\n"
                    "       ula-gpu-diag --card <0..7> [--clocks | --edid | --hangcheck | --framebuffer]\n");
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    const char *mode = argc == 4 ? argv[3] : "";
    int list = argc == 2 && strcmp(argv[1], "--list") == 0;
    int clocks = strcmp(mode, "--clocks") == 0, edid = strcmp(mode, "--edid") == 0, hang = strcmp(mode, "--hangcheck") == 0, state = strcmp(mode, "--framebuffer") == 0;
    int ok = list || ((argc == 3 || clocks || edid || hang || state) && argc >= 3 && argc <= 4 && strcmp(argv[1], "--card") == 0 &&
                      strlen(argv[2]) == 1 && argv[2][0] >= '0' && argv[2][0] <= '0' + MAX_CARD);
    const char *const *files = !ok ? NULL : clocks ? clock_files : hang ? ring_files : state ? state_files : NULL;
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(files ? CAP_READ : 0) != 0 || ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (!ok) return usage();
    int card = list ? 0 : argv[2][0] - '0', err = 0;
    int fd = confine(card, files, &err);

    if (list) {
        int n = 0;
        for (int c = 0; c <= MAX_CARD; c++) {
            if (!card_exists(c)) continue;
            report_card(c, 0);
            n++;
        }
        printf("GPUS count=%d\n", n);
        return fflush(stdout) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    if (!card_exists(card)) {
        fprintf(stderr, "GPU_ERR: there is no card %d; see --list\n", card);
        return ULA_EXIT_ERR;
    }
    static char buf[262144];
    int rc = ULA_EXIT_OK;
    report_card(card, argc == 3);
    if (edid) {
        rc = edid_mode(card);
    } else if (clocks) {
        if (!intel_clocks(card) && !amd_clocks(card)) {
            if (fd >= 0 && from_start(fd, buf, sizeof(buf)) >= 0) report_table(file_name(fd), buf);
            else rc = no_debugfs(err, "clock information");
        }
    } else if (hang) {
        static struct ring before[128], after[128];
        char drv[64];
        driver_of(card, drv, sizeof(drv));
        if (fd >= 0 && strcmp(file_name(fd), "i915_hangcheck_info") == 0 && from_start(fd, buf, sizeof(buf)) >= 0) {
            report_table("i915_hangcheck_info", buf);
        } else if (fd >= 0) {
            int nb = from_start(fd, buf, sizeof(buf)) >= 0 ? parse_rings(buf, before, 128) : 0;
            (void)nanosleep(&(struct timespec){.tv_sec = 1}, NULL);
            int na = from_start(fd, buf, sizeof(buf)) >= 0 ? parse_rings(buf, after, 128) : 0;
            report_rings(before, nb, after, na);
        } else if (err) {
            rc = no_debugfs(err, "ring information");
        } else {
            printf("RINGS unknown (%s does not report them)\n", drv);
        }
        printf("NEXT hangs and resets are in the kernel log: ula-dmesg, look for \"GPU HANG\", \"ring ... timeout\" or \"GPU reset\"\n");
    } else if (state) {
        if (fd >= 0 && from_start(fd, buf, sizeof(buf)) >= 0) report_state(buf);
        else rc = no_debugfs(err, "display state");
    }
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
