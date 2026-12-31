/* ula-stress: short checks for hardware that stores or computes wrong results.
 *
 * memory: memtester on a small, locked part of the memory.
 * cpu:    stress-ng --verify on one core after the other.
 *
 * Both run as the AI's own user inside the limits of ula-worker.slice. This is
 * not a load test, and memory in use cannot be tested: every result says how
 * much was covered. */
#define _GNU_SOURCE
#include "ula_tool.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#define BUDGET_S 270 /* ulad waits 300 s */
#define MIB (1024ULL * 1024ULL)
#define HEADROOM_MIB 64 /* for the other programs of the slice */
#define MAX_CORES 32
#define MAX_CPU 1024
#define CGROUP_FS "/sys/fs/cgroup"

static int usage(void) {
    fprintf(stderr, "Usage: ula-stress memory [--mib <16..192>]\n"
                    "       ula-stress cpu [--seconds <2..10>] [--first <0..1023>]\n");
    return ULA_EXIT_USAGE;
}

static int number(const char *s, int lo, int hi, int *out) {
    char *end;
    if (!s || !*s || strlen(s) > 4 || strspn(s, "0123456789") != strlen(s)) return -1;
    long v = strtol(s, &end, 10);
    if (*end || v < lo || v > hi) return -1;
    *out = (int)v;
    return 0;
}

static int read_text(const char *path, char *buf, size_t sz) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, buf, sz - 1) : -1;
    if (fd >= 0) close(fd);
    buf[n > 0 ? n : 0] = '\0';
    return n > 0 ? 0 : -1;
}

/* The number after key at the start of a line; 0 if there is none. */
static unsigned long long field(const char *text, const char *key) {
    size_t n = strlen(key);
    for (const char *p = text; p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        if (strncmp(p, key, n) == 0) return strtoull(p + n, NULL, 10);
    }
    return 0;
}

/* Memory that this process can still take before the kernel slows down the
 * slice (memory.high) or ends programs (memory.max), in bytes. Looks at every
 * cgroup from group up to the root. File cache that is not in use counts as
 * free. ~0 without a limit. */
static unsigned long long cgroup_room(const char *fs, const char *group) {
    unsigned long long room = ~0ULL;
    char at[512], path[600], buf[8192];
    if (snprintf(at, sizeof(at), "%s", group) >= (int)sizeof(at)) return room;
    for (;;) {
        static const char *const limits[] = { "memory.high", "memory.max" };
        unsigned long long used = 0, cache = 0;
        snprintf(path, sizeof(path), "%s%s/memory.current", fs, at);
        if (read_text(path, buf, sizeof(buf)) == 0) used = strtoull(buf, NULL, 10);
        snprintf(path, sizeof(path), "%s%s/memory.stat", fs, at);
        if (read_text(path, buf, sizeof(buf)) == 0) cache = field(buf, "inactive_file ");
        used -= cache < used ? cache : used;
        for (int i = 0; i < 2; i++) {
            snprintf(path, sizeof(path), "%s%s/%s", fs, at, limits[i]);
            if (read_text(path, buf, sizeof(buf)) != 0 || buf[0] < '0' || buf[0] > '9') continue; /* "max" */
            unsigned long long limit = strtoull(buf, NULL, 10), left = limit > used ? limit - used : 0;
            if (left < room) room = left;
        }
        char *slash = strrchr(at, '/');
        if (!slash || at[0] == '\0') return room;
        *slash = '\0';
    }
}

static unsigned long long my_cgroup_room(void) {
    char text[1024];
    if (read_text("/proc/self/cgroup", text, sizeof(text)) != 0) return ~0ULL;
    char *p = strstr(text, "0::/");
    if (!p) return ~0ULL;
    p += 3;
    p[strcspn(p, "\n")] = '\0';
    return cgroup_room(CGROUP_FS, p);
}

static int tool_missing(const char *name) {
    printf("TOOL_MISSING tool=%s package=%s\n"
           "NOTE run: ula-pkg-install check -- %s. If it is available, request the install; otherwise make another plan\n",
           name, name, name);
    return ULA_EXIT_UNAVAIL;
}

/* One check at a time. The lock is on this program's own file, so nobody has
 * to be trusted with a lock file. */
static int only_one(void) {
    int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0) return 0; /* held until this process ends */
    printf("STRESS_BUSY another check is running; wait for it\n");
    return -1;
}

/* ---- memory --------------------------------------------------------------- */

enum mem_result { MEM_OK, MEM_ERRORS, MEM_FAILED, MEM_NOT_LOCKED, MEM_TIMEOUT };

