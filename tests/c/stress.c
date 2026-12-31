/* ula-stress without its tools: what counts as a good result, and the memory
 * that the cgroups leave. Argument: an empty directory. Exit 0 = as specified. */
#define main stress_main
#include "../../helpers/tier_a/ula-stress.c"
#undef main

#include <sys/stat.h>

static int bad;
static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}

static struct ula_tool_result *res(int status, int running, const char *head, const char *tail) {
    static struct ula_tool_result r;
    memset(&r, 0, sizeof(r));
    r.status = status;
    r.running = running;
    snprintf(r.head, sizeof(r.head), "%s", head);
    snprintf(r.tail, sizeof(r.tail), "%s", tail);
    return &r;
}

static void put(const char *dir, const char *name, const char *text) {
    char path[600];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "we");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    static const char good[] = "got  64MB (67108864 bytes), trying mlock ...locked.\nLoop 1/1:\nDone.\n";
    static const char small[] = "got  64MB, trying mlock ...too many pages, reducing...\ngot  7MB, trying mlock ...locked.\nDone.\n";
    expect("a finished test is ok", mem_result(res(0, 0, good, "")) == MEM_OK);
    expect("the end is found behind long output", mem_result(res(0, 0, "trying mlock ...locked.\n", "ok\nDone.\n")) == MEM_OK);
    expect("a smaller test than asked is not ok", mem_result(res(0, 0, small, "")) == MEM_NOT_LOCKED);
    expect("unlocked memory is not ok", mem_result(res(0, 0, "Continuing with unlocked memory\nDone.\n", "")) == MEM_NOT_LOCKED);
    expect("a test without its end is not ok", mem_result(res(0, 0, "trying mlock ...locked.\nLoop 1/1:\n", "")) == MEM_FAILED);
    expect("no output is not ok", mem_result(res(0, 0, "", "")) == MEM_FAILED);
    for (int s = 1; s < 126; s++) {
        enum mem_result m = mem_result(res(s, 0, good, ""));
        expect("only 2 to 7 are memory errors", s < 8 && (s & 6) ? m == MEM_ERRORS : m == MEM_FAILED);
    }
    expect("a killed memtester is no memory error", mem_result(res(-1, 0, good, "")) == MEM_FAILED);
    expect("a timeout is not ok", mem_result(res(-1, 1, good, "")) == MEM_TIMEOUT);

    expect("cpu ok", strcmp(cpu_result(res(0, 0, "passed: 1: cpu (1)\n", "")), "ok") == 0);
    expect("cpu: nothing passed", strcmp(cpu_result(res(0, 0, "skipped: 1\n", "")), "not_tested") == 0);
    expect("cpu wrong", strcmp(cpu_result(res(2, 0, "failed: 1\n", "")), "FAILED") == 0);
    expect("cpu crashed", strcmp(cpu_result(res(5, 0, "", "")), "FAILED") == 0);
    expect("cpu: no resources", strcmp(cpu_result(res(3, 0, "", "")), "not_tested") == 0);
    expect("cpu timeout", strcmp(cpu_result(res(-1, 1, "", "")), "not_tested") == 0);

    char slice[512], unit[540];
    snprintf(slice, sizeof(slice), "%s/w.slice", argv[1]);
    snprintf(unit, sizeof(unit), "%s/w.service", slice);
    if (mkdir(slice, 0700) != 0 || mkdir(unit, 0700) != 0) return 2;
    expect("no limit", cgroup_room(argv[1], "/w.slice/w.service") == ~0ULL);
    put(unit, "memory.high", "max\n");
    put(unit, "memory.max", "max\n");
    put(slice, "memory.high", "536870912\n");
    put(slice, "memory.current", "268435456\n");
    put(slice, "memory.stat", "anon 1\nfile 9\nkernel_inactive_file 7\ninactive_file 134217728\n");
    expect("the limit of the parent counts, unused file cache is free", cgroup_room(argv[1], "/w.slice/w.service") == 384 * MIB);
    put(unit, "memory.max", "1048576\n");
    expect("the smallest limit counts", cgroup_room(argv[1], "/w.slice/w.service") == MIB);
    put(slice, "memory.current", "999999999999\n");
    expect("above the limit nothing is left", cgroup_room(argv[1], "/w.slice/w.service") == 0);

    int v = 0;
    expect("numbers", number("16", 16, 192, &v) == 0 && v == 16 && number("193", 16, 192, &v) != 0 &&
           number("-1", 0, 9, &v) != 0 && number("+1", 0, 9, &v) != 0 && number("1x", 0, 9, &v) != 0 &&
           number("", 0, 9, &v) != 0 && number(NULL, 0, 9, &v) != 0 && number("00000000000000000001", 0, 9, &v) != 0);
    return bad;
}
