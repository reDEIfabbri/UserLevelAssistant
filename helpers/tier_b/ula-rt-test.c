/* ula-rt-test: how late a real-time thread wakes up on each CPU (the usual
 * cause of audio dropouts), and nice/ioprio of the assistant's own processes.
 *
 * Tier B, cap_sys_nice=p.
 *
 *   ula-rt-test latency-probe [--duration <1..10>] [--prio <1..80>] [--interval-us <200..2000>]
 *   ula-rt-test renice <pid> <-10..19>
 *   ula-rt-test ioprio <pid> <be:0..7|idle>
 *
 * A real-time thread that does not sleep can freeze a computer, and neither the
 * CPU quota of ula-worker.slice nor (where the administrator switched it off)
 * the kernel's real-time throttling stops it. So each measuring process gets a
 * hard RLIMIT_RTTIME first, gives up the capability once its priority is set,
 * and has no system calls left but sleeping, reading the clock and exiting. It
 * dies with its parent.
 *
 * The capability would also let setpriority() act on any process. It is used
 * only to lower a nice value, behind a filter that allows that one call with
 * that one PID and value. For everything else it is dropped first, and the
 * kernel itself refuses processes of other users. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SCHED_RESET_ON_FORK
#define SCHED_RESET_ON_FORK 0x40000000
#endif
#define CAP_NICE (1ULL << CAP_SYS_NICE)
#define MAX_PRIO 80
#define MAX_CPUS 128       /* one process each; ula-worker.slice allows 256 tasks */
#define RT_LIMIT_US 200000 /* CPU time without sleeping before the kernel kills it */
#define BUCKETS 10000      /* 1 us each, the last one holds everything above */
#define SHOWN_CPUS 8
#define IOPRIO_WHO_PROCESS 1
#define IOPRIO_BE 2
#define IOPRIO_IDLE 3

#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define KILL BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS)
#define ALLOW_NR(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), ALLOW
/* The low half is what the kernel uses of an int. */
#define ARG_IS(n, value) \
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[n])), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(value), 1, 0), KILL
#define INSTALL(prog) ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0]))

struct result {
    int cpu, error, done;
    uint32_t samples, missed, late; /* late: over 500 us */
    uint64_t sum_ns, min_ns, max_ns;
    uint32_t hist[BUCKETS];
};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}
static struct timespec to_ts(int64_t ns) {
    return (struct timespec){.tv_sec = ns / 1000000000LL, .tv_nsec = ns % 1000000000LL};
}
static int deny(const char *what) {
    fprintf(stderr, "SANDBOX_DENY: %s\n", what);
    return ULA_EXIT_UNAVAIL;
}
/* A whole number in a range, nothing around it. */
static int number(const char *s, long lo, long hi, long *out) {
    char *end;
    const char *d = s && *s == '-' ? s + 1 : s;
    if (!d || *d < '0' || *d > '9') return 0;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || *end || v < lo || v > hi) return 0;
    *out = v;
    return 1;
}

/* ---- latency-probe ---- */

static int sleep_only_filter(void) {
    const struct sock_filter prog[] = {
        ALLOW_NR(__NR_clock_nanosleep),
        ALLOW_NR(__NR_clock_gettime),
        ALLOW_NR(__NR_restart_syscall),
        ALLOW_NR(__NR_exit_group),
        KILL,
    };
    return INSTALL(prog);
}
static void record(struct result *r, int64_t late_ns) {
    uint64_t ns = late_ns > 0 ? (uint64_t)late_ns : 0, us = ns / 1000;
    if (r->samples == 0 || ns < r->min_ns) r->min_ns = ns;
    if (ns > r->max_ns) r->max_ns = ns;
    r->sum_ns += ns;
    r->samples++;
    r->hist[us < BUCKETS ? us : BUCKETS - 1]++;
    if (us > 500) r->late++;
}
/* The next wake-up that is still ahead. Never one in the past: sleeping until
 * then would return at once, and the loop would not give the CPU back. */
