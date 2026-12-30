/* ula-time-ctl without setting any clock: which times it would accept, which
 * hint files prove something, and what the last filter allows.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_time_ctl_main
#include "../../helpers/tier_b/ula-time-ctl.c"
#undef main
#include <signal.h>
#include <sys/wait.h>

/* Not _exit(): AddressSanitizer adds system calls of its own there. */
#define OUT(rc) syscall(SYS_exit_group, rc)
static int bad;
static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static int finish(pid_t pid) {
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid) return -1;
    return WIFSIGNALED(st) ? 1000 + WTERMSIG(st) : WEXITSTATUS(st);
}
#define IN_FILTER(code)                                                                    \
    __extension__({                                                                        \
        fflush(NULL);                                                                      \
        pid_t child_ = fork();                                                             \
        if (child_ == 0) {                                                                 \
            if (ula_sandbox_init_no_new_privs() != 0 || one_clock_filter() != 0) OUT(99);  \
            code;                                                                          \
            OUT(0);                                                                        \
        }                                                                                  \
        finish(child_);                                                                    \
    })
#define KILLED (1000 + SIGSYS)
#define ID "01234567-89ab-cdef-0123-456789abcdef"

static char path[PATH_MAX];
static void put(const char *text, mode_t mode) {
    unlink(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || write(fd, text, strlen(text)) != (ssize_t)strlen(text) || fchmod(fd, mode) != 0) exit(2);
    close(fd);
}
static int trusted(void) {
    struct stat st;
    int fd = open_trusted(path, &st);
    if (fd >= 0) close(fd);
    return fd >= 0;
}
static int64_t parsed(const char *s) {
    int64_t v;
    return parse_time(s, &v) ? v : -1;
}

