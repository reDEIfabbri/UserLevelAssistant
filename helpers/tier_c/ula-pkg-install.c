#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_pkg.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-pkg-install update [--dry-run]\n"
        "  ula-pkg-install check -- <pkg1> [<pkg2> ...]\n"
        "  ula-pkg-install install [--dry-run] -- <pkg1> [<pkg2> ...]\n");
}

static int detect_pkg_mgr(void) {
    if (access("/usr/bin/apt-get", X_OK) == 0) return 1; /* apt */
    if (access("/usr/bin/pacman", X_OK) == 0) return 2;  /* pacman */
    return 0;
}

static int apt_lists_empty(void) {
    DIR *d = opendir("/var/lib/apt/lists");
    if (!d) return 1;
    struct dirent *de;
    int count = 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0 ||
            strcmp(de->d_name, "lock") == 0 || strcmp(de->d_name, "partial") == 0 ||
            strcmp(de->d_name, "auxfiles") == 0) {
            continue;
        }
        count++;
        break;
    }
    closedir(d);
    return count == 0;
}

/* Package installs run in two phases. The download phase may use ulad's
 * fetch proxy (http_proxy etc., exported by ula-tierc-broker). The install
 * phase runs the maintainer scripts / install hooks as root, so it runs via
 * ula_exec_offline: no proxy variables and a new, empty network namespace;
 * if that namespace cannot be created, the install is refused. */

static void force_noninteractive_env(void) {
    setenv("DEBIAN_FRONTEND", "noninteractive", 1);
    setenv("APT_LISTCHANGES_FRONTEND", "none", 1);
    setenv("NEEDRESTART_MODE", "a", 1);
}

/* ---- check: could it be installed, from where, how big? ----------------
 * Changes nothing and contacts nobody: it reads the package manager's index.
 * ulad runs it before it asks the operator, so the answer must not depend on
 * what the AI claims. */

#define MAX_PLAN 256

struct plan {
    char name[MAX_PLAN][160]; /* apt: name=version, pacman: repo/name */
    int count, fresh, upgraded, removed;
    char removed_names[512];
    long long download, disk;
};

/* Field after the last "(" of an apt "Inst" line: "VERSION ORIGIN [arch])". */
static void parse_apt_plan(char *text, struct plan *pl) {
    char *save = NULL;
    for (char *l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char name[128], ver[128];
        if (sscanf(l, "Remv %127s", name) == 1) {
            pl->removed++;
            size_t k = strlen(pl->removed_names);
            snprintf(pl->removed_names + k, sizeof(pl->removed_names) - k, " %s", name);
            continue;
        }
        char *open = strstr(l, " (");
        if (sscanf(l, "Inst %127s", name) != 1 || !open || sscanf(open, " (%127s", ver) != 1) continue;
        char *old = strstr(l, " [");
        if (old && old < open) pl->upgraded++;
        else pl->fresh++;
        if (pl->count < MAX_PLAN) snprintf(pl->name[pl->count], sizeof(pl->name[0]), "%.79s=%.79s", name, ver);
        pl->count++;
    }
}

/* Sums the numbers after key at line starts; unit is bytes per number. */
static long long sum_field(const char *text, const char *key, long long unit) {
    long long total = 0;
    size_t n = strlen(key);
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        if (strncmp(p, key, n) == 0) total += strtoll(p + n, NULL, 10) * unit;
    }
    return total;
}

/* pacman -Si: "Download Size   : 461.76 KiB". */
static long long sum_pacman_size(const char *text, const char *key) {
    double total = 0;
    size_t n = strlen(key);
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        double v;
        char u[8];
        if (strncmp(p, key, n) != 0 || sscanf(p + n, " : %lf %7s", &v, u) != 2) continue;
        total += v * (u[0] == 'K' ? 1024.0 : u[0] == 'M' ? 1048576.0 : u[0] == 'G' ? 1073741824.0 : 1.0);
    }
    return (long long)total;
}

