/* ula-pkg-verify: compare installed files with the package database.
 *
 * dpkg --verify / pacman -Qkk run as the AI's own user, without privileges and
 * without write access anywhere (ula_tool.c). Files only root can read cannot
 * be compared; they are counted, not reported as damaged. */
#define _GNU_SOURCE
#include "ula_tool.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define TIMEOUT_S 580 /* ulad waits 600 s; a full run took 3 s to 3.5 minutes */
#define MAX_PKGS 20
#define MAX_LISTED 30 /* of each kind, so that many of one do not hide another */

enum kind { CHANGED, MISSING, CONFIG, ACCESS, UNREADABLE, KINDS };
static const char *const kind_name[KINDS] = { "CHANGED", "MISSING", "CONFIG", "ACCESS", "UNREADABLE" };

static char text[2 * ULA_TOOL_KEEP + 1];
static struct { const char *path; int len; } found[KINDS][MAX_LISTED];
static int count[KINDS];

static void add(enum kind k, const char *path, int len) {
    if (count[k] < MAX_LISTED) {
        found[k][count[k]].path = path;
        found[k][count[k]].len = len;
    }
    count[k]++;
}

static int has(const char *s, const char *e, const char *what) {
    return memmem(s, (size_t)(e - s), what, strlen(what)) != NULL;
}

/* "??5?????? c /etc/x" or "missing   c /etc/x (reason)"; '5' = other content,
 * all '?' = not checked, c = configuration file. */
static void dpkg_line(const char *s, const char *e) {
    const char *path = memchr(s, '/', (size_t)(e - s));
    if (!path || path - s < 10) return;
    int config = has(s + 9, path, " c "), missing = strncmp(s, "missing  ", 9) == 0;
    if (!missing && (strspn(s, "?.SM5DLUGTPC") != 9 || s[9] != ' ')) return; /* a message of dpkg itself */
    if (has(path, e, "(Permission denied)") || (!missing && !has(s, s + 9, "5"))) add(UNREADABLE, path, (int)(e - path));
    else if (missing) add(MISSING, path, (int)(e - path));
    else add(config ? CONFIG : CHANGED, path, (int)(e - path));
}

/* "warning: pkg: /path (reason)", "backup file: pkg: /path (reason)". A file
 * can have several lines; `last` keeps it from being counted twice. */
static void pacman_line(const char *s, const char *e) {
    static const char *last;
    static int last_len, last_done;
    const char *path = memmem(s, (size_t)(e - s), ": /", 3), *why = memrchr(s, '(', (size_t)(e - s));
    if (!path || !why || why < path) return;
    path += 2;
    int len = (int)(why - path) - 1, config = strncmp(s, "backup file:", 12) == 0;
    if (len <= 0) return;
    if (!last || len != last_len || memcmp(path, last, (size_t)len) != 0) last_done = 0;
    last = path;
    last_len = len;
    if (last_done) return;
    enum kind k;
    if (has(why, e, "No such file")) k = MISSING;
    else if (has(why, e, "Permission denied") || has(why, e, "failed to calculate")) k = UNREADABLE;
    else if (has(why, e, "checksum mismatch") || has(why, e, "Size mismatch") || has(why, e, "Symlink")) k = config ? CONFIG : CHANGED;
    else if (has(why, e, "Permissions") || has(why, e, "UID") || has(why, e, "GID")) k = ACCESS;
    else return; /* modification time only */
    last_done = 1;
    add(k, path, len);
}

/* The tool alone proves nothing: Arch also packages dpkg, with an empty
 * database, and every check against that would pass. */
static int dpkg_has_packages(void) {
    struct stat st;
    return stat("/var/lib/dpkg/status", &st) == 0 && st.st_size > 0;
}

static int pacman_has_packages(void) {
    DIR *d = opendir("/var/lib/pacman/local");
    int n = 0;
    for (struct dirent *e; d && n < 4 && (e = readdir(d)) != NULL;) n++;
    if (d) closedir(d);
    return n == 4; /* ".", "..", ALPM_DB_VERSION and a package */
}

