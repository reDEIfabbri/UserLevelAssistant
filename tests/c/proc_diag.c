/* ula-proc-diag on this test's own processes: a lock and a holder are
 * attributed to the right PID, a process without the file is not, and the base
 * filter denies signals. Argument: a scratch file. Exit 0 = as specified. */
#define main ula_proc_diag_main
#include "../../helpers/tier_b/ula-proc-diag.c"
#undef main

#include <sys/file.h>

/* Runs one report in a child with its output in a file; returns the exit code. */
static int capture(int (*report)(const char *), const char *path, int with_caps_split, char *out, size_t sz) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%.4000s.out", path);
    pid_t pid = fork();
    if (pid == 0) {
        if (!freopen(tmp, "w", stdout) || base_seccomp() != 0 || (!with_caps_split && confine() != 0)) _exit(99);
        int rc = report(path);
        fflush(stdout);
        _exit(rc);
    }
    int st = 0;
    (void)waitpid(pid, &st, 0);
    FILE *f = fopen(tmp, "r");
    size_t n = f ? fread(out, 1, sz - 1, f) : 0;
    out[n] = '\0';
    if (f) fclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int bad;
static void expect(const char *what, int ok, const char *out) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s: %s\n", what, out);
    bad = 1;
}

int main(int argc, char **argv) {
    char out[8192], want[64];
    if (argc != 2 || ula_sandbox_init_no_new_privs() != 0) return 2;
    int ready[2];
    if (pipe(ready) != 0) return 2;
    pid_t holder = fork();
    if (holder == 0) {
        int fd = open(argv[1], O_RDWR | O_CREAT, 0600);
        if (fd < 0 || flock(fd, LOCK_EX) != 0 || write(ready[1], "x", 1) != 1) _exit(1);
        sleep(30);
        _exit(0);
    }
    char c;
    close(ready[1]);
    if (read(ready[0], &c, 1) != 1) return 2;

    int rc = capture(report_locks, argv[1], 0, out, sizeof(out));
    snprintf(want, sizeof(want), " pid=%d ", (int)holder);
    expect("lock owner", rc == ULA_EXIT_OK && strstr(out, want) && strstr(out, "type=FLOCK mode=WRITE"), out);
    /* Unprivileged, other users' processes cannot be examined: then the exit
     * code is 4 and the answer is "unknown", but never "none". */
    rc = capture(report_holders, argv[1], 1, out, sizeof(out));
    expect("holder", (rc == ULA_EXIT_OK || rc == ULA_EXIT_UNAVAIL) && strstr(out, want) && !strstr(out, " none"), out);
    char *second = strstr(out, "pid=");
    expect("only one holder", second && !strstr(second + 4, "pid="), out);

    pid_t p = fork();
    if (p == 0) _exit(base_seccomp() == 0 && kill(holder, 0) != 0 && errno == EPERM ? 0 : 1);
    int st = 0;
    (void)waitpid(p, &st, 0);
    expect("signals denied", WIFEXITED(st) && WEXITSTATUS(st) == 0, "");

    kill(holder, SIGKILL);
    (void)waitpid(holder, NULL, 0);
    rc = capture(report_locks, argv[1], 0, out, sizeof(out));
    expect("released lock", rc == ULA_EXIT_OK && strstr(out, " none"), out);
    return bad;
}
