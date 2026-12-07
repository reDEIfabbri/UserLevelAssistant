#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <errno.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-slice <step-N.log> --lines <start>:<end>\n"
        "  ula-slice <step-N.log> --grep <pattern> [-C <0..5>]\n");
}

static int validate_step_filename(const char *name) {
    if (!name || strncmp(name, "step-", 5) != 0) return 0;
    if (ula_has_path_traversal(name) || strchr(name, '/') != NULL) return 0;
    const char *p = name + 5;
    if (!isdigit((unsigned char)*p)) return 0;
    while (isdigit((unsigned char)*p)) p++;
    return strcmp(p, ".log") == 0;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    if (argc < 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *fname = argv[1];
    if (!validate_step_filename(fname)) {
        fprintf(stderr, "SECURITY_DENY: only step-N.log in active task directory permitted (rejected '%s')\n", fname);
        return ULA_EXIT_POLICY;
    }

    const char *task_dir = getenv("ULA_TASK_DIR");
    if (!task_dir || task_dir[0] == '\0') {
        task_dir = "/var/log/ula/tasks/current";
    }

    struct ula_landlock_rule rules[] = {
        { task_dir, ula_ll_ro_mask(), 0 },
    };
    if (ula_sandbox_apply_landlock(rules, 1) != 0) {
        fprintf(stderr, "Landlock unavailable or task directory missing: %s\n", task_dir);
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL) != 0) {
        return ULA_EXIT_ERR;
    }

    long start_line = 0, end_line = 0;
    const char *grep_pat = NULL;
    int ctx = 0;

    if (strcmp(argv[2], "--lines") == 0) {
        if (sscanf(argv[3], "%ld:%ld", &start_line, &end_line) != 2 || start_line <= 0 || end_line < start_line) {
            return ULA_EXIT_USAGE;
        }
        if (end_line - start_line + 1 > 60) {
            end_line = start_line + 59; /* Enforce 60-line token cap */
        }
    } else if (strcmp(argv[2], "--grep") == 0) {
        grep_pat = argv[3];
        if (argc >= 6 && strcmp(argv[4], "-C") == 0) {
            ctx = atoi(argv[5]);
            if (ctx < 0 || ctx > 5) return ULA_EXIT_USAGE;
        }
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    char full_path[1024];
    snprintf(full_path, sizeof(full_path), "%s/%s", task_dir, fname);
    FILE *f = fopen(full_path, "r");
    if (!f) {
        fprintf(stderr, "Cannot open %s: %s\n", full_path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_UNAVAIL;
    }

    char line[2048];
    long cur = 0;
    long printed = 0;

    if (grep_pat) {
        /* Circular context buffer up to 5 lines */
        char prev_lines[5][2048];
        long prev_nums[5] = {0};
        long last_printed = 0;
        int after_rem = 0;

        regex_t re;
        int use_regex = (regcomp(&re, grep_pat, REG_EXTENDED | REG_ICASE | REG_NOSUB) == 0);

        printf("[SLICE %s grep=\"%s\" ctx=%d]\n", fname, grep_pat, ctx);
        while (fgets(line, sizeof(line), f)) {
            cur++;
            size_t len = strlen(line);
            if (len > 0 && line[len - 1] == '\n') line[len - 1] = '\0';

            int matched = use_regex ? (regexec(&re, line, 0, NULL, 0) == 0) : (strstr(line, grep_pat) != NULL);
            if (matched) {
                int start_c = ctx;
                for (int b = start_c; b >= 1; b--) {
                    long target = cur - b;
                    if (target > last_printed && target > 0) {
                        int slot = (int)((target - 1) % 5);
                        if (prev_nums[slot] == target && printed < 60) {
                            printf("%ld: %s\n", target, prev_lines[slot]);
                            last_printed = target;
                            printed++;
                        }
                    }
                }
                if (printed >= 60) break;
                printf("%ld: %s\n", cur, line);
                last_printed = cur;
                printed++;
                after_rem = ctx;
            } else if (after_rem > 0 && printed < 60) {
                printf("%ld: %s\n", cur, line);
                last_printed = cur;
                printed++;
                after_rem--;
            }

            int slot = (int)((cur - 1) % 5);
            snprintf(prev_lines[slot], sizeof(prev_lines[slot]), "%s", line);
            prev_nums[slot] = cur;
        }
        if (use_regex) {
            regfree(&re);
        }
        fclose(f);
        return (printed > 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
    } else {
        printf("[SLICE %s lines %ld:%ld]\n", fname, start_line, end_line);
        while (fgets(line, sizeof(line), f)) {
            cur++;
            if (cur >= start_line && cur <= end_line) {
                size_t len = strlen(line);
                if (len > 0 && line[len - 1] == '\n') line[len - 1] = '\0';
                printf("%ld: %s\n", cur, line);
                printed++;
            }
            if (cur > end_line) break;
        }
        fclose(f);
        return (printed > 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
}
