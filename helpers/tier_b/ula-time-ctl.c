/* ula-time-ctl: the hardware and system clocks, and a way out of a clock that
 * is years behind (empty mainboard battery), where every certificate and every
 * package signature looks invalid.
 *
 * Tier B, cap_sys_time=p.
 *
 *   ula-time-ctl --rtc-status
 *   ula-time-ctl --step-forward <unix-epoch-or-rfc3339>
 *   ula-time-ctl --step-to-floor
 *
 * The clock only ever moves forward, and only to one of two times that ula
 * cannot influence: what ulad learned from a certificate-verified HTTPS
 * response in this boot, or the "floor", a moment that is certainly over. The
 * argument of --step-forward has to agree with the first; it is not used as the
 * new time. The kernel cannot check a time (it is behind a pointer), so this
 * file has to be right: see decide().
 *
 * The hardware clock is read from sysfs, which is world-readable; /dev/rtc0
 * would need another privilege. Network time is the job of systemd-timesyncd:
 * ula-svc restart systemd-timesyncd.service. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/timex.h>
#include <time.h>
#include <unistd.h>

#define CAP_TIME (1ULL << CAP_SYS_TIME)
#define TOLERANCE_MS 300000LL /* between the argument and the trusted time */
#define WORTH_IT_MS 2000LL    /* the trusted time is only good to a second */
#define LATEST 8589934592LL   /* year 2242; anything later is a mistake */

static const char *rtc_dir = "/sys/class/rtc", *hint_path = "/run/ula/time-hint", *boot_id_path = "/proc/sys/kernel/random/boot_id",
                  *clock_path = "/var/lib/systemd/timesync/clock", *adjtime_path = "/etc/adjtime";
static uid_t caller; /* files of this user prove nothing */

/* ---- what is known ---- */

/* The day before this file was compiled, whatever the time zone. */
static int64_t build_time(void) {
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *d = __DATE__; /* "Dec 30 2026" */
    char mon[4] = {d[0], d[1], d[2], '\0'};
    const char *m = strstr(months, mon);
    struct tm t = {.tm_mday = atoi(d + 4), .tm_mon = m ? (int)(m - months) / 3 : 0, .tm_year = atoi(d + 7) - 1900};
    return (int64_t)timegm(&t) - 86400;
}
static int read_small(int fd, char *buf, size_t size) {
    size_t n = 0;
    for (ssize_t r; n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) != 0;) {
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) return -1;
        n += (size_t)r;
    }
    buf[n] = '\0';
    return (int)n;
}
static int read_path(const char *path, char *buf, size_t size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    int n = fd < 0 ? -1 : read_small(fd, buf, size);
    if (fd >= 0) close(fd);
    if (n < 0) buf[0] = '\0';
    return n;
}
/* A regular file in a directory of the same owner (or root), neither of them
 * the caller's nor writable for others. fd or -1. */
static int open_trusted(const char *path, struct stat *st) {
    char dir[PATH_MAX];
    struct stat ds;
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir) return -1;
    *slash = '\0';
    if (lstat(dir, &ds) != 0 || !S_ISDIR(ds.st_mode) || ds.st_uid == caller || (ds.st_mode & 022)) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    if (fstat(fd, st) != 0 || !S_ISREG(st->st_mode) || (st->st_uid != ds.st_uid && st->st_uid != 0) || st->st_uid == caller || (st->st_mode & 022)) {
        close(fd);
        return -1;
    }
    return fd;
}
/* The later of the build and the last time systemd-timesyncd was synchronised. */
static int64_t find_floor(void) {
    int64_t floor = build_time();
    struct stat st;
    int fd = open_trusted(clock_path, &st);
    if (fd >= 0) {
        if (st.st_mtim.tv_sec > floor && st.st_mtim.tv_sec < LATEST) floor = st.st_mtim.tv_sec;
        close(fd);
    }
    return floor;
}
/* Digits only, at most 12 of them. */
static int digits(const char *s, size_t n, int64_t *out) {
    if (n == 0 || n > 12) return 0;
    int64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}
