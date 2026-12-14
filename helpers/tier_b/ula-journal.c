#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-journal (--unit <unit> | --kernel) [--boot <N>] [--lines <1..200>] [--input-file <path>]\n");
}

static int is_denied_unit_or_facility(const char *u) {
    if (!u || u[0] == '\0') return 1;
    if (ula_is_protected_unit(u)) return 1;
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

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *unit = NULL;
    const char *input_file = NULL;
    int kernel = 0;
    int lines = 50;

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
            lines = atoi(argv[++i]);
            if (lines <= 0 || lines > 200) return ULA_EXIT_USAGE;
        } else if (strcmp(argv[i], "--boot") == 0 || strcmp(argv[i], "--since") == 0 ||
                   strcmp(argv[i], "--priority") == 0) {
            /* Text logs carry no boot IDs or priorities: refuse rather than ignore. */
            fprintf(stderr, "UNAVAILABLE: %s is not supported yet (ula-journal reads text logs only)\n", argv[i]);
            return ULA_EXIT_UNAVAIL;
        } else if (strcmp(argv[i], "--input-file") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            input_file = argv[++i];
            if (ula_has_path_traversal(input_file)) return ULA_EXIT_POLICY;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (!unit && !kernel) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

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
        for (int i = 0; candidates[i] != NULL && emitted < 0; i++) {
            emitted = read_filtered_file(candidates[i], unit, kernel, lines);
            source = candidates[i];
        }
        if (emitted < 0) {
            fprintf(stderr, "UNAVAILABLE: no text system log (/var/log/syslog, /var/log/messages); this host "
                            "probably logs only to the systemd journal, which ula-journal cannot read yet\n");
            return ULA_EXIT_UNAVAIL;
        }
    }

    printf("JOURNAL_OK source=%s scope=%s emitted=%d max_lines=%d auth_filter=active(authpriv,sshd,sudo,polkitd,ulad,human_uid_excluded)\n",
           source, unit ? unit : "kernel", emitted, lines);
    return ULA_EXIT_OK;
}
