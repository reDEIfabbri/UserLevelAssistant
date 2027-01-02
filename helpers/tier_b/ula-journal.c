#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_LINES 200
#define MAX_TEXT 1000          /* characters of one message */
#define MAX_SCANNED 100000
#define MAX_SECONDS 10

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-journal (--unit <unit> | --kernel) [--boot 0|-1] [--since \"YYYY-MM-DD HH:MM\"|-<N>min|-<N>h]\n"
                    "                   [--priority emerg|alert|crit|err|warning|notice|info|debug] [--lines <1..200>]\n"
                    "       ula-journal (--unit <unit> | --kernel) --input-file <path> [--lines <1..200>]\n");
}

/* Never answered: logins, and what people run in their sessions. */
static int is_denied_unit_or_facility(const char *u) {
    if (!u || u[0] == '\0') return 1;
    size_t n = strlen(u);
    if (strncmp(u, "user@", 5) == 0 || strncmp(u, "user-", 5) == 0 || strncmp(u, "session-", 8) == 0 ||
        (n > 6 && strcmp(u + n - 6, ".scope") == 0) || (n > 6 && strcmp(u + n - 6, ".slice") == 0)) {
        return 1;
    }
    if (strcasecmp(u, "sudo") == 0 || strcasecmp(u, "su") == 0 ||
        strcasecmp(u, "login") == 0 || strcasecmp(u, "passwd") == 0 ||
        strcasecmp(u, "chpasswd") == 0 || strcasecmp(u, "auth") == 0 ||
        strcasecmp(u, "authpriv") == 0 || strcasecmp(u, "shadow") == 0) {
        return 1;
    }
    return 0;
}

static int line_contains_auth_or_secret(const char *line) {
    return strstr(line, "sshd[") != NULL ||
           strstr(line, "sudo:") != NULL ||
           strstr(line, "polkitd[") != NULL ||
           strstr(line, "authpriv") != NULL ||
           strstr(line, "ulad[") != NULL ||
           strstr(line, "pam_unix") != NULL;
}

/* Prints the LAST max_lines matching lines (newest), scrubbed. Returns the
 * number printed, or -1 if the file cannot be opened. */
static int read_filtered_file(const char *path, const char *unit, int kernel, int max_lines) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    static char ring[200][1024];
    char buf[1024];
    long total = 0;
    while (fgets(buf, sizeof(buf), f)) {
        if (line_contains_auth_or_secret(buf)) continue;
        if (unit && strstr(buf, unit) == NULL) continue;
        if (kernel && strstr(buf, "kernel:") == NULL) continue;
        ula_scrub_kptr_line(buf, ring[total % max_lines], sizeof(ring[0]));
        total++;
    }
    fclose(f);
    long first = total > max_lines ? total - max_lines : 0;
    for (long k = first; k < total; k++) fputs(ring[k % max_lines], stdout);
    return (int)(total - first);
}

/* --- systemd journal ------------------------------------------------------ */

typedef struct sd_journal sd_journal;
static struct {
    int (*open)(sd_journal **, int);
    void (*close)(sd_journal *);
    int (*add_match)(sd_journal *, const void *, size_t);
    int (*add_or)(sd_journal *);
    int (*add_and)(sd_journal *);
    void (*flush)(sd_journal *);
    int (*seek_head)(sd_journal *);
    int (*seek_tail)(sd_journal *);
    int (*next)(sd_journal *);
    int (*previous)(sd_journal *);
    int (*get_data)(sd_journal *, const char *, const void **, size_t *);
    int (*get_time)(sd_journal *, uint64_t *);
    int (*has_runtime)(sd_journal *);
    int (*has_persistent)(sd_journal *);
} sd;

/* Before the sandbox. libsystemd loads a decompressor only when it meets a
 * long message, and Landlock would refuse the file then: load them now. */
