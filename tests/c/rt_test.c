/* ula-rt-test without real-time priority: the loop never plans a wake-up in the
 * past, the measuring process can only sleep, and a capability that could change
 * any process can change exactly one. Exit 0 = as specified. */
#define main ula_rt_test_main
#include "../../helpers/tier_b/ula-rt-test.c"
#undef main

/* Not leave(): AddressSanitizer adds system calls before a noreturn call. */
#define OUT(rc) syscall(SYS_exit_group, rc)

static int bad;
static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
/* 0..255 exit code, 1000 + signal */
static int finish(pid_t pid) {
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid) return -1;
    return WIFSIGNALED(st) ? 1000 + WTERMSIG(st) : WEXITSTATUS(st);
}
#define IN_CHILD(code)                      \
    __extension__({                         \
        fflush(NULL);                       \
        pid_t child_ = fork();              \
        if (child_ == 0) {                  \
            if (ula_sandbox_init_no_new_privs() != 0) OUT(99); \
            code;                           \
            OUT(0);                       \
        }                                   \
        finish(child_);                     \
    })
#define KILLED (1000 + SIGSYS)

static struct result all[3];

int main(void) {
    long v = 0;
    check(number("-10", -10, 19, &v) && v == -10 && number("19", -10, 19, &v) && !number("20", -10, 19, &v) && !number("", 0, 9, &v) && !number("1x", 0, 9, &v) &&
          !number(" 1", 0, 9, &v) && !number("+1", 0, 9, &v) && !number("-", -9, 9, &v) && !number(NULL, 0, 9, &v) && !number("99999999999999999999", 0, LONG_MAX, &v), "numbers");

    uint32_t missed = 0;
    check(next_target(1000, 1010, 100, &missed) == 1100 && missed == 0, "the next wake-up");
    check(next_target(1000, 1100, 100, &missed) == 1200 && missed == 1, "a wake-up that is due right now is skipped");
    missed = 0;
    check(next_target(1000, 5550, 100, &missed) == 5600 && missed == 45, "after a long delay");
    srand(1);
    for (int i = 0; i < 100000; i++) {
        int64_t t = rand(), now = t + rand() % 100000000, step = 200000 + rand() % 1800000, next = next_target(t, now, step, &missed);
        if (next <= now || next > now + step || (next - t) % step != 0) { check(0, "never in the past, never skips too much"); break; }
    }

    for (int i = 0; i < 1000; i++) record(&all[0], i == 0 ? 2500000 : 20000);
    all[0].cpu = 2, all[0].done = 1;
    for (int i = 0; i < 1000; i++) record(&all[1], i == 0 ? -5 : 30000000);
    all[1].cpu = 5;
    check(all[0].min_ns == 20000 && all[0].max_ns == 2500000 && all[0].late == 1 && percentile(all[0].hist, 1000, 990) == 20 && percentile(all[0].hist, 1000, 1000) == 2500, "statistics");
    check(all[1].min_ns == 0 && all[1].hist[BUCKETS - 1] == 999, "delays beyond the last bucket");
    check(strcmp(risk(499999), "low") == 0 && strcmp(risk(500000), "medium") == 0 && strcmp(risk(2000000), "high") == 0, "risk");
    check(strcmp(preemption("#1 SMP PREEMPT_RT x"), "realtime") == 0 && strcmp(preemption("#1 SMP PREEMPT_DYNAMIC x"), "dynamic") == 0 && strcmp(preemption("#1 SMP x"), "none") == 0, "preemption");
    FILE *tmp = tmpfile();
    int keep = dup(STDOUT_FILENO);
    static char out[8192];
    if (!tmp || dup2(fileno(tmp), STDOUT_FILENO) < 0) return 2;
    int rc = report(all, 3, 70, 1, 1000);
    fflush(stdout);
    dup2(keep, STDOUT_FILENO);
    rewind(tmp);
    out[fread(out, 1, sizeof(out) - 1, tmp)] = '\0';
    check(rc == 0 && strstr(out, "cpus=2 samples=2000 min_us=0 ") && strstr(out, "max_us=30000 ") && strstr(out, "xrun_risk=high") && strstr(out, "NOTE 2 of 3 measurements ended early"), "report");
    const char *first = strstr(out, "RT_CPU cpu=5"), *second = strstr(out, "RT_CPU cpu=2");
    check(first && second && first < second, "the worst CPU first");

    /* The measuring process */
    check(IN_CHILD({
              struct rlimit r;
              if (limit_rt_time() != 0 || getrlimit(RLIMIT_RTTIME, &r) != 0 || r.rlim_cur != RT_LIMIT_US || r.rlim_max != RT_LIMIT_US) OUT(1);
              r.rlim_max = RLIM_INFINITY;
              if (geteuid() != 0 && setrlimit(RLIMIT_RTTIME, &r) == 0) OUT(2);
          }) == 0, "the time limit is hard");
    const struct timespec past = {0, 1};
    check(IN_CHILD(if (sleep_only_filter() != 0 || clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &past, NULL) != 0) OUT(1); (void)now_ns()) == 0, "it can sleep and read the clock");
    const struct sched_param p = {.sched_priority = 99};
    check(IN_CHILD(if (sleep_only_filter() == 0) syscall(SYS_sched_setscheduler, 0, SCHED_FIFO, &p)) == KILLED, "it cannot raise its priority");
    check(IN_CHILD(if (sleep_only_filter() == 0) syscall(SYS_clone, SIGCHLD, 0, 0, 0, 0)) == KILLED, "it cannot start another one");
    check(IN_CHILD(if (sleep_only_filter() == 0) syscall(SYS_prlimit64, 0, RLIMIT_RTTIME, NULL, NULL)) == KILLED, "it cannot touch its limit");
    check(IN_CHILD(if (sleep_only_filter() == 0) syscall(SYS_openat, AT_FDCWD, "/", O_RDONLY)) == KILLED, "it cannot open files");

    /* renice: one process, one value */
    int me = getpid();
    check(IN_CHILD(if (renice_filter(me, 0) != 0 || (syscall(SYS_setpriority, PRIO_PROCESS, me, 0) != 0 && errno != EACCES)) OUT(1)) == 0, "the validated call");
    check(IN_CHILD(if (renice_filter(me, -5) != 0 || (syscall(SYS_setpriority, PRIO_PROCESS, me, -5) != 0 && errno != EACCES && errno != EPERM)) OUT(1)) == 0, "a negative value");
    check(IN_CHILD(if (renice_filter(me, 0) == 0) syscall(SYS_setpriority, PRIO_PROCESS, 1, 0)) == KILLED, "another process");
    check(IN_CHILD(if (renice_filter(me, 0) == 0) syscall(SYS_setpriority, PRIO_USER, me, 0)) == KILLED, "a whole user");
    check(IN_CHILD(if (renice_filter(me, 0) == 0) syscall(SYS_setpriority, PRIO_PROCESS, me, 1)) == KILLED, "another value");
    check(IN_CHILD(if (renice_filter(me, 0) == 0) syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, me, 0)) == KILLED, "ioprio");
    check(IN_CHILD(if (renice_filter(me, 0) == 0) syscall(SYS_sched_setscheduler, me, SCHED_FIFO, &p)) == KILLED, "real-time priority");

    pid_t victim = fork();
    if (victim == 0) {
        pause();
        OUT(0);
    }
    char path[64];
    unsigned uid = 0, threads = 0;
    snprintf(path, sizeof(path), "/proc/%d/status", victim);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    check(read_status(fd, &uid, &threads) == 0 && uid == getuid() && threads == 1, "status");
    int nul = open("/dev/null", O_WRONLY | O_CLOEXEC);
