/* ula_tool.c: a stock tool is confined, and a repair is never cut short.
 * Argument: an empty directory. Exit 0 = as specified. */
#define _GNU_SOURCE
#include "ula_tool.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int bad;
static struct ula_tool_result r;
static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s (status=%d running=%d head=%.300s)\n", what, r.status, r.running, r.head);
    bad = 1;
}

static void sh(const char *script, const char *dir, int timeout, int must_finish) {
    char *argv[] = { "sh", "-c", (char *)script, NULL };
    struct ula_landlock_rule rule = { dir, ula_ll_rw_mask(), 0 };
    static char bin[256];
    if (ula_tool_find("sh", bin, sizeof(bin)) != 0) exit(2);
    struct ula_tool t = { .bin = bin, .argv = argv, .rules = &rule, .n_rules = 1, .hold_fd = -1,
                          .timeout_s = timeout, .must_finish = must_finish };
    if (ula_tool_run(&t, &r) != 0) exit(2);
}

int main(int argc, char **argv) {
    char path[512];
    if (argc != 2 || chdir(argv[1]) != 0) return 2;
    const char *dir = argv[1];
    char s[2048];

    expect("a missing tool is not found", ula_tool_find("ula-no-such-tool", path, sizeof(path)) != 0);

    setenv("ULA_LEAK", "1", 1);
    snprintf(s, sizeof(s), "echo ok > %s/a; cat /etc/passwd && echo READ; echo x > /tmp/ula-tool-escape && echo WROTE; "
                           "echo leak=$ULA_LEAK; grep CapEff /proc/self/status; exit 7", dir);
    sh(s, dir, 20, 0);
    expect("exit status passed on", r.status == 7 && !r.running);
    snprintf(path, sizeof(path), "%s/a", dir);
    expect("allowed directory is writable", access(path, F_OK) == 0);
    expect("nothing else is readable or writable", !strstr(r.head, "READ") && !strstr(r.head, "WROTE") && !strstr(r.head, "root:"));
    expect("environment is fixed", strstr(r.head, "leak=\n") != NULL);

    sh("i=0; while [ $i -lt 20000 ]; do echo line$i; i=$((i+1)); done", dir, 60, 0);
    expect("both ends of long output are kept", r.status == 0 && strncmp(r.head, "line0\n", 6) == 0 &&
           strstr(r.tail, "line19999\n") && r.total > 2 * ULA_TOOL_KEEP);

    snprintf(s, sizeof(s), "sleep 3; echo late; echo b > %s/killed", dir);
    sh(s, dir, 1, 0);
    expect("a check is stopped at the timeout", r.running);
    snprintf(s, sizeof(s), "sleep 3; echo late; echo late; echo c > %s/finished", dir);
    sh(s, dir, 1, 1);
    expect("a repair is still running after the timeout", r.running);
    sleep(5);
    snprintf(path, sizeof(path), "%s/killed", dir);
    expect("the stopped check did nothing more", access(path, F_OK) != 0);
    snprintf(path, sizeof(path), "%s/finished", dir);
    expect("the repair went on to its end without a reader", access(path, F_OK) == 0);
    return bad;
}