static int64_t next_target(int64_t target, int64_t now, int64_t step, uint32_t *missed) {
    target += step;
    if (target <= now) {
        int64_t n = (now - target) / step + 1;
        *missed += (uint32_t)n;
        target += n * step;
    }
    return target;
}
static int limit_rt_time(void) {
    const struct rlimit r = {RT_LIMIT_US, RT_LIMIT_US};
    return setrlimit(RLIMIT_RTTIME, &r);
}
static __attribute__((noreturn)) void leave(int rc) {
    for (;;) syscall(SYS_exit_group, rc);
}
static void measure(struct result *r, int prio, int64_t start, int64_t end, int64_t step, pid_t parent) {
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET((size_t)r->cpu, &one);
    const struct sched_param p = {.sched_priority = prio};
    /* The limit comes before the priority. */
    if (limit_rt_time() != 0 || sched_setaffinity(0, sizeof(one), &one) != 0 ||
        sched_setscheduler(0, SCHED_FIFO | SCHED_RESET_ON_FORK, &p) != 0) {
        r->error = errno ? errno : EIO;
        leave(1);
    }
    if (ula_sandbox_keep_only_caps(0) != 0 || prctl(PR_SET_DUMPABLE, 0) != 0 || prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent) leave(2);
    (void)mlockall(MCL_CURRENT); /* fewer page faults in the numbers; not essential */
    if (sleep_only_filter() != 0) leave(2);
    for (int64_t target = start; target < end;) {
        const struct timespec t = to_ts(target);
        if (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) != 0) continue;
        int64_t now = now_ns();
        record(r, now - target);
        target = next_target(target, now, step, &r->missed);
    }
    r->done = 1;
    leave(0);
}
static unsigned percentile(const uint32_t *hist, uint64_t samples, unsigned per_mille) {
    uint64_t want = (samples * per_mille + 999) / 1000, seen = 0;
    for (unsigned i = 0; i < BUCKETS; i++)
        if ((seen += hist[i]) >= want && want) return i;
    return 0;
}
/* Compared with common buffers at 48 kHz: 64 frames last 1.3 ms, 256 5.3 ms. */
static const char *risk(uint64_t max_ns) {
    return max_ns < 500000 ? "low" : max_ns < 2000000 ? "medium" : "high";
}
static const char *preemption(const char *version) {
    return strstr(version, "PREEMPT_RT") ? "realtime" : strstr(version, "PREEMPT_DYNAMIC") ? "dynamic" : strstr(version, "PREEMPT") ? "full" : "none";
}
static int worse_first(const void *a, const void *b) {
    const struct result *x = *(const struct result *const *)a, *y = *(const struct result *const *)b;
    return x->max_ns != y->max_ns ? (x->max_ns < y->max_ns ? 1 : -1) : x->cpu - y->cpu;
}
/* 0 if there is something to report */
static int report(struct result *all, int n, int prio, int duration, int interval) {
    static struct result sum;
    static struct result *order[MAX_CPUS];
    int used = 0, lost = 0;
    memset(&sum, 0, sizeof(sum));
    for (int i = 0; i < n; i++) {
        struct result *r = &all[i];
        if (!r->done) lost++;
        if (r->samples == 0) continue;
        if (sum.samples == 0 || r->min_ns < sum.min_ns) sum.min_ns = r->min_ns;
        if (r->max_ns > sum.max_ns) sum.max_ns = r->max_ns;
        sum.samples += r->samples, sum.sum_ns += r->sum_ns, sum.missed += r->missed, sum.late += r->late;
        for (int b = 0; b < BUCKETS; b++) sum.hist[b] += r->hist[b];
        order[used++] = r;
    }
    if (used == 0) {
        fprintf(stderr, "RT_ERR: no CPU could be measured\n");
        return -1;
    }
    struct utsname u;
    printf("RT_PROBE prio=%d duration_s=%d interval_us=%d cpus=%d samples=%u min_us=%llu avg_us=%llu p99_us=%u max_us=%llu over_500us=%u missed=%u xrun_risk=%s preemption=%s\n",
           prio, duration, interval, used, sum.samples, (unsigned long long)sum.min_ns / 1000, (unsigned long long)(sum.sum_ns / sum.samples / 1000),
           percentile(sum.hist, sum.samples, 990), (unsigned long long)sum.max_ns / 1000, sum.late, sum.missed, risk(sum.max_ns), uname(&u) == 0 ? preemption(u.version) : "unknown");
    qsort(order, (size_t)used, sizeof(order[0]), worse_first);
    for (int i = 0; i < used && i < SHOWN_CPUS; i++)
        printf("RT_CPU cpu=%d samples=%u min_us=%llu avg_us=%llu p99_us=%u max_us=%llu over_500us=%u missed=%u\n", order[i]->cpu, order[i]->samples,
               (unsigned long long)order[i]->min_ns / 1000, (unsigned long long)(order[i]->sum_ns / order[i]->samples / 1000),
               percentile(order[i]->hist, order[i]->samples, 990), (unsigned long long)order[i]->max_ns / 1000, order[i]->late, order[i]->missed);
    if (used > SHOWN_CPUS) printf("NOTE the %d CPUs with the longest delays are shown\n", SHOWN_CPUS);
    if (lost) printf("NOTE %d of %d measurements ended early\n", lost, n);
    if (sum.max_ns >= 500000)
        printf("NEXT find what delays them: ula-crash-irq-diag --irq --storms, ula-power-thermal --thermal (throttling), ula-dmesg. A larger audio buffer hides delays up to its length\n");
    return 0;
}
static int latency_probe(int duration, int prio, int interval) {
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
        fprintf(stderr, "RT_ERR: cannot list the CPUs: %s\n", strerror(errno));
        return ULA_EXIT_ERR;
    }
    int cpus[MAX_CPUS], n = 0;
    for (int c = 0; c < CPU_SETSIZE && n < MAX_CPUS; c++)
        if (CPU_ISSET((size_t)c, &allowed)) cpus[n++] = c;
    struct result *all = mmap(NULL, (size_t)n * sizeof(*all), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
    if (all == MAP_FAILED) {
        fprintf(stderr, "RT_ERR: out of memory\n");
        return ULA_EXIT_ERR;
    }
    if (ula_sandbox_apply_landlock(NULL, 0) != 0 || ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0 ||
        ula_sandbox_set_effective_caps(CAP_NICE) != 0) return deny("cannot confine the helper");
    const pid_t self = getpid();
    pid_t pids[MAX_CPUS];
    const int64_t step = interval * 1000LL, start = now_ns() + 200000000LL, end = start + duration * 1000000000LL;
    fflush(NULL);
    for (int i = 0; i < n; i++) {
        all[i].cpu = cpus[i];
        pids[i] = fork();
        /* Spread over one interval, so that they do not all wake up together. */
        if (pids[i] == 0) measure(&all[i], prio, start + step * i / n, end, step, self);
    }
    int dropped = ula_sandbox_keep_only_caps(0);
    const int64_t deadline = end + 2000000000LL;
    for (int i = 0; i < n; i++) {
        while (pids[i] > 0) {
            pid_t w = waitpid(pids[i], NULL, WNOHANG);
            if (w == pids[i] || (w < 0 && errno != EINTR)) break;
            if (dropped != 0 || now_ns() > deadline) (void)kill(pids[i], SIGKILL);
            const struct timespec pause = to_ts(20000000);
            (void)nanosleep(&pause, NULL);
        }
    }
    if (dropped != 0) return deny("failed to drop capabilities");
    int refused = 0;
    for (int i = 0; i < n; i++) refused += all[i].error == EPERM;
    if (refused == n) {
        fprintf(stderr, "RT_UNAVAIL: the kernel refuses real-time priority (the helper lacks cap_sys_nice, or the kernel has CONFIG_RT_GROUP_SCHED and gives this group no real-time budget)\n");
        return ULA_EXIT_UNAVAIL;
    }
    return report(all, n, prio, duration, interval) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

/* ---- renice, ioprio ---- */

/* The process' status; the descriptor stays tied to this process, so reading it
 * fails once it is gone, even if its PID has been given to another one. */
static int read_status(int fd, unsigned *uid, unsigned *threads) {
    static char buf[8192];
    ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) return -1;
    buf[n] = '\0';
    unsigned u[4];
    const char *p = strstr(buf, "\nUid:"), *t = strstr(buf, "\nThreads:");
    if (!p || sscanf(p + 5, "%u %u %u %u", &u[0], &u[1], &u[2], &u[3]) != 4) return -1;
    *uid = u[0] == u[1] && u[1] == u[2] && u[2] == u[3] ? u[0] : UINT_MAX;
    *threads = 1;
    if (t) (void)sscanf(t + 9, "%u", threads);
    return 0;
}
/* From here on: this one setpriority() call, reading, writing the answer. */
static int renice_filter(int pid, int value) {
    const struct sock_filter prog[] = {
        ALLOW_NR(__NR_pread64),
        ALLOW_NR(__NR_write),
        ALLOW_NR(__NR_getpriority),
        ALLOW_NR(__NR_exit_group),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_setpriority, 1, 0),
        KILL,
        ARG_IS(0, PRIO_PROCESS),
        ARG_IS(1, pid),
        ARG_IS(2, value),
        ALLOW,
    };
    return INSTALL(prog);
}
static int change(int pid, int is_nice, int value, const char *name) {
    static char out[1024];
    char path[64];
    unsigned uid = 0, threads = 1;
    setvbuf(stdout, out, _IOFBF, sizeof(out));
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || read_status(fd, &uid, &threads) != 0) {
        fprintf(stderr, "RT_ERR: there is no process %d\n", pid);
        return ULA_EXIT_ERR;
    }
    if (uid != getuid()) {
        fprintf(stderr, "SECURITY_DENY: process %d belongs to another user\n", pid);
        return ULA_EXIT_POLICY;
    }
    errno = 0;
    int before = is_nice ? getpriority(PRIO_PROCESS, (id_t)pid) : (int)syscall(SYS_ioprio_get, IOPRIO_WHO_PROCESS, pid);
    if (before == -1 && errno) {
        fprintf(stderr, "RT_ERR: cannot read the priority of %d: %s\n", pid, strerror(errno));
        return ULA_EXIT_ERR;
    }
    const int lower = is_nice && value < before;
    if (!lower && ula_sandbox_keep_only_caps(0) != 0) return deny("failed to drop capabilities");
    if (ula_sandbox_apply_landlock(NULL, 0) != 0 || ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0 ||
        (lower && ula_sandbox_set_effective_caps(CAP_NICE) != 0) || (is_nice && renice_filter(pid, value) != 0)) return deny("cannot confine the helper");
    int rc = is_nice ? (int)syscall(SYS_setpriority, PRIO_PROCESS, pid, value) : (int)syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, pid, value);
    int why = errno;
    if (rc != 0) {
        if (lower && (why == EACCES || why == EPERM)) {
            fprintf(stderr, "RT_UNAVAIL: a lower nice value needs cap_sys_nice, which the helper does not have\n");
            return ULA_EXIT_UNAVAIL;
        }
        fprintf(stderr, "RT_ERR: cannot change process %d: %s\n", pid, strerror(why));
        return ULA_EXIT_ERR;
    }
    if (read_status(fd, &uid, &threads) != 0) {
        fprintf(stderr, "RT_ERR: process %d ended meanwhile\n", pid);
        return ULA_EXIT_ERR;
    }
    if (is_nice) {
        printf("RENICE pid=%d before=%d now=%d undo=\"ula-rt-test renice %d %d\"\n", pid, before, value, pid, before);
    } else {
        int class = before >> 13, level = before & 7;
        if (class == IOPRIO_BE) printf("IOPRIO pid=%d before=be:%d now=%s undo=\"ula-rt-test ioprio %d be:%d\"\n", pid, level, name, pid, level);
        else printf("IOPRIO pid=%d before=%s now=%s\n", pid, class == IOPRIO_IDLE ? "idle" : class == 1 ? "realtime" : "default", name);
    }
    if (threads > 1) printf("NOTE it has %u threads; only number %d was changed (the others have their own numbers in /proc/%d/task)\n", threads, pid, pid);
    return ULA_EXIT_OK;
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-rt-test latency-probe [--duration <1..10>] [--prio <1..80>] [--interval-us <200..2000>]\n"
                    "       ula-rt-test renice <pid> <-10..19>\n"
                    "       ula-rt-test ioprio <pid> <be:0..7|idle>\n");
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(CAP_NICE) != 0 || ula_sandbox_set_effective_caps(0) != 0)
        return deny("failed to drop capabilities");
    if (argc < 2) return usage();
    int rc;
    long pid, value;
    if (strcmp(argv[1], "latency-probe") == 0) {
        long duration = 3, prio = 70, interval = 1000;
        for (int i = 2; i < argc; i += 2) {
            const char *v = i + 1 < argc ? argv[i + 1] : NULL;
            if (strcmp(argv[i], "--prio") == 0 && number(v, 1, 99, &prio)) {
                if (prio > MAX_PRIO) {
                    fprintf(stderr, "SECURITY_DENY: priorities above %d could hold up the kernel's own threads\n", MAX_PRIO);
                    return ULA_EXIT_POLICY;
                }
            } else if (!(strcmp(argv[i], "--duration") == 0 && number(v, 1, 10, &duration)) &&
                       !(strcmp(argv[i], "--interval-us") == 0 && number(v, 200, 2000, &interval))) {
                return usage();
            }
        }
        rc = latency_probe((int)duration, (int)prio, (int)interval);
    } else if (argc == 4 && strcmp(argv[1], "renice") == 0 && number(argv[2], 1, INT_MAX, &pid) && number(argv[3], -10, 19, &value)) {
        rc = change((int)pid, 1, (int)value, NULL);
    } else if (argc == 4 && strcmp(argv[1], "ioprio") == 0 && number(argv[2], 1, INT_MAX, &pid)) {
        const char *s = argv[3];
        if (strcmp(s, "idle") == 0) value = IOPRIO_IDLE << 13;
        else if (strncmp(s, "be:", 3) == 0 && number(s + 3, 0, 7, &value) && !s[4]) value |= IOPRIO_BE << 13;
        else return usage();
        rc = change((int)pid, 0, (int)value, s);
    } else {
        return usage();
    }
    /* Not exit(): the last filter allows little more than this. */
    if (fflush(stdout) != 0 && rc == ULA_EXIT_OK) rc = ULA_EXIT_ERR;
    _exit(rc);
}