#define CHANGE(...) IN_CHILD(dup2(nul, STDOUT_FILENO); dup2(nul, STDERR_FILENO); int r_ = change(__VA_ARGS__); fflush(stdout); OUT(r_))
    check(CHANGE(victim, 1, 7, NULL) == ULA_EXIT_OK && getpriority(PRIO_PROCESS, (id_t)victim) == 7, "a higher nice value needs no capability");
    check(CHANGE(victim, 0, (IOPRIO_BE << 13) | 6, "be:6") == ULA_EXIT_OK && syscall(SYS_ioprio_get, IOPRIO_WHO_PROCESS, victim) == ((IOPRIO_BE << 13) | 6), "ioprio needs none either");
    if (getuid() != 0) {
        check(CHANGE(victim, 1, 2, NULL) == ULA_EXIT_UNAVAIL && getpriority(PRIO_PROCESS, (id_t)victim) == 7, "a lower one does");
        check(CHANGE(1, 1, 19, NULL) == ULA_EXIT_POLICY && CHANGE(1, 0, IOPRIO_IDLE << 13, "idle") == ULA_EXIT_POLICY, "processes of other users");
    }
    kill(victim, SIGKILL);
    (void)finish(victim);
    check(read_status(fd, &uid, &threads) != 0, "a process that is gone is noticed, whoever has its PID now");
    check(CHANGE(victim, 1, 9, NULL) == ULA_EXIT_ERR, "no such process");
    return bad;
}