int main(int argc, char **argv) {
    int all = argc == 2 && strcmp(argv[1], "--all") == 0;
    if (argc < 2 || argc > MAX_PKGS + 1) {
        fprintf(stderr, "Usage: ula-pkg-verify --all | <package> [<package> ...]\n");
        return ULA_EXIT_USAGE;
    }
    char *args[MAX_PKGS + 3];
    int n = 0;
    static char bin[256];
    int dpkg = dpkg_has_packages();
    if ((!dpkg && !pacman_has_packages()) || ula_tool_find(dpkg ? "dpkg" : "pacman", bin, sizeof(bin)) != 0) {
        printf("UNAVAILABLE: no dpkg or pacman package database on this system\n");
        return ULA_EXIT_UNAVAIL;
    }
    args[n++] = dpkg ? "dpkg" : "pacman";
    args[n++] = dpkg ? "--verify" : "-Qkk";
    for (int i = 1; !all && i < argc; i++) {
        if (argv[i][0] == '-' || !ula_validate_pkg_name(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: illegal package name\n");
            return ULA_EXIT_POLICY;
        }
        args[n++] = argv[i];
    }
    args[n] = NULL;

    /* Nothing beyond what this user can read anyway, and no write access. */
    struct ula_landlock_rule rule = { "/", ula_ll_exec_ro_mask(), 0 };
    struct ula_tool tool = { .bin = bin, .argv = args, .rules = &rule, .n_rules = 1, .hold_fd = -1, .timeout_s = TIMEOUT_S };
    static struct ula_tool_result r;
    if (ula_tool_run(&tool, &r) != 0 || r.running || r.status < 0 || r.status > 1) {
        printf("VERIFY_FAILED %s\n", r.running ? "stopped after the time limit; name single packages instead" : "the package manager did not finish");
        ula_tool_print(&r, "TOOL", 5);
        return ULA_EXIT_ERR;
    }
    snprintf(text, sizeof(text), "%s%s", r.head, r.tail);
    if (r.status == 1 && (strstr(text, "is not installed") || strstr(text, "was not found"))) {
        printf("VERIFY_FAILED a named package is not installed\n");
        ula_tool_print(&r, "TOOL", 5);
        return ULA_EXIT_ERR;
    }
    for (const char *s = text; *s;) {
        const char *e = strchrnul(s, '\n');
        if (dpkg) dpkg_line(s, e);
        else pacman_line(s, e);
        s = *e ? e + 1 : e;
    }
    int cut = r.total > strlen(text);
    printf("VERIFY manager=%s changed=%d missing=%d config_changed=%d access_changed=%d unreadable=%d%s\n", args[0], count[CHANGED],
           count[MISSING], count[CONFIG], count[ACCESS], count[UNREADABLE], cut ? " (more: the output was too long)" : "");
    for (int k = 0; k < UNREADABLE; k++) {
        for (int i = 0; i < count[k] && i < MAX_LISTED; i++) {
            printf("%s ", kind_name[k]);
            for (int j = 0; j < found[k][i].len && j < 300; j++) {
                unsigned char c = (unsigned char)found[k][i].path[j];
                putchar(c >= 32 && c != 127 ? c : '?');
            }
            putchar('\n');
        }
        if (count[k] > MAX_LISTED) printf("%s ... and %d more; name single packages\n", kind_name[k], count[k] - MAX_LISTED);
    }
    if (count[CHANGED] || count[MISSING]) {
        printf("NOTE changed or missing program files: a disk error, a manual change or an intrusion. Check the disk before a reinstall\n");
    }
    if (count[CONFIG]) printf("NOTE changed configuration files are normal\n");
    printf("NOTE this finds damage, not a careful intruder: root can change the checksums too%s\n",
           count[UNREADABLE] ? ". Unreadable files (root only) were not compared" : "");
    return ULA_EXIT_OK;
}