/* memtester ends with 0 even if it made the test smaller or could not lock the
 * memory. Only its output says so. */
static enum mem_result mem_result(const struct ula_tool_result *r) {
    if (r->running) return MEM_TIMEOUT;
    if (r->status > 0 && r->status < 8 && (r->status & 6)) return MEM_ERRORS;
    if (strstr(r->head, "reducing") || strstr(r->head, "unlocked")) return MEM_NOT_LOCKED;
    if (r->status != 0 || !strstr(r->head, "locked.") || !strstr(r->tail[0] ? r->tail : r->head, "Done.")) return MEM_FAILED;
    return MEM_OK;
}

static int mem_report(const struct ula_tool_result *r, int mib, unsigned long long total_mib) {
    static const char *const text[] = { "ok", "ERRORS", "not_tested", "not_tested", "not_tested" };
    enum mem_result m = mem_result(r);
    int tested = m == MEM_OK || m == MEM_ERRORS;
    double part = total_mib ? 100.0 * mib / (double)total_mib : 0;
    printf("MEM_CHECK tested_mib=%d total_mib=%llu coverage=%.1f%% result=%s\n", tested ? mib : 0, total_mib, tested ? part : 0.0, text[m]);
    if (m == MEM_OK) {
        printf("NOTE this says nothing about the rest of the memory. Only a test at boot covers all of it (package memtest86+)\n");
        return ULA_EXIT_OK;
    }
    if (m == MEM_ERRORS) {
        printf("%sNOTE the memory, its settings (XMP/EXPO, voltage) or the CPU is faulty: data can be damaged at any time. "
               "Tell the operator to back up, and to confirm it with memtest86+ at boot\n",
               r->status & 2 ? "STUCK_ADDRESS an address line failed\n" : "");
        return ULA_EXIT_ERR;
    }
    if (m == MEM_NOT_LOCKED) {
        printf("UNAVAILABLE: the memory could not be locked\n");
        return ULA_EXIT_UNAVAIL;
    }
    printf("%s\n", m == MEM_TIMEOUT ? "NOTE stopped after the time limit; try a smaller --mib" : "NOTE memtester did not finish");
    if (m == MEM_FAILED) ula_tool_print(r, "TOOL", 4);
    return ULA_EXIT_ERR;
}

static int memory(int mib) {
    static char bin[256];
    static struct ula_tool_result r;
    char info[4096], arg[16];
    if (ula_tool_find("memtester", bin, sizeof(bin)) != 0) return tool_missing("memtester");

    struct rlimit lim;
    unsigned long long need = ((unsigned long long)mib + 1) * MIB;
    if (getrlimit(RLIMIT_MEMLOCK, &lim) != 0) return ULA_EXIT_ERR;
    if (lim.rlim_cur != RLIM_INFINITY && lim.rlim_cur < need) {
        if (lim.rlim_max != RLIM_INFINITY && lim.rlim_max < need) {
            printf("UNAVAILABLE: only %llu MiB may be locked (LimitMEMLOCK of ula-worker.service)\n", (unsigned long long)lim.rlim_max / MIB);
            return ULA_EXIT_UNAVAIL;
        }
        lim.rlim_cur = need;
        if (setrlimit(RLIMIT_MEMLOCK, &lim) != 0) return ULA_EXIT_ERR;
    }

    if (read_text("/proc/meminfo", info, sizeof(info)) != 0) return ULA_EXIT_ERR;
    unsigned long long total = field(info, "MemTotal:") / 1024, room = field(info, "MemAvailable:") / 1024;
    unsigned long long in_group = my_cgroup_room() / MIB;
    if (in_group < room) room = in_group;
    if (room < (unsigned long long)mib + HEADROOM_MIB) {
        printf("MEM_CHECK tested_mib=0 total_mib=%llu coverage=0.0%% result=not_tested\n"
               "NOTE not enough free memory within ULA's limit: %llu MiB, and %d MiB must stay free\n", total, room, HEADROOM_MIB);
        return ULA_EXIT_ERR;
    }

    snprintf(arg, sizeof(arg), "%dM", mib);
    char *args[] = { "memtester", arg, "1", NULL };
    struct ula_tool tool = { .bin = bin, .argv = args, .hold_fd = -1, .timeout_s = BUDGET_S };
    if (ula_tool_run(&tool, &r) != 0) return ULA_EXIT_ERR;
    return mem_report(&r, mib, total);
}

/* ---- cpu ------------------------------------------------------------------ */

/* stress-ng(1), EXIT STATUS: 2 = a stressor failed (a wrong result, but also a
 * crash), 5 = ended by a signal, 6 = ended unexpectedly. The rest says nothing
 * about the core. */
