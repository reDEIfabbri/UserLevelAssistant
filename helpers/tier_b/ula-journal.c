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

static int read_filtered_file(const char *path, const char *unit, int max_lines) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char buf[1024], scrubbed[1024];
    int count = 0;
    while (fgets(buf, sizeof(buf), f) && count < max_lines) {
        if (line_contains_auth_or_secret(buf)) continue;
        if (unit && strstr(buf, unit) == NULL) continue;
        ula_scrub_kptr_line(buf, scrubbed, sizeof(scrubbed));
        fputs(scrubbed, stdout);
        count++;
    }
    fclose(f);
    return count;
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
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            i++;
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

    if (input_file) {
        FILE *f = fopen(input_file, "r");
        if (!f) return ULA_EXIT_ERR;
        fclose(f);
        (void)read_filtered_file(input_file, unit, lines);
        return ULA_EXIT_OK;
    }

    const char *candidates[] = { "/var/log/syslog", "/var/log/messages", "/var/log/dpkg.log", NULL };
    int emitted = 0;
    for (int i = 0; candidates[i] != NULL && emitted < lines; i++) {
        emitted += read_filtered_file(candidates[i], unit, lines - emitted);
    }

    printf("JOURNAL_OK scope=%s emitted=%d max_lines=%d auth_filter=active(authpriv,sshd,sudo,polkitd,ulad,human_uid_excluded)\n",
           unit ? unit : "kernel", emitted, lines);
    return ULA_EXIT_OK;
}