/* Value of "key: value" or "key   : value" at a line start, sanitized. */
static int field(const char *text, const char *key, char *out, size_t sz) {
    size_t n = strlen(key), k = 0;
    out[0] = '\0';
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        const char *q = p + strspn(p, " ");
        if (strncmp(q, key, n) != 0) continue;
        q += n;
        q += strspn(q, " ");
        if (*q != ':') continue;
        q++;
        q += strspn(q, " ");
        for (; *q && *q != '\n' && k + 1 < sz; q++) out[k++] = *q == ' ' || *q == '"' || (unsigned char)*q < 32 ? '_' : *q;
        out[k] = '\0';
        return 1;
    }
    return 0;
}

/* apt treats a source marked trusted=yes like a signed one. Appends the
 * addresses of such sources to uris (one per line). */
static void trusted_uris(const char *path, char *uris, size_t sz) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1024], stanza[512] = "";
    int trusted = 0;
    size_t k;
    for (;;) {
        char *got = fgets(line, sizeof(line), f);
        const char *s = got ? line + strspn(line, " \t") : "";
        if (!got || *s == '\n' || *s == '\0') { /* end of a deb822 stanza */
            if (trusted) {
                k = strlen(uris);
                snprintf(uris + k, sz - k, "%s", stanza);
            }
            trusted = 0;
            stanza[0] = '\0';
            if (!got) break;
            continue;
        }
        if (*s == '#') continue;
        int one_line = strncmp(s, "deb", 3) == 0 && strchr(" \t[", s[3]);
        int yes = strcasestr(s, "trusted=yes") != NULL ||
                  (strncasecmp(s, "Trusted:", 8) == 0 && strcasestr(s, "yes") != NULL);
        char *save = NULL;
        char copy[1024];
        snprintf(copy, sizeof(copy), "%s", s);
        for (char *w = strtok_r(copy, " \t\n", &save); w; w = strtok_r(NULL, " \t\n", &save)) {
            if (!strstr(w, ":/")) continue;
            char *dst = one_line ? uris : stanza;
            size_t cap = one_line ? sz : sizeof(stanza);
            if (one_line && !yes) continue;
            k = strlen(dst);
            snprintf(dst + k, cap - k, "%s\n", w);
        }
        if (!one_line && yes) trusted = 1;
    }
    fclose(f);
}

static int names_trusted_uri(const char *policy, char *uris) {
    char *save = NULL;
    for (char *u = strtok_r(uris, "\n", &save); u; u = strtok_r(NULL, "\n", &save)) {
        size_t n = strlen(u);
        while (n > 0 && u[n - 1] == '/') u[--n] = '\0';
        if (n > 0 && strstr(policy, u)) return 1;
    }
    return 0;
}

static double mib(long long b) { return (double)b / 1048576.0; }

static int index_age_days(const char *dir) {
    DIR *d = opendir(dir);
    struct dirent *e;
    time_t newest = 0;
    while (d && (e = readdir(d)) != NULL) {
        struct stat st;
        if (e->d_name[0] == '.' || fstatat(dirfd(d), e->d_name, &st, 0) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0) continue;
        if (st.st_mtime > newest) newest = st.st_mtime;
    }
    if (d) closedir(d);
    return newest == 0 ? -1 : (int)((time(NULL) - newest) / 86400);
}

static char big[1 << 20];

/* Runs argv into big without its error messages: "not found" is an answer
 * here, and check reports it in its own words. */
static int query(char *const argv[]) {
    fflush(stderr);
    int keep = dup(STDERR_FILENO), null = open("/dev/null", O_WRONLY | O_CLOEXEC);
    if (null >= 0) (void)dup2(null, STDERR_FILENO);
    int rc = ula_exec_capture(argv[0], argv, big, sizeof(big), -1);
    if (keep >= 0) (void)dup2(keep, STDERR_FILENO);
    if (keep >= 0) close(keep);
    if (null >= 0) close(null);
    return rc;
}

static int unavailable(const char *pkg) {
    printf("PKG_UNAVAILABLE package=%s\n"
           "NOTE the configured package sources do not have it. Make another plan (other tool, or without it); "
           "do not fetch it from elsewhere\n", pkg);
    return ULA_EXIT_ERR;
}