/* The value of a key that occurs exactly once; its length, or 0. */
static size_t field(const char *text, const char *key, const char **value) {
    size_t len = 0, k = strlen(key);
    int seen = 0;
    for (const char *p = text; p && *p;) {
        const char *end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n > k && strncmp(p, key, k) == 0 && p[k] == '=') *value = p + k + 1, len = n - k - 1, seen++;
        p = end ? end + 1 : NULL;
    }
    return seen == 1 ? len : 0;
}
/* What the time is according to the hint, in ms, or -1 if it proves nothing:
 * wrong format, another boot, or clearly before the floor (which can be a
 * second old and from another clock). */
static int64_t hinted_time(const char *text, const char *boot_id, int64_t boot_now_ms, int64_t floor) {
    const char *e, *b, *id;
    size_t ne = field(text, "epoch", &e), nb = field(text, "boottime", &b), ni = field(text, "boot_id", &id);
    size_t want = strcspn(boot_id, "\n");
    int64_t epoch, sec, ms;
    if (want != 36 || ni != want || memcmp(id, boot_id, want) != 0) return -1;
    if (!digits(e, ne, &epoch) || nb < 5 || b[nb - 4] != '.' || !digits(b, nb - 4, &sec) || !digits(b + nb - 3, 3, &ms)) return -1;
    int64_t then = sec * 1000 + ms;
    if (then > boot_now_ms || epoch < floor - TOLERANCE_MS / 1000 || epoch >= LATEST) return -1;
    return epoch * 1000 + (boot_now_ms - then);
}
static int64_t read_clock(clockid_t id) {
    struct timespec t;
    clock_gettime(id, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}
static int64_t find_hint(int64_t floor) {
    char text[1024], id[64];
    struct stat st;
    int fd = open_trusted(hint_path, &st);
    if (fd < 0) return -1;
    int n = read_small(fd, text, sizeof(text));
    close(fd);
    if (n <= 0 || (size_t)n != strlen(text) || read_path(boot_id_path, id, sizeof(id)) <= 0) return -1;
    return hinted_time(text, id, read_clock(CLOCK_BOOTTIME), floor);
}

/* ---- times as text ---- */

/* 1798590893, 2026-12-30T00:34:53Z or 2026-12-30T01:34:53+01:00 */
static int parse_time(const char *s, int64_t *out) {
    static const char form[] = "dddd-dd-ddTdd:dd:dd";
    size_t n = strlen(s), f = sizeof(form) - 1;
    if (digits(s, n, out)) return *out < LATEST;
    if (n != f + 1 && n != f + 6) return 0;
    for (size_t i = 0; i < f; i++)
        if (form[i] == 'd' ? s[i] < '0' || s[i] > '9' : s[i] != form[i]) return 0;
    struct tm t = {.tm_year = atoi(s) - 1900, .tm_mon = atoi(s + 5) - 1, .tm_mday = atoi(s + 8), .tm_hour = atoi(s + 11), .tm_min = atoi(s + 14), .tm_sec = atoi(s + 17)}, u = t;
    int64_t v = timegm(&u);
    /* timegm() turns February 30 into March 2 */
    if (v < 0 || v >= LATEST || u.tm_mon != t.tm_mon || u.tm_mday != t.tm_mday || u.tm_hour != t.tm_hour || u.tm_min != t.tm_min || u.tm_sec != t.tm_sec) return 0;
    const char *z = s + f;
    if (n == f + 1) {
        if (*z != 'Z') return 0;
    } else {
        int64_t h, m;
        if ((*z != '+' && *z != '-') || z[3] != ':' || !digits(z + 1, 2, &h) || !digits(z + 4, 2, &m) || h > 14 || m > 59) return 0;
        v -= (*z == '+' ? 1 : -1) * (h * 3600 + m * 60);
    }
    *out = v;
    return v >= 0;
}
static const char *show(int64_t sec, char out[32]) {
    struct tm t;
    time_t v = (time_t)sec;
    if (!gmtime_r(&v, &t) || strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", &t) == 0) snprintf(out, 32, "unknown");
    return out;
}

/* ---- the decision ---- */

enum verdict { SET, NOTHING, BACKWARD, NO_REFERENCE, TOO_FAR, SYNCED };

/* The only place that chooses a new time. All in ms; hint is -1 if there is
 * none, target is -1 for --step-to-floor. *to is the hint or the floor, never
 * the target, and with SET always later than now. */
static enum verdict decide(int64_t now, int64_t floor, int64_t hint, int64_t target, int synced, int64_t *to) {
    if (target < 0) {
        *to = floor;
        return now < floor ? SET : NOTHING;
    }
    *to = hint;
    if (target <= now) return BACKWARD;
    if (hint < 0) return NO_REFERENCE;
    if (target < hint - TOLERANCE_MS || target > hint + TOLERANCE_MS) return TOO_FAR;
    if (synced) return SYNCED;
    return hint >= now + WORTH_IT_MS ? SET : NOTHING;
}

/* From here on: this one clock, reading clocks, writing the answer. */
static int one_clock_filter(void) {
#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define ALLOW_NR(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), ALLOW
    const struct sock_filter prog[] = {
        ALLOW_NR(__NR_clock_gettime),
        ALLOW_NR(__NR_write),
        ALLOW_NR(__NR_exit_group),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clock_settime, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        ALLOW_NR(CLOCK_REALTIME),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    };
    return ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0]));
}