int main(int argc, char **argv) {
    if (argc != 2 || snprintf(path, sizeof(path), "%s/time-hint", argv[1]) >= (int)sizeof(path) || chmod(argv[1], 0755) != 0) return 2;
    const int64_t H = 1800000000000LL, F = 1700000000000LL, OLD = 1230768000000LL;
    int64_t to;

    check(decide(OLD, F, -1, -1, 0, &to) == SET && to == F, "to the floor");
    check(decide(F, F, -1, -1, 0, &to) == NOTHING && decide(H, F, -1, -1, 0, &to) == NOTHING, "never back to the floor");
    check(decide(OLD, F, H, H, 0, &to) == SET && to == H, "to the hint");
    check(decide(OLD, F, H, H + TOLERANCE_MS, 0, &to) == SET && to == H, "the argument is not the new time");
    check(decide(OLD, F, H, H + TOLERANCE_MS + 1, 0, &to) == TOO_FAR && decide(OLD, F, H, H - TOLERANCE_MS - 1, 0, &to) == TOO_FAR, "too far from the hint");
    check(decide(OLD, F, -1, F, 0, &to) == NO_REFERENCE && decide(H, F, -1, H + 1, 0, &to) == NO_REFERENCE, "no hint");
    check(decide(H, F, H, H, 0, &to) == BACKWARD && decide(H + 1000, F, H, H, 0, &to) == BACKWARD, "backward");
    check(decide(H + 100000, F, H, H + 200000, 0, &to) == NOTHING, "a clock ahead of the hint stays, whatever is asked");
    check(decide(H - 1000, F, H, H, 0, &to) == NOTHING, "not worth it");
    check(decide(OLD, F, H, H, 1, &to) == SYNCED, "network time is in charge");
    srand(1);
    for (int i = 0; i < 1000000; i++) {
        int64_t now = H + (rand() % 2000000 - 1000000), hint = rand() % 4 ? H + (rand() % 2000000 - 1000000) : -1, floor = H + (rand() % 2000000 - 1000000),
                target = rand() % 4 ? H + (rand() % 2000000 - 1000000) : -1;
        if (decide(now, floor, hint, target, rand() % 8 == 0, &to) == SET && (to <= now || (to != hint && to != floor))) { check(0, "only forward, only to a trusted time"); break; }
    }

    int64_t b = build_time(), real = (int64_t)time(NULL);
    check(b > 1767225600 && b <= real, "the build time is in the past");

    const char *good = "epoch=1800000000\nboottime=100.250\nboot_id=" ID "\nsource=llm.example\n";
    check(hinted_time(good, ID "\n", 160250, 1700000000) == H + 60000, "a hint, one minute later");
    check(hinted_time(good, ID "\n", 100250, 1800000200) == H, "a floor that is a little ahead");
    check(hinted_time(good, ID "\n", 160250, 1800000301) == -1, "older than the floor");
    check(hinted_time(good, "11234567-89ab-cdef-0123-456789abcdef\n", 160250, 0) == -1 && hinted_time(good, "", 160250, 0) == -1, "another boot");
    check(hinted_time(good, ID, 100249, 0) == -1, "from the future of this boot");
    static const char *const broken[] = {
        "", "epoch=1800000000\n", "epoch=-5\nboottime=1.000\nboot_id=" ID "\n", "epoch=1800000000\nboottime=1\nboot_id=" ID "\n",
        "epoch=1800000000\nboottime=1.0\nboot_id=" ID "\n", "epoch=1800000000\nboottime=.000\nboot_id=" ID "\n", "epoch=1800000000\nboottime=1.x00\nboot_id=" ID "\n",
        "epoch=9999999999\nboottime=1.000\nboot_id=" ID "\n", "epoch=99999999999999999999\nboottime=1.000\nboot_id=" ID "\n",
        "epoch=1800000000\nepoch=1900000000\nboottime=1.000\nboot_id=" ID "\n", "epoch=1800000000\nboottime=1.000\nboot_id=0123\n", " epoch=1800000000\nboottime=1.000\nboot_id=" ID "\n",
    };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++)
        if (hinted_time(broken[i], ID, 160250, 0) != -1) check(0, broken[i]);
    char junk[256];
    for (int i = 0; i < 200000; i++) {
        size_t n = strlen(good);
        memcpy(junk, good, n + 1);
        for (int k = 0; k < 4; k++) junk[(size_t)rand() % n] = (char)(rand() % 256);
        (void)hinted_time(junk, ID, 160250, 0);
    }

    /* Whose file is it? The test owns it, so "the caller" is someone else. */
    caller = getuid() + 1;
    put(good, 0644);
    check(trusted(), "a file of another user");
    put(good, 0664);
    check(!trusted(), "writable by a group");
    put(good, 0646);
    check(!trusted(), "writable by everyone");
    put(good, 0644);
    if (chmod(argv[1], 0777) != 0) return 2;
    check(!trusted(), "in a directory that everyone can change");
    if (chmod(argv[1], 0755) != 0) return 2;
    caller = getuid();
    check(!trusted(), "the caller's own file");
    caller = getuid() + 1;
    unlink(path);
    if (symlink("/etc/passwd", path) != 0) return 2;
    check(!trusted(), "a symbolic link");
    unlink(path);
    if (mkfifo(path, 0644) != 0) return 2;
    check(!trusted(), "a pipe");
    unlink(path);
    check(!trusted(), "no file");

    check(parsed("1798590893") == 1798590893 && parsed("2026-12-30T00:34:53Z") == 1798590893 && parsed("2026-12-30T01:34:53+01:00") == 1798590893 && parsed("2026-12-29T19:04:53-05:30") == 1798590893, "times");
    static const char *const no_times[] = {"", "-1", "1e9", " 1", "9999999999", "2026-12-30", "2026-12-30T00:34:53", "2026-12-30 00:34:53Z", "2026-02-30T00:00:00Z", "2026-13-01T00:00:00Z", "2026-12-30T24:00:00Z",
                                           "2026-12-30T00:34:53z", "2026-12-30T00:34:53+0100", "2026-12-30T00:34:53+99:00", "1960-01-01T00:00:00Z", "2026-12-30T00:34:53.5Z", "2300-01-01T00:00:00Z", "now"};
    for (size_t i = 0; i < sizeof(no_times) / sizeof(no_times[0]); i++)
        if (parsed(no_times[i]) != -1) check(0, no_times[i]);

    const struct timespec ts = {.tv_sec = -1}; /* invalid: must not change anything even as root */
    check(IN_FILTER(if (syscall(SYS_clock_settime, CLOCK_REALTIME, &ts) == 0) OUT(1)) == 0, "the one clock");
    check(IN_FILTER(syscall(SYS_clock_settime, CLOCK_MONOTONIC, &ts)) == KILLED, "another clock");
    check(IN_FILTER(syscall(SYS_settimeofday, NULL, NULL)) == KILLED, "settimeofday");
    check(IN_FILTER(syscall(SYS_adjtimex, NULL)) == KILLED && IN_FILTER(syscall(SYS_clock_adjtime, CLOCK_REALTIME, NULL)) == KILLED, "adjtimex");
    check(IN_FILTER(syscall(SYS_openat, AT_FDCWD, "/dev/rtc0", O_RDONLY)) == KILLED && IN_FILTER(syscall(SYS_ioctl, 0, 0, 0)) == KILLED, "the hardware clock");
    return bad;
}