static int load_libsystemd(void) {
    void *h = dlopen("libsystemd.so.0", RTLD_NOW);
    if (!h) return -1;
    (void)dlopen("libzstd.so.1", RTLD_NOW);
    (void)dlopen("liblz4.so.1", RTLD_NOW);
    (void)dlopen("liblzma.so.5", RTLD_NOW);
    const struct { const char *name; void *to; } syms[] = {
        { "sd_journal_open", &sd.open }, { "sd_journal_close", &sd.close },
        { "sd_journal_add_match", &sd.add_match }, { "sd_journal_add_disjunction", &sd.add_or },
        { "sd_journal_add_conjunction", &sd.add_and }, { "sd_journal_flush_matches", &sd.flush },
        { "sd_journal_seek_head", &sd.seek_head }, { "sd_journal_seek_tail", &sd.seek_tail },
        { "sd_journal_next", &sd.next }, { "sd_journal_previous", &sd.previous },
        { "sd_journal_get_data", &sd.get_data }, { "sd_journal_get_realtime_usec", &sd.get_time },
        { "sd_journal_has_runtime_files", &sd.has_runtime }, { "sd_journal_has_persistent_files", &sd.has_persistent },
    };
    for (size_t i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
        void *p = dlsym(h, syms[i].name);
        if (!p) return -1;
        memcpy(syms[i].to, &p, sizeof(p));
    }
    return 0;
}

/* One field of the current entry. 1: found, 0: not there, -1: unreadable. */
static int field(sd_journal *j, const char *name, char *out, size_t out_sz) {
    const void *data;
    size_t len;
    out[0] = '\0';
    int rc = sd.get_data(j, name, &data, &len);
    if (rc == -ENOENT) return 0;
    if (rc < 0) return -1;
    size_t skip = strlen(name) + 1;
    if (len < skip) return 0;
    len -= skip;
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out, (const char *)data + skip, len);
    out[len] = '\0';
    return 1;
}

static int match(sd_journal *j, const char *name, const char *value) {
    char m[400];
    int n = snprintf(m, sizeof(m), "%s=%s", name, value);
    return n > 0 && (size_t)n < sizeof(m) ? sd.add_match(j, m, (size_t)n) : -1;
}

/* Whether the entry must stay hidden. Only fields that journald sets itself
 * (_COMM, _UID) and the facility count; the caller sees how many were hidden. */
static int is_private_entry(sd_journal *j, const char *message) {
    static const char *const programs[] = {
        "sshd", "sshd-session", "sshd-auth", "sudo", "su", "polkitd", "login", "passwd", "chpasswd",
        "unix_chkpwd", "systemd-logind", "ulad", NULL
    };
    char v[64];
    int rc = field(j, "SYSLOG_FACILITY", v, sizeof(v));
    if (rc < 0 || (rc > 0 && (strcmp(v, "4") == 0 || strcmp(v, "10") == 0))) return 1;
    rc = field(j, "_COMM", v, sizeof(v));
    if (rc < 0) return 1;
    for (size_t i = 0; programs[i]; i++) {
        if (strcmp(v, programs[i]) == 0) return 1;
    }
    rc = field(j, "_UID", v, sizeof(v));
    if (rc < 0) return 1;
    if (rc > 0) {
        /* System users, systemd's dynamic users and nobody are services. */
        char *end;
        unsigned long uid = strtoul(v, &end, 10);
        if (*end != '\0' || (uid >= 1000 && !(uid >= 61184 && uid <= 65534) && uid != getuid())) return 1;
    }
    /* Without auditd, logins are kernel messages too. */
    return strncmp(message, "audit:", 6) == 0 || strstr(message, "pam_unix") != NULL;
}

/* One line, without control characters. */
static void one_line(char *s) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c == 0x7f) *s = ' ';
        /* C1 controls in UTF-8: a terminal may act on them. */
        else if (c == 0xc2 && (unsigned char)s[1] >= 0x80 && (unsigned char)s[1] < 0xa0) s[0] = s[1] = ' ';
    }
}

