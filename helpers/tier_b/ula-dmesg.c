#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <linux/capability.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>

#ifndef CAP_SYSLOG
#define CAP_SYSLOG 34
#endif

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-dmesg [--level err,warn] [--tail <N>] [--input-file <path>]\n");
}

static int is_denied_flag(const char *arg) {
    return strcmp(arg, "-C") == 0 || strcmp(arg, "--clear") == 0 ||
           strcmp(arg, "-c") == 0 || strcmp(arg, "--read-clear") == 0 ||
           strcmp(arg, "-D") == 0 || strcmp(arg, "--console-off") == 0 ||
           strcmp(arg, "-E") == 0 || strcmp(arg, "--console-on") == 0 ||
           strcmp(arg, "-n") == 0 || strcmp(arg, "--console-level") == 0 ||
           strcmp(arg, "--raw") == 0;
}

static void emit_proc_fallback(int max_lines) {
    FILE *vf = fopen("/proc/version", "r");
    char line[1024], scrubbed[1024];
    int printed = 0;
    if (vf) {
        if (fgets(line, sizeof(line), vf)) {
            ula_scrub_kptr_line(line, scrubbed, sizeof(scrubbed));
            printf("KERNEL_VERSION: %s", scrubbed);
            printed++;
        }
        fclose(vf);
    }
    FILE *lf = fopen("/proc/loadavg", "r");
    if (lf) {
        if (fgets(line, sizeof(line), lf)) {
            printf("KERNEL_LOADAVG: %s", line);
            printed++;
        }
        fclose(lf);
    }
    FILE *mf = fopen("/proc/modules", "r");
    if (mf) {
        while (fgets(line, sizeof(line), mf) && printed < max_lines) {
            ula_scrub_kptr_line(line, scrubbed, sizeof(scrubbed));
            printf("MOD: %s", scrubbed);
            printed++;
        }
        fclose(mf);
    }
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *input_file = NULL;
    int tail_lines = 200;

    for (int i = 1; i < argc; i++) {
        if (is_denied_flag(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: ring buffer clear/console flag '%s' blocked\n", argv[i]);
            return ULA_EXIT_POLICY;
        } else if (strcmp(argv[i], "--level") == 0 || strcmp(argv[i], "--facility") == 0 ||
                   strcmp(argv[i], "--since") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            i++;
        } else if (strcmp(argv[i], "--tail") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            tail_lines = atoi(argv[++i]);
            if (tail_lines <= 0 || tail_lines > 500) return ULA_EXIT_USAGE;
        } else if (strcmp(argv[i], "--input-file") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            input_file = argv[++i];
            if (ula_has_path_traversal(input_file)) return ULA_EXIT_POLICY;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (ula_sandbox_keep_only_caps(1ULL << CAP_SYSLOG) != 0) {

        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");

        return ULA_EXIT_UNAVAIL;

    }

    struct ula_landlock_rule rules[4];
    size_t n_rules = 0;
    rules[n_rules++] = (struct ula_landlock_rule){ "/dev/kmsg", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/proc", ula_ll_ro_mask(), 1 };
    rules[n_rules++] = (struct ula_landlock_rule){ "/etc/localtime", ula_ll_ro_mask(), 1 };
    if (input_file) {
        rules[n_rules++] = (struct ula_landlock_rule){ input_file, ula_ll_ro_mask(), 0 };
    }
    if (ula_sandbox_apply_landlock(rules, n_rules) != 0) {
        return ULA_EXIT_UNAVAIL;
    }

    if (ula_sandbox_install_seccomp(
            ULA_SECCOMP_SYSLOG_READ_ONLY | ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL) != 0) {
        return ULA_EXIT_ERR;
    }

    if (input_file) {
        FILE *f = fopen(input_file, "r");
        if (!f) {
            fprintf(stderr, "Cannot open input file: %s\n", strerror(errno));
            return ULA_EXIT_ERR;
        }
        char line[1024], scrubbed[1024];
        int count = 0;
        while (fgets(line, sizeof(line), f) && count < tail_lines) {
            ula_scrub_kptr_line(line, scrubbed, sizeof(scrubbed));
            fputs(scrubbed, stdout);
            count++;
        }
        fclose(f);
        return ULA_EXIT_OK;
    }

    int sz = klogctl(10 /* SYSLOG_ACTION_SIZE_BUFFER */, NULL, 0);
    if (sz <= 0) sz = 65536;
    if (sz > 524288) sz = 524288;

    char *buf = calloc(1, (size_t)sz + 1);
    if (!buf) return ULA_EXIT_ERR;

    int n = klogctl(3 /* SYSLOG_ACTION_READ_ALL */, buf, sz);
    if (n < 0) {
        int err = errno;
        free(buf);
        if (err == EPERM || err == EACCES) {
            printf("DMESG_NOTE cap_syslog restricted (%s); emitting scrubbed /proc kernel telemetry\n", strerror(err));
            emit_proc_fallback(tail_lines);
            return ULA_EXIT_OK;
        }
        return ULA_EXIT_ERR;
    }
    buf[n] = '\0';

    /* Count total lines so --tail N emits the final N lines */
    int total_lines = 0;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\n') total_lines++;
    }
    int skip = (total_lines > tail_lines) ? (total_lines - tail_lines) : 0;

    char *saveptr = NULL;
    char *line = strtok_r(buf, "\n", &saveptr);
    char scrubbed[1024];
    int idx = 0;
    while (line) {
        if (idx >= skip) {
            ula_scrub_kptr_line(line, scrubbed, sizeof(scrubbed));
            printf("%s\n", scrubbed);
        }
        idx++;
        line = strtok_r(NULL, "\n", &saveptr);
    }
    free(buf);
    return ULA_EXIT_OK;
}