static int deny(const char *what) {
    fprintf(stderr, "SANDBOX_DENY: %s\n", what);
    return ULA_EXIT_UNAVAIL;
}
static int step(int64_t target) {
    struct timex tx = {.modes = 0};
    const int state = adjtimex(&tx), synced = state >= 0 && state != TIME_ERROR && !(tx.status & STA_UNSYNC);
    const int64_t floor = find_floor();
    const int64_t hint = target < 0 ? -1 : find_hint(floor), boot = read_clock(CLOCK_BOOTTIME);
    char a[32], b[32];
    if (ula_sandbox_set_effective_caps(CAP_TIME) != 0 || one_clock_filter() != 0) return deny("cannot confine the helper");

    int64_t to, now = read_clock(CLOCK_REALTIME);
    enum verdict v = decide(now, floor * 1000, hint < 0 ? -1 : hint + (read_clock(CLOCK_BOOTTIME) - boot), target < 0 ? -1 : target * 1000, synced, &to);
    if (v == SET) {
        const struct timespec ts = {.tv_sec = to / 1000, .tv_nsec = to % 1000 * 1000000};
        if (clock_settime(CLOCK_REALTIME, &ts) != 0) {
            fprintf(stderr, "TIME_UNAVAIL: cannot set the clock: %s (the helper needs cap_sys_time; containers do not have it)\n", strerror(errno));
            return ULA_EXIT_UNAVAIL;
        }
        printf("TIME_OK changed=yes source=%s sys_before=\"%s\" sys_after=\"%s\"\n", target < 0 ? "floor" : "hint", show(now / 1000, a), show(read_clock(CLOCK_REALTIME) / 1000, b));
        printf("NEXT %sula-svc restart systemd-timesyncd.service (network time also corrects the hardware clock), then --rtc-status\n",
               target < 0 ? "the clock is still behind, but certificates may be accepted again: " : "");
        return ULA_EXIT_OK;
    }
    if (v == NOTHING) {
        printf("TIME_OK changed=no sys=\"%s\" (%s)\n", show(now / 1000, a), target < 0 ? "not before the floor" : "within 2 s of the trusted time");
        return ULA_EXIT_OK;
    }
    if (v == BACKWARD) fprintf(stderr, "SECURITY_DENY: it is \"%s\"; the clock is never set back\n", show(now / 1000, a));
    else if (v == NO_REFERENCE) fprintf(stderr, "SECURITY_DENY: no trusted time in this boot to compare with; use --step-to-floor or network time (ula-svc restart systemd-timesyncd.service)\n");
    else if (v == TOO_FAR) fprintf(stderr, "SECURITY_DENY: more than 300 s from the trusted time \"%s\"\n", show(to / 1000, a));
    else fprintf(stderr, "SECURITY_DENY: network time keeps this clock already\n");
    return ULA_EXIT_POLICY;
}

/* ---- --rtc-status ---- */