struct query {
    const char *unit;      /* with its suffix, or NULL: the kernel */
    int protected_unit;    /* only what systemd says about it */
    int boot;              /* 0, -1, or 1: any */
    int priority;          /* this level and more severe */
    uint64_t since;        /* microseconds, 0: no limit */
    int lines;
};

static const char *const priorities[] = { "emerg", "alert", "crit", "err", "warning", "notice", "info", "debug" };

static int add_matches(sd_journal *j, const struct query *q, const char *boot_id) {
    sd.flush(j);
    if (boot_id && (match(j, "_BOOT_ID", boot_id) < 0 || sd.add_and(j) < 0)) return -1;
    if (!q->unit) return match(j, "_TRANSPORT", "kernel");
    /* Any program can write UNIT=; only systemd has _PID=1. */
    if (match(j, "UNIT", q->unit) < 0 || match(j, "_PID", "1") < 0) return -1;
    if (q->protected_unit) return 0;
    if (sd.add_or(j) < 0 || match(j, "_SYSTEMD_UNIT", q->unit) < 0) return -1;
    return sd.add_or(j) < 0 || match(j, "COREDUMP_UNIT", q->unit) < 0 || match(j, "_COMM", "systemd-coredum") < 0 ? -1 : 0;
}

/* The boot before the current one. 1: found, 0: there is none. */
static int previous_boot(sd_journal *j, const char *current, char *out, size_t out_sz) {
    sd.flush(j);
    if (match(j, "_BOOT_ID", current) < 0 || sd.seek_head(j) < 0 || sd.next(j) <= 0) return 0;
    sd.flush(j);
    for (int i = 0; i < 1000 && sd.previous(j) > 0; i++) {
        if (field(j, "_BOOT_ID", out, out_sz) > 0 && strcmp(out, current) != 0) return 1;
    }
    return 0;
}

/* Returns an exit code, or -1 if there is no journal that can be read. */
static int read_journal(const struct query *q, const char *boot_id) {
    sd_journal *j = NULL;
    if (sd.open(&j, 1 /* this computer */ | 4 /* system journal */) < 0) return -1;
    if (sd.has_runtime(j) <= 0 && sd.has_persistent(j) <= 0) {
        sd.close(j);
        return -1;
    }
    char previous[64];
    if (q->boot == -1) {
        if (!previous_boot(j, boot_id, previous, sizeof(previous))) {
            printf("UNAVAILABLE: the journal has no earlier boot\n");
            sd.close(j);
            return ULA_EXIT_UNAVAIL;
        }
        boot_id = previous;
    }
    if (add_matches(j, q, q->boot == 1 ? NULL : boot_id) < 0 || sd.seek_tail(j) < 0) {
        fprintf(stderr, "the journal cannot be searched\n");
        sd.close(j);
        return ULA_EXIT_ERR;
    }

    static char out[MAX_LINES][MAX_TEXT + 200];
    char message[MAX_TEXT + 1], clean[MAX_TEXT + 1], program[64], v[16];
    int emitted = 0, hidden = 0, rc = 0;
    long scanned = 0;
    const char *stopped = "";
    time_t start = time(NULL);
    while (emitted < q->lines && (rc = sd.previous(j)) > 0) {
        uint64_t at = 0;
        if (++scanned > MAX_SCANNED || time(NULL) - start > MAX_SECONDS) {
            stopped = " stopped=search_limit";
            break;
        }
        if (sd.get_time(j, &at) < 0) continue;
        if (q->since && at < q->since) break;
        int prio = 6;
        if (field(j, "PRIORITY", v, sizeof(v)) > 0 && v[0] >= '0' && v[0] <= '7') prio = v[0] - '0';
        if (prio > q->priority) continue;
        int got = field(j, "MESSAGE", message, sizeof(message));
        if (is_private_entry(j, message)) {
            hidden++;
            continue;
        }
        if (got < 0) snprintf(message, sizeof(message), "[message could not be read]");
        if (field(j, "_COMM", program, sizeof(program)) <= 0) snprintf(program, sizeof(program), "%s", q->unit ? "-" : "kernel");
        if (strcmp(program, "systemd-coredum") == 0) message[strcspn(message, "\n")] = '\0'; /* not the stack trace */
        one_line(message);
        one_line(program);
        ula_scrub_kptr_line(message, clean, sizeof(clean));
        time_t sec = (time_t)(at / 1000000);
        struct tm tm;
        char ts[32] = "?";
        if (localtime_r(&sec, &tm)) strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
        snprintf(out[emitted++], sizeof(out[0]), "[%s] %s %s: %s", ts, program, priorities[prio], clean);
    }
    sd.close(j);
    if (rc < 0) stopped = " stopped=read_error";
    for (int i = emitted - 1; i >= 0; i--) puts(out[i]);
    printf("JOURNAL_OK source=journal scope=%s emitted=%d max_lines=%d hidden=%d never_shown=logins,programs_of_people%s%s\n", q->unit ? q->unit : "kernel", emitted,
           q->lines, hidden, q->protected_unit ? " only=messages_of_systemd" : "", stopped);
    return ULA_EXIT_OK;
}