/* ---- Arch: no partial upgrades ------------------------------------------
 * A package from a newer index can need newer libraries than the installed
 * ones, and pacman does not notice. So the system's index only moves when
 * nothing is outdated, and nothing is installed while upgrades are pending. */

#define PACMAN_PRIVATE_DB "/var/cache/ula/pacman-db"

/* Counts the lines of "pacman -Qu". Packages the operator holds back
 * ("[ignored]") do not count. */
static int count_outdated(const char *text) {
    int n = 0;
    for (const char *l = text; *l; ) {
        size_t len = strcspn(l, "\n");
        if (memmem(l, len, " -> ", 4) && !memmem(l, len, " [", 2)) n++;
        l += len + (l[len] == '\n');
    }
    return n;
}

static int pacman_outdated(const char *dbpath) {
    setenv("LC_ALL", "C", 1);
    char *a[] = { "/usr/bin/pacman", "-Qu", "--dbpath", (char *)dbpath, NULL };
    /* Exit 1 without output: nothing is outdated. */
    return query(a) == 0 ? count_outdated(big) : 0;
}

static int refuse_partial_upgrade(int outdated, const char *effect) {
    printf("PKG_BLOCKED %d installed packages are outdated, and Arch does not support partial upgrades. %s\n"
           "NOTE only the operator can upgrade the system: sudo pacman -Syu. Ask for it, or make another plan\n", outdated, effect);
    return ULA_EXIT_ERR;
}

/* Fetches the index into a private folder first (as checkupdates does), and
 * into the system's only if that leaves nothing outdated. */
static int update_pacman(void) {
    if ((mkdir(PACMAN_PRIVATE_DB, 0755) != 0 && errno != EEXIST) || chmod(PACMAN_PRIVATE_DB, 0755) != 0 ||
        (symlink("/var/lib/pacman/local", PACMAN_PRIVATE_DB "/local") != 0 && errno != EEXIST)) {
        perror(PACMAN_PRIVATE_DB);
        return ULA_EXIT_ERR;
    }
    char *a[] = { "/usr/bin/pacman", "-Sy", "--noconfirm", "--dbpath", PACMAN_PRIVATE_DB, "--logfile", "/dev/null", NULL };
    int rc = ula_exec_status(a[0], a);
    if (rc == 0) {
        int outdated = pacman_outdated(PACMAN_PRIVATE_DB);
        if (outdated > 0) return refuse_partial_upgrade(outdated, "The package index was left as it is.");
        char *s[] = { "/usr/bin/pacman", "-Sy", "--noconfirm", NULL };
        rc = ula_exec_status(s[0], s);
    }
    if (rc != 0) {
        fprintf(stderr, "package index update failed rc=%d\n", rc);
        return ULA_EXIT_ERR;
    }
    printf("PKG_OK action=update manager=pacman dry_run=false\n");
    return ULA_EXIT_OK;
}