static const char *cpu_result(const struct ula_tool_result *r) {
    if (r->running) return "not_tested";
    switch (r->status) {
    case 0: return strstr(r->tail[0] ? r->tail : r->head, "passed: 1") ? "ok" : "not_tested";
    case 2:
    case 5:
    case 6: return "FAILED";
    }
    return "not_tested";
}

static int remove_entry(const char *path, const struct stat *st, int type, struct FTW *ftw) {
    (void)st, (void)type, (void)ftw;
    return remove(path);
}

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int cpu(int seconds, int first) {
    static char bin[256];
    static struct ula_tool_result r;
    static cpu_set_t set;
    if (ula_tool_find("stress-ng", bin, sizeof(bin)) != 0) return tool_missing("stress-ng");
    if (sched_getaffinity(0, sizeof(set), &set) != 0) {
        printf("UNAVAILABLE: cannot read the list of CPUs\n");
        return ULA_EXIT_UNAVAIL;
    }
    char dir[] = "/tmp/ula-stress.XXXXXX", core[16], time_arg[16];
    if (!mkdtemp(dir)) {
        printf("UNAVAILABLE: cannot create a directory in /tmp\n");
        return ULA_EXIT_UNAVAIL;
    }
    snprintf(time_arg, sizeof(time_arg), "%ds", seconds);
    char *args[] = { "stress-ng", "--cpu", "1", "--taskset", core, "--cpu-method", "all", "--verify",
                     "-t", time_arg, "--temp-path", dir, NULL };
    struct ula_landlock_rule rules[] = { { dir, ula_ll_rw_mask(), 0 }, { "/sys/devices/system/cpu", ula_ll_ro_mask(), 1 } };
    struct ula_tool tool = { .bin = bin, .argv = args, .rules = rules, .n_rules = 2, .hold_fd = -1, .timeout_s = seconds + 15 };

    int tested = 0, bad = 0, unknown = 0, left = 0, next = -1;
    double end = now() + BUDGET_S;
    for (int c = first; c < MAX_CPU; c++) {
        if (!CPU_ISSET(c, &set)) continue;
        if (tested + unknown == MAX_CORES || now() + tool.timeout_s > end) {
            if (left++ == 0) next = c;
            continue;
        }
        snprintf(core, sizeof(core), "%d", c);
        int rc = ula_tool_run(&tool, &r);
        const char *what = rc == 0 ? cpu_result(&r) : "not_tested";
        if (strcmp(what, "not_tested") == 0) {
            if (unknown++ == 0) ula_tool_print(&r, "TOOL", 3);
        } else {
            tested++;
            if (strcmp(what, "ok") != 0 && bad++ < 4) ula_tool_print(&r, "TOOL", 4); /* wrong result or crash */
        }
        printf("CPU_CHECK cpu=%d seconds=%d result=%s\n", c, seconds, what);
        fflush(stdout);
    }
    (void)nftw(dir, remove_entry, 8, FTW_DEPTH | FTW_PHYS);
    if (tested + unknown == 0) {
        printf("CPU_SUMMARY tested=0: no usable CPU from number %d on\n", first);
        return ULA_EXIT_ERR;
    }
    printf("CPU_SUMMARY tested=%d failed=%d not_tested=%d left_out=%d\n", tested, bad, unknown, left);
    if (left) printf("NEXT ula-stress cpu --seconds %d --first %d\n", seconds, next);
    if (bad) {
        printf("NOTE check the failed cores again. If it happens again, the core computes wrong results or crashes and can damage data. Tell the operator: undo overclocking and undervolting, "
               "update BIOS and microcode\n");
    }
    printf("NOTE short and at low load: heat and power problems do not show here\n");
    return bad || unknown ? ULA_EXIT_ERR : ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    int mem = argc > 1 && strcmp(argv[1], "memory") == 0;
    if (!mem && (argc < 2 || strcmp(argv[1], "cpu") != 0)) return usage();
    int mib = 128, seconds = 5, first = 0;
    for (int i = 2; i < argc; i += 2) {
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (mem && strcmp(argv[i], "--mib") == 0 && number(v, 16, 192, &mib) == 0) continue;
        if (!mem && strcmp(argv[i], "--seconds") == 0 && number(v, 2, 10, &seconds) == 0) continue;
        if (!mem && strcmp(argv[i], "--first") == 0 && number(v, 0, MAX_CPU - 1, &first) == 0) continue;
        return usage();
    }
    if (only_one() != 0) return ULA_EXIT_ERR;
    return mem ? memory(mib) : cpu(seconds, first);
}