/* "2027-01-02 18:30" in local time, or "-30min", "-2h". 0: invalid. */
static uint64_t parse_since(const char *s) {
    time_t now = time(NULL);
    if (s[0] == '-') {
        char *end;
        if (s[1] < '0' || s[1] > '9') return 0;
        unsigned long n = strtoul(s + 1, &end, 10);
        unsigned long unit = strcmp(end, "min") == 0 ? 60 : strcmp(end, "h") == 0 ? 3600 : 0;
        if (unit == 0 || n == 0 || n > 100000) return 0;
        return (uint64_t)(now - (time_t)(n * unit)) * 1000000;
    }
    struct tm tm = { .tm_isdst = -1 };
    const char *end = strptime(s, "%Y-%m-%d %H:%M", &tm);
    if (!end || *end != '\0') return 0;
    time_t t = mktime(&tm);
    return t > 0 ? (uint64_t)t * 1000000 : 0;
}

static int read_boot_id(char *out, size_t out_sz) {
    char raw[64] = "";
    FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (!f) return -1;
    char *ok = fgets(raw, sizeof(raw), f);
    fclose(f);
    if (!ok) return -1;
    size_t n = 0;
    for (const char *p = raw; *p && *p != '\n' && n + 1 < out_sz; p++) {
        if (*p != '-') out[n++] = *p;
    }
    out[n] = '\0';
    return n == 32 ? 0 : -1;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *unit = NULL;
    const char *input_file = NULL;
    int kernel = 0;
    int journal_option = 0; /* one that text logs cannot answer */
    struct query q = { .priority = 7, .lines = 50 };
    int boot_given = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--unit") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            unit = argv[++i];
            if (!ula_validate_unit_name(unit)) return ULA_EXIT_USAGE;
            if (is_denied_unit_or_facility(unit)) {
                fprintf(stderr, "SECURITY_DENY: unit/facility '%s' excluded by journal privacy filter\n", unit);
                return ULA_EXIT_POLICY;
            }
        } else if (strcmp(argv[i], "--kernel") == 0) {
            kernel = 1;
        } else if (strcmp(argv[i], "--lines") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            q.lines = atoi(argv[++i]);
            if (q.lines <= 0 || q.lines > MAX_LINES) return ULA_EXIT_USAGE;
        } else if (strcmp(argv[i], "--boot") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            i++;
            if (strcmp(argv[i], "0") != 0 && strcmp(argv[i], "-1") != 0) return ULA_EXIT_USAGE;
            q.boot = atoi(argv[i]);
            boot_given = journal_option = 1;
        } else if (strcmp(argv[i], "--since") == 0) {
            if (i + 1 >= argc || (q.since = parse_since(argv[++i])) == 0) {
                print_usage();
                return ULA_EXIT_USAGE;
            }
            journal_option = 1;
        } else if (strcmp(argv[i], "--priority") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            i++;
            q.priority = -1;
            for (int p = 0; p < 8; p++) {
                if (strcmp(argv[i], priorities[p]) == 0) q.priority = p;
            }
            if (q.priority < 0) return ULA_EXIT_USAGE;
            journal_option = 1;
        } else if (strcmp(argv[i], "--input-file") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            input_file = argv[++i];
            if (ula_has_path_traversal(input_file)) return ULA_EXIT_POLICY;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (!unit == !kernel) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (input_file && journal_option) {
        /* Text logs carry no boot IDs or priorities: refuse rather than ignore. */
        fprintf(stderr, "UNAVAILABLE: --boot, --since and --priority need the systemd journal\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (q.since && !boot_given) q.boot = 1;
    char full_unit[300], boot_id[64];
    if (unit) {
        static const char *const suffixes[] = { ".service", ".socket", ".timer", ".target", ".mount", ".path", ".device", ".swap", NULL };
        const char *dot = strrchr(unit, '.');
        int has_suffix = 0;
        for (size_t i = 0; dot && suffixes[i]; i++) has_suffix |= strcmp(dot, suffixes[i]) == 0;
        snprintf(full_unit, sizeof(full_unit), "%s%s", unit, has_suffix ? "" : ".service");
        q.unit = full_unit;
        q.protected_unit = ula_is_protected_unit(unit) || ula_is_protected_unit(full_unit);
    }
    tzset(); /* reads /etc/localtime */
    int have_journal = !input_file && load_libsystemd() == 0 && read_boot_id(boot_id, sizeof(boot_id)) == 0;

    struct ula_landlock_rule rules[7];
    size_t n_rules = 0;
    rules[n_rules++] = (struct ula_landlock_rule){ "/var/log", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/var/log/journal", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/run/log/journal", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/etc/machine-id", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/proc/version", ula_ll_ro_mask(), 1 };
    if (input_file) {
        rules[n_rules++] = (struct ula_landlock_rule){ input_file, ula_ll_ro_mask(), 0 };
    }
    if (ula_sandbox_apply_landlock(rules, n_rules) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL) != 0) {
        return ULA_EXIT_ERR;
    }

    if (have_journal) {
        int rc = read_journal(&q, boot_id);
        if (rc >= 0) return rc;
    }
    if (q.protected_unit) { /* text logs cannot tell who wrote a line */
        fprintf(stderr, "SECURITY_DENY: unit '%s' is protected; only the systemd journal can show what systemd says about it\n", unit);
        return ULA_EXIT_POLICY;
    }

    int lines = q.lines;
    int emitted;
    const char *source = input_file;
    if (input_file) {
        emitted = read_filtered_file(input_file, unit, kernel, lines);
        if (emitted < 0) {
            fprintf(stderr, "cannot read %s\n", input_file);
            return ULA_EXIT_ERR;
        }
    } else {
        const char *candidates[] = { "/var/log/syslog", "/var/log/messages", NULL };
        emitted = -1;
        if (journal_option) {
            fprintf(stderr, "UNAVAILABLE: --boot, --since and --priority need the systemd journal, which cannot be read here\n");
            return ULA_EXIT_UNAVAIL;
        }
        for (int i = 0; candidates[i] != NULL && emitted < 0; i++) {
            emitted = read_filtered_file(candidates[i], unit, kernel, lines);
            source = candidates[i];
        }
        if (emitted < 0) {
            fprintf(stderr, "UNAVAILABLE: neither the systemd journal nor a text log (/var/log/syslog, /var/log/messages) can be read\n");
            return ULA_EXIT_UNAVAIL;
        }
    }

    printf("JOURNAL_OK source=%s scope=%s emitted=%d max_lines=%d auth_filter=active(authpriv,sshd,sudo,polkitd,ulad,human_uid_excluded)\n",
           source, unit ? unit : "kernel", emitted, lines);
    return ULA_EXIT_OK;
}