static int check_packages(const char *const *pkgs, int n) {
    setenv("LC_ALL", "C", 1);
    int mgr = detect_pkg_mgr();
    if (mgr == 0) {
        fprintf(stderr, "UNAVAILABLE: no supported package manager\n");
        return ULA_EXIT_UNAVAIL;
    }
    int age = index_age_days(mgr == 1 ? "/var/lib/apt/lists" : "/var/lib/pacman/sync");
    if ((mgr == 1 && apt_lists_empty()) || age < 0) {
        fprintf(stderr, "UNAVAILABLE: no package index yet: run ula-pkg-install update first\n");
        return ULA_EXIT_UNAVAIL;
    }
    static struct plan pl;
    char *args[MAX_PLAN + 8];
    int k = 0;

    /* 1. Does every package exist, and in which version and source? */
    for (int i = 0; i < n; i++) {
        char ver[128], src[128], have[128];
        if (mgr == 1) {
            char *a[] = { "/usr/bin/apt-cache", "policy", (char *)pkgs[i], NULL };
            if (query(a) != 0 || !field(big, "Candidate", ver, sizeof(ver)) ||
                strcmp(ver, "(none)") == 0) return unavailable(pkgs[i]);
            (void)field(big, "Installed", have, sizeof(have));
            printf("PKG_CHECK manager=apt package=%s version=%s installed=%s\n", pkgs[i], ver, strcmp(have, "(none)") == 0 ? "no" : have);
        } else {
            char *a[] = { "/usr/bin/pacman", "-Si", "--", (char *)pkgs[i], NULL };
            if (query(a) != 0 || !field(big, "Version", ver, sizeof(ver))) return unavailable(pkgs[i]);
            (void)field(big, "Repository", src, sizeof(src));
            char *q[] = { "/usr/bin/pacman", "-Q", "--", (char *)pkgs[i], NULL };
            int there = query(q) == 0;
            printf("PKG_CHECK manager=pacman package=%s version=%s source=%s installed=%s\n", pkgs[i], ver, src, there ? "yes" : "no");
        }
    }
    if (mgr == 2) {
        int outdated = pacman_outdated("/var/lib/pacman");
        if (outdated > 0) return refuse_partial_upgrade(outdated, "Nothing can be installed until then.");
    }
    fflush(stdout);

    /* 2. What would change? */
    if (mgr == 1) {
        args[k++] = "/usr/bin/apt-get"; args[k++] = "-s"; args[k++] = "install"; args[k++] = "--";
    } else {
        args[k++] = "/usr/bin/pacman"; args[k++] = "-Sp"; args[k++] = "--needed"; args[k++] = "--print-format"; args[k++] = "%r/%n"; args[k++] = "--";
    }
    for (int i = 0; i < n; i++) args[k++] = (char *)pkgs[i];
    args[k] = NULL;
    if (query(args) != 0) {
        printf("PKG_BLOCKED it cannot be installed here (conflicting or missing dependencies). Make another plan\n");
        return ULA_EXIT_ERR;
    }
    if (ula_pkg_plan_removes_essential(big)) {
        fprintf(stderr, "SECURITY_DENY: this would remove an essential base package\n");
        return ULA_EXIT_POLICY;
    }
    if (mgr == 1) {
        parse_apt_plan(big, &pl);
    } else {
        char *save = NULL;
        for (char *l = strtok_r(big, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
            if (!strchr(l, '/')) continue;
            if (pl.count < MAX_PLAN) snprintf(pl.name[pl.count], sizeof(pl.name[0]), "%.159s", l);
            pl.count++;
            pl.fresh++;
        }
    }
    if (pl.count > MAX_PLAN) {
        printf("PKG_BLOCKED more than %d packages would change; that is a system upgrade, not one tool\n", MAX_PLAN);
        return ULA_EXIT_ERR;
    }
    if (pl.count == 0) {
        printf("PKG_PLAN nothing to do: already installed\n");
        return ULA_EXIT_OK;
    }

    /* 3. Is every source signed? */
    int unsigned_source = 0;
    if (mgr == 1) {
        static char uris[8192];
        trusted_uris("/etc/apt/sources.list", uris, sizeof(uris));
        DIR *d = opendir("/etc/apt/sources.list.d");
        struct dirent *e;
        while (d && (e = readdir(d)) != NULL) {
            char path[512];
            if (e->d_name[0] == '.') continue;
            snprintf(path, sizeof(path), "/etc/apt/sources.list.d/%.255s", e->d_name);
            trusted_uris(path, uris, sizeof(uris));
        }
        if (d) closedir(d);
        k = 0;
        args[k++] = "/usr/bin/apt-cache"; args[k++] = "policy"; args[k++] = "--";
        static char bare[MAX_PLAN][160];
        for (int i = 0; i < pl.count; i++) {
            snprintf(bare[i], sizeof(bare[i]), "%s", pl.name[i]);
            bare[i][strcspn(bare[i], "=")] = '\0';
            args[k++] = bare[i];
        }
        args[k] = NULL;
        if (query(args) != 0) return ULA_EXIT_ERR;
        unsigned_source = names_trusted_uri(big, uris);
    }
    k = 0;
    if (mgr == 1) {
        args[k++] = "/usr/bin/apt-cache"; args[k++] = "show"; args[k++] = "--";
    } else {
        args[k++] = "/usr/bin/pacman"; args[k++] = "-Si"; args[k++] = "--";
    }
    for (int i = 0; i < pl.count; i++) args[k++] = pl.name[i];
    args[k] = NULL;
    if (query(args) != 0) return ULA_EXIT_ERR;
    if (mgr == 1) {
        pl.download = sum_field(big, "Size: ", 1);
        pl.disk = sum_field(big, "Installed-Size: ", 1024);
    } else {
        pl.download = sum_pacman_size(big, "Download Size");
        pl.disk = sum_pacman_size(big, "Installed Size");
        for (const char *p = big; (p = strstr(p, "\nValidated By")) != NULL; p++) {
            const char *end = strchr(p + 1, '\n'), *sig = strstr(p, "Signature");
            if (!sig || (end && sig > end)) unsigned_source = 1;
        }
    }
    if (unsigned_source) {
        fprintf(stderr, "SECURITY_DENY: a package comes from a source without a verified signature. Make another plan\n");
        return ULA_EXIT_POLICY;
    }

    /* 4. Is there room? The download stays in the cache. */
    struct statvfs fs;
    long long avail = statvfs("/usr", &fs) == 0 ? (long long)fs.f_bavail * (long long)fs.f_frsize : 0;
    printf("PKG_PLAN new=%d upgraded=%d removed=%d download=%.1fMiB disk=%.1fMiB free=%.0fMiB signed=yes index_age_days=%d\n",
           pl.fresh, pl.upgraded, pl.removed, mib(pl.download), mib(pl.disk), mib(avail), age);
    printf("PKG_ALL");
    for (int i = 0; i < pl.count && i < 40; i++) printf(" %s", pl.name[i]);
    if (pl.count > 40) printf(" and %d more", pl.count - 40);
    putchar('\n');
    if (pl.removed) printf("WARN this removes:%s\n", pl.removed_names);
    if (age > 14) printf("WARN the package index is %d days old\n", age);
    if (pl.download + pl.disk > avail) {
        printf("PKG_NO_SPACE it needs up to %.0f MiB and %.0f MiB are free. Make another plan\n", mib(pl.download + pl.disk), mib(avail));
        return ULA_EXIT_ERR;
    }
    if (avail - pl.download - pl.disk < 1073741824LL) printf("WARN less than 1 GiB would stay free on /usr\n");
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 2) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *sub = argv[1];
    int dry_run = 0;
    int sep_idx = -1;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            sep_idx = i;
            break;
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            dry_run = 1;
        } else {
            return ULA_EXIT_USAGE;
        }
    }

    if (strcmp(sub, "update") == 0) {
        if (dry_run || geteuid() != 0) {
            printf("PKG_OK action=update dry_run=true\n");
            return ULA_EXIT_OK;
        }
        int mgr = detect_pkg_mgr();
        if (mgr == 0) return ULA_EXIT_UNAVAIL;
        force_noninteractive_env();

        if (mgr == 2) {
            int urc = update_pacman();
            return fflush(stdout) == 0 ? urc : ULA_EXIT_ERR;
        }

        /* Error-Mode=any: apt otherwise exits 0 when index downloads fail
         * (e.g. refused by the fetch proxy); older apt ignores the option. */
        char *uargs[] = { "/usr/bin/apt-get", "update", "-q", "-o", "APT::Update::Error-Mode=any", NULL };
        int rc = ula_exec_status("/usr/bin/apt-get", uargs);
        if (rc != 0) {
            fprintf(stderr, "package index update failed rc=%d\n", rc);
            return ULA_EXIT_ERR;
        }
        printf("PKG_OK action=update manager=apt dry_run=false\n");
        return ULA_EXIT_OK;
    }

    int check_only = strcmp(sub, "check") == 0;
    if ((!check_only && strcmp(sub, "install") != 0) || sep_idx < 0 || sep_idx + 1 >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *pkgs[64];
    int pkg_count = 0;
    /* Refuse, never cut off: every argument must have been checked. */
    if (argc - sep_idx - 1 > (int)(sizeof(pkgs) / sizeof(pkgs[0]))) {
        fprintf(stderr, "At most %zu packages at once\n", sizeof(pkgs) / sizeof(pkgs[0]));
        return ULA_EXIT_USAGE;
    }
    for (int i = sep_idx + 1; i < argc; i++) {
        if (argv[i][0] == '-' || strstr(argv[i], "Pre-Invoke") != NULL ||
            strstr(argv[i], ".deb") != NULL || strstr(argv[i], ".pkg.tar") != NULL ||
            ula_has_path_traversal(argv[i]) || ula_has_shell_metachars(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: illegal package argument '%s' blocked\n", argv[i]);
            return ULA_EXIT_POLICY;
        }
        if (!ula_validate_pkg_name(argv[i])) {
            fprintf(stderr, "Invalid package name '%s'\n", argv[i]);
            return ULA_EXIT_USAGE;
        }
        pkgs[pkg_count++] = argv[i];
    }

    if (check_only) {
        int crc = check_packages(pkgs, pkg_count);
        return fflush(stdout) == 0 ? crc : ULA_EXIT_ERR;
    }

    /* Respect mock dry-run plans first across both unprivileged and root test environments */
    const char *mock_plan = getenv("ULA_MOCK_DRYRUN_OUTPUT");
    if (mock_plan && ula_pkg_plan_removes_essential(mock_plan)) {
        fprintf(stderr, "SECURITY_DENY: dry-run detected removal of essential base package; aborting\n");
        return ULA_EXIT_POLICY;
    }
    if (geteuid() != 0 || mock_plan != NULL) {
        printf("PKG_OK action=install count=%d dry_run_guard=passed\n", pkg_count);
        return ULA_EXIT_OK;
    }

    int mgr = detect_pkg_mgr();
    if (mgr == 0) return ULA_EXIT_UNAVAIL;
    force_noninteractive_env();

    if (mgr == 1) {
        /* Refresh missing apt indexes (e.g. fresh container after apt list cleanup) */
        if (apt_lists_empty()) {
            /* Error-Mode=any: apt otherwise exits 0 when index downloads fail
             * (e.g. refused by the fetch proxy); older apt ignores the option. */
            char *uargs[] = { "/usr/bin/apt-get", "update", "-q", "-o", "APT::Update::Error-Mode=any", NULL };
            if (ula_exec_status("/usr/bin/apt-get", uargs) != 0) {
                fprintf(stderr, "apt-get update failed while refreshing empty package lists\n");
                return ULA_EXIT_ERR;
            }
        }

        /* Mandatory apt-get -s dry-run cascade inspection */
        char *dry_args[72];
        int dk = 0;
        dry_args[dk++] = "/usr/bin/apt-get";
        dry_args[dk++] = "-s";
        dry_args[dk++] = "install";
        for (int i = 0; i < pkg_count; i++) dry_args[dk++] = (char *)pkgs[i];
        dry_args[dk] = NULL;

        char plan_buf[32768];
        int drc = ula_exec_capture("/usr/bin/apt-get", dry_args, plan_buf, sizeof(plan_buf), -1);
        if (ula_pkg_plan_removes_essential(plan_buf)) {
            fprintf(stderr, "SECURITY_DENY: apt-get dry-run attempted removal of essential base package\n");
            return ULA_EXIT_POLICY;
        }
        if (drc != 0) return ULA_EXIT_ERR;
        if (dry_run) {
            printf("PKG_OK manager=apt dry_run=true count=%d\n", pkg_count);
            return ULA_EXIT_OK;
        }

        /* Phase 1: download the .debs (through the fetch proxy). */
        char *dl_args[76];
        int dlk = 0;
        dl_args[dlk++] = "/usr/bin/apt-get";
        dl_args[dlk++] = "install";
        dl_args[dlk++] = "-y";
        dl_args[dlk++] = "--download-only";
        /* Never accept an unsigned source, whatever apt.conf says. */
        dl_args[dlk++] = "-o";
        dl_args[dlk++] = "APT::Get::AllowUnauthenticated=false";
        for (int i = 0; i < pkg_count; i++) dl_args[dlk++] = (char *)pkgs[i];
        dl_args[dlk] = NULL;
        if (ula_exec_status("/usr/bin/apt-get", dl_args) != 0) {
            fprintf(stderr, "package download failed\n");
            return ULA_EXIT_ERR;
        }

        /* Phase 2: install from the cache only, offline (scriptlets run here). */
        char *inst_args[80];
        int ik = 0;
        inst_args[ik++] = "/usr/bin/apt-get";
        inst_args[ik++] = "install";
        inst_args[ik++] = "-y";
        inst_args[ik++] = "--no-download";
        inst_args[ik++] = "-o";
        inst_args[ik++] = "Dpkg::Options::=--force-confdef";
        inst_args[ik++] = "-o";
        inst_args[ik++] = "Dpkg::Options::=--force-confold";
        for (int i = 0; i < pkg_count; i++) inst_args[ik++] = (char *)pkgs[i];
        inst_args[ik] = NULL;

        int irc = ula_exec_offline("/usr/bin/apt-get", inst_args);
        if (irc == 126) return ULA_EXIT_UNAVAIL;
        if (irc != 0) {
            return ULA_EXIT_ERR;
        }
        printf("PKG_OK manager=apt installed_count=%d scripts_network=none\n", pkg_count);
        return ULA_EXIT_OK;
    }

    int outdated = pacman_outdated("/var/lib/pacman");
    if (outdated > 0) {
        int orc = refuse_partial_upgrade(outdated, "Nothing was installed.");
        return fflush(stdout) == 0 ? orc : ULA_EXIT_ERR;
    }

    /* Mandatory pacman -Sp dry-run resolution & cascade check prior to -S */
    char *pdry_args[76];
    int pdk = 0;
    pdry_args[pdk++] = "/usr/bin/pacman";
    pdry_args[pdk++] = "-Sp";
    pdry_args[pdk++] = "--print-format";
    pdry_args[pdk++] = "%n %v";
    for (int i = 0; i < pkg_count; i++) pdry_args[pdk++] = (char *)pkgs[i];
    pdry_args[pdk] = NULL;

    char pplan_buf[32768];
    int pdrc = ula_exec_capture("/usr/bin/pacman", pdry_args, pplan_buf, sizeof(pplan_buf), -1);
    if (ula_pkg_plan_removes_essential(pplan_buf)) {
        fprintf(stderr, "SECURITY_DENY: pacman dry-run attempted removal of essential base package\n");
        return ULA_EXIT_POLICY;
    }
    if (pdrc != 0) return ULA_EXIT_ERR;
    if (dry_run) {
        printf("PKG_OK manager=pacman dry_run=true count=%d\n", pkg_count);
        return ULA_EXIT_OK;
    }

    /* Phase 1: download into the package cache (through the fetch proxy). */
    char *pdl_args[76];
    int pdlk = 0;
    pdl_args[pdlk++] = "/usr/bin/pacman";
    pdl_args[pdlk++] = "-Sw";
    pdl_args[pdlk++] = "--noconfirm";
    pdl_args[pdlk++] = "--needed";
    for (int i = 0; i < pkg_count; i++) pdl_args[pdlk++] = (char *)pkgs[i];
    pdl_args[pdlk] = NULL;
    if (ula_exec_status("/usr/bin/pacman", pdl_args) != 0) {
        fprintf(stderr, "package download failed. If the mirrors no longer have this version: run ula-pkg-install update\n");
        return ULA_EXIT_ERR;
    }

    /* Phase 2: install offline from the cache (install scripts and hooks run
     * here); a missing package fails instead of being fetched. */
    char *pinst_args[76];
    int pik = 0;
    pinst_args[pik++] = "/usr/bin/pacman";
    pinst_args[pik++] = "-S";
    pinst_args[pik++] = "--noconfirm";
    pinst_args[pik++] = "--needed";
    for (int i = 0; i < pkg_count; i++) pinst_args[pik++] = (char *)pkgs[i];
    pinst_args[pik] = NULL;

    int pirc = ula_exec_offline("/usr/bin/pacman", pinst_args);
    if (pirc == 126) return ULA_EXIT_UNAVAIL;
    if (pirc != 0) {
        return ULA_EXIT_ERR;
    }
    printf("PKG_OK manager=pacman installed_count=%d scripts_network=none\n", pkg_count);
    return ULA_EXIT_OK;
}
