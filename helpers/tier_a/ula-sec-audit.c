/* ula-sec-audit: security audit of this machine with lynis.
 *
 * lynis runs as the AI's own user, not as root: it reads what this user can
 * read, writes only to /tmp, and skips the tests that need root. Only its
 * report file is evaluated, not its screen output. */
#define _GNU_SOURCE
#include "ula_tool.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TIMEOUT_S 280 /* ulad waits 300 s; lynis takes about a minute */
#define MAX_REPORT (512 * 1024)

/* Not about this machine: the age of lynis, and DNS tests (there is no network here). */
static int is_noise(const char *id) {
    return strcmp(id, "LYNIS") == 0 || strcmp(id, "NETW-2704") == 0 || strcmp(id, "NETW-2705") == 0;
}

static void value(const char *text, const char *key, char *out, size_t sz) {
    const char *p = strstr(text, key);
    snprintf(out, sz, "unknown");
    if (!p) return;
    p += strlen(key);
    snprintf(out, sz, "%.*s", (int)strcspn(p, "\n"), p);
}

/* "\nwarning[]=ID|text|details|solution|". Prints if name is set; returns the count. */
static int findings(const char *text, const char *key, const char *name) {
    int n = 0;
    for (const char *p = text; (p = strstr(p, key)) != NULL;) {
        p += strlen(key);
        char id[32], what[400], more[200] = "";
        if (sscanf(p, "%31[^|\n]|%399[^|\n]|%199[^|\n]", id, what, more) < 2 || is_noise(id)) continue;
        n++;
        if (!name) continue;
        for (char *c = what; *c; c++) if ((unsigned char)*c < 32) *c = '?';
        for (char *c = more; *c; c++) if ((unsigned char)*c < 32) *c = '?';
        printf("%s %s %s", name, id, what);
        if (more[0] && strcmp(more, "-") != 0) printf(" [%s]", more);
        putchar('\n');
    }
    return n;
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc != 1) {
        fprintf(stderr, "Usage: ula-sec-audit\n");
        return ULA_EXIT_USAGE;
    }
    static char bin[256];
    if (ula_tool_find("lynis", bin, sizeof(bin)) != 0) {
        printf("TOOL_MISSING tool=lynis package=lynis\n"
               "NOTE run: ula-pkg-install check -- lynis. If it is available, request the install; otherwise make another plan\n");
        return ULA_EXIT_UNAVAIL;
    }
    char dir[] = "/tmp/ula-audit.XXXXXX", report[64];
    if (!mkdtemp(dir)) {
        printf("UNAVAILABLE: cannot create a directory in /tmp\n");
        return ULA_EXIT_UNAVAIL;
    }
    snprintf(report, sizeof(report), "%s/report", dir);
    char *args[] = { "lynis", "audit", "system", "--quick", "--no-colors", "--skip-plugins",
                     "--logfile", "/dev/null", "--report-file", report, NULL };
    struct ula_landlock_rule rules[] = { { "/", ula_ll_exec_ro_mask(), 0 }, { "/tmp", ula_ll_rw_mask(), 0 } };
    struct ula_tool tool = { .bin = bin, .argv = args, .rules = rules, .n_rules = 2, .hold_fd = -1, .timeout_s = TIMEOUT_S };
    static struct ula_tool_result r;
    static char text[MAX_REPORT];
    int rc = ula_tool_run(&tool, &r);
    size_t n = 0;
    FILE *f = fopen(report, "r");
    if (f) {
        text[0] = '\n'; /* so that every key starts a line */
        n = 1 + fread(text + 1, 1, sizeof(text) - 2, f);
        fclose(f);
    }
    text[n] = '\0';
    unlink(report);
    rmdir(dir);
    if (rc != 0 || r.running || !strstr(text, "\nfinish=true")) {
        printf("AUDIT_FAILED %s\n", r.running ? "lynis was stopped after the time limit" : "lynis did not finish");
        ula_tool_print(&r, "TOOL", 8);
        return ULA_EXIT_ERR;
    }
    char version[32], index[32];
    value(text, "\nlynis_version=", version, sizeof(version));
    value(text, "\nhardening_index=", index, sizeof(index));
    printf("AUDIT tool=lynis version=%s hardening_index=%s/100 warnings=%d suggestions=%d\n", version, index,
           findings(text, "\nwarning[]=", NULL), findings(text, "\nsuggestion[]=", NULL));
    printf("NOTE these are hints of a general checklist, some are wrong for this machine: confirm each one before you change anything. "
           "Tests that need root were skipped\n");
    findings(text, "\nwarning[]=", "WARN");
    findings(text, "\nsuggestion[]=", "HINT");
    return ULA_EXIT_OK;
}