/* The clock the kernel starts from, else the first one. -1: none */
static int find_rtc(void) {
    char path[PATH_MAX], buf[32];
    int first = -1;
    for (int i = 0; i < 8; i++) {
        snprintf(path, sizeof(path), "%s/rtc%d/hctosys", rtc_dir, i);
        if (read_path(path, buf, sizeof(buf)) < 0) continue;
        if (buf[0] == '1') return i;
        if (first < 0) first = i;
    }
    return first;
}
static int status(int synced) {
    const int64_t floor = find_floor(), hint = find_hint(floor), now = read_clock(CLOCK_REALTIME) / 1000;
    char path[PATH_MAX], buf[256], name[64] = "-", a[32], b[32];
    int64_t rtc = -1;
    int n = find_rtc(), local = 0;
    if (n >= 0) {
        snprintf(path, sizeof(path), "%s/rtc%d/since_epoch", rtc_dir, n);
        if (read_path(path, buf, sizeof(buf)) > 0 && !digits(buf, strcspn(buf, "\n"), &rtc)) rtc = -1;
        snprintf(path, sizeof(path), "%s/rtc%d/name", rtc_dir, n);
        (void)read_path(path, name, sizeof(name));
        name[strcspn(name, " \n")] = '\0';
        for (char *p = name; *p; p++)
            if (*p <= ' ' || *p > '~' || *p == '"') *p = '?';
    }
    local = read_path(adjtime_path, buf, sizeof(buf)) > 0 && strstr(buf, "\nLOCAL");
    printf("TIME sys=\"%s\" network_time=%s floor=\"%s\" trusted=\"%s\"\n", show(now, a), synced ? "synchronized" : "no", show(floor, b), hint < 0 ? "none" : show(hint / 1000, path));
    if (n < 0) printf("RTC none\n");
    else if (rtc < 0) printf("RTC device=rtc%d name=%s time=unreadable\n", n, name);
    else if (local) printf("RTC device=rtc%d name=%s time=\"%.19s\" zone=local\n", n, name, show(rtc, a));
    else printf("RTC device=rtc%d name=%s time=\"%s\" zone=utc ahead_s=%lld\n", n, name, show(rtc, a), (long long)(rtc - now));
    if (n >= 0 && rtc >= 0 && rtc < floor - 86400) printf("NOTE the hardware clock is behind the floor: its battery is probably empty\n");
    if (!synced && hint >= 0 && hint / 1000 >= now + WORTH_IT_MS / 1000) printf("NEXT ula-time-ctl --step-forward %s\n", show(hint / 1000, a));
    else if (now < floor) printf("NEXT ula-time-ctl --step-to-floor\n");
    else if (hint >= 0 && now > hint / 1000 + 60) printf("NOTE the system clock is %lld s ahead of the trusted time; only network time or the operator can set it back\n", (long long)(now - hint / 1000));
    if (!synced) printf("NEXT ula-svc restart systemd-timesyncd.service (or chronyd.service), to get network time\n");
    return ULA_EXIT_OK;
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-time-ctl --rtc-status\n"
                    "       ula-time-ctl --step-forward <unix-epoch-or-rfc3339>\n"
                    "       ula-time-ctl --step-to-floor\n");
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    static char out[4096];
    setvbuf(stdout, out, _IOFBF, sizeof(out));
    const int show_only = argc == 2 && strcmp(argv[1], "--rtc-status") == 0, to_floor = argc == 2 && strcmp(argv[1], "--step-to-floor") == 0;
    int64_t target = -1;
    const int forward = argc == 3 && strcmp(argv[1], "--step-forward") == 0 && parse_time(argv[2], &target);
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(to_floor || forward ? CAP_TIME : 0) != 0 || ula_sandbox_set_effective_caps(0) != 0)
        return deny("failed to drop capabilities");
    if (!show_only && !to_floor && !forward) return usage();
    caller = getuid();
    const struct ula_landlock_rule rules[] = {
        {"/sys/class/rtc", ula_ll_ro_mask(), 1}, {"/sys/devices", ula_ll_ro_mask(), 1}, {hint_path, ula_ll_ro_mask(), 1},
        {boot_id_path, ula_ll_ro_mask(), 1},     {clock_path, ula_ll_ro_mask(), 1},     {adjtime_path, ula_ll_ro_mask(), 1},
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE) != 0 || ula_sandbox_files_read_only() != 0)
        return deny("cannot confine the helper");
    int rc;
    if (show_only) {
        struct timex tx = {.modes = 0};
        const int state = adjtimex(&tx);
        rc = status(state >= 0 && state != TIME_ERROR && !(tx.status & STA_UNSYNC));
    } else {
        rc = step(forward ? target : -1);
    }
    if (fflush(stdout) != 0 && rc == ULA_EXIT_OK) rc = ULA_EXIT_ERR;
    _exit(rc);
}
