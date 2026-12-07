#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <linux/capability.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-fw-diag [--nft [--table <name>] [--counters]] [--iptables [--table filter|nat|mangle]] [--conntrack-summary]\n");
}

static int is_mutation_arg(const char *arg) {
    if (!arg) return 0;
    static const char *const blocked[] = {
        "add", "delete", "del", "flush", "replace", "insert", "create", "destroy",
        "reset", "rename", "enable", "disable", "start", "stop", "restart",
        "-A", "-D", "-I", "-R", "-F", "-Z", "-P", "-N", "-X", NULL
    };
    for (size_t i = 0; blocked[i] != NULL; i++) {
        if (strcasecmp(arg, blocked[i]) == 0) return 1;
    }
    return 0;
}

static int validate_table_name(const char *t) {
    if (!t || t[0] == '\0' || strlen(t) > 32) return 0;
    for (const char *p = t; *p; p++) {
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') return 0;
    }
    return 1;
}

static const char *find_bin(const char *p1, const char *p2) {
    if (access(p1, X_OK) == 0) return p1;
    if (access(p2, X_OK) == 0) return p2;
    return NULL;
}

static int run_ro_command_bounded(const char *label, char *const argv[], int max_lines) {
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(pipefd[1]);
    FILE *f = fdopen(pipefd[0], "r");
    if (!f) {
        close(pipefd[0]);
        waitpid(pid, NULL, 0);
        return -1;
    }
    char line[512];
    int printed = 0;
    int truncated = 0;
    while (fgets(line, sizeof(line), f)) {
        if (printed < max_lines) {
            printf("%s: %s", label, line);
            printed++;
        } else {
            truncated = 1;
        }
    }
    fclose(f);
    int st = 0;
    waitpid(pid, &st, 0);
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    if (truncated) {
        printf("%s: ...(truncated after %d lines)\n", label, max_lines);
    }
    return rc;
}

static void inspect_static_fw_configs(void) {
    struct {
        const char *label;
        const char *path;
    } files[] = {
        { "nftables.conf", "/etc/nftables.conf" },
        { "ufw.conf", "/etc/ufw/ufw.conf" },
        { "firewalld.conf", "/etc/firewalld/firewalld.conf" },
        { NULL, NULL }
    };
    for (int i = 0; files[i].path != NULL; i++) {
        FILE *f = fopen(files[i].path, "r");
        if (!f) continue;
        printf("FW_CFG file=%s present=yes\n", files[i].path);
        char line[256];
        int n = 0;
        while (fgets(line, sizeof(line), f) && n < 8) {
            char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '#' || *p == '\n' || *p == '\0') continue;
            size_t l = strlen(p);
            while (l > 0 && (p[l - 1] == '\n' || p[l - 1] == '\r')) p[--l] = '\0';
            printf("  %s: %s\n", files[i].label, p);
            n++;
        }
        fclose(f);
    }
    DIR *d = opendir("/etc/nftables.d");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            printf("FW_CFG_DROPIN file=/etc/nftables.d/%s\n", ent->d_name);
        }
        closedir(d);
    }
}

static void inspect_conntrack_summary(void) {
    FILE *f = fopen("/proc/net/nf_conntrack", "r");
    if (!f) {
        printf("CONNTRACK status=unavailable_or_empty\n");
        return;
    }
    struct bucket {
        char proto[16];
        char state[24];
        int count;
    } buckets[25];
    int nb = 0;
    int total = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char l3[32] = "", l4[32] = "", st[32] = "-";
        if (sscanf(line, "%31s %*d %31s", l4, st) < 1) {
            continue;
        }
        /* Format typically: ipv4 2 tcp 6 431999 ESTABLISHED ... */
        char tok1[32] = "", tok2[32] = "";
        int p1 = 0, p2 = 0;
        if (sscanf(line, "%31s %d %31s %d", l3, &p1, tok1, &p2) >= 3) {
            snprintf(l4, sizeof(l4), "%s", tok1);
            if (strstr(line, "ESTABLISHED")) snprintf(st, sizeof(st), "ESTABLISHED");
            else if (strstr(line, "TIME_WAIT")) snprintf(st, sizeof(st), "TIME_WAIT");
            else if (strstr(line, "SYN_SENT")) snprintf(st, sizeof(st), "SYN_SENT");
            else if (strstr(line, "UNREPLIED")) snprintf(st, sizeof(st), "UNREPLIED");
            else if (sscanf(line, "%*s %*d %*s %*d %*d %23s", tok2) == 1 && !strchr(tok2, '=')) {
                snprintf(st, sizeof(st), "%s", tok2);
            } else {
                snprintf(st, sizeof(st), "ACTIVE");
            }
        } else {
            continue;
        }
        total++;
        int found = 0;
        for (int i = 0; i < nb; i++) {
            if (strcmp(buckets[i].proto, l4) == 0 && strcmp(buckets[i].state, st) == 0) {
                buckets[i].count++;
                found = 1;
                break;
            }
        }
        if (!found && nb < 25) {
            snprintf(buckets[nb].proto, sizeof(buckets[nb].proto), "%s", l4);
            snprintf(buckets[nb].state, sizeof(buckets[nb].state), "%s", st);
            buckets[nb].count = 1;
            nb++;
        }
    }
    fclose(f);
    printf("CONNTRACK_TOTAL entries=%d\n", total);
    for (int i = 0; i < nb; i++) {
        printf("CONNTRACK proto=%s state=%s count=%d\n", buckets[i].proto, buckets[i].state, buckets[i].count);
    }
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    int want_nft = 0, want_iptables = 0, want_ct = 0, want_counters = 0;
    const char *table = NULL;

    for (int i = 1; i < argc; i++) {
        if (is_mutation_arg(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: firewall mutation verb/flag '%s' blocked\n", argv[i]);
            return ULA_EXIT_POLICY;
        }
        if (strcmp(argv[i], "--nft") == 0) {
            want_nft = 1;
        } else if (strcmp(argv[i], "--counters") == 0) {
            want_counters = 1;
        } else if (strcmp(argv[i], "--iptables") == 0) {
            want_iptables = 1;
        } else if (strcmp(argv[i], "--conntrack-summary") == 0) {
            want_ct = 1;
        } else if (strcmp(argv[i], "--table") == 0 && i + 1 < argc) {
            table = argv[++i];
            if (!validate_table_name(table)) {
                fprintf(stderr, "Invalid --table name\n");
                return ULA_EXIT_USAGE;
            }
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }
    if (!want_nft && !want_iptables && !want_ct) {
        want_nft = 1;
        want_counters = 1;
        want_ct = 1;
    }
    (void)want_counters;

    if (ula_sandbox_keep_only_caps(1ULL << CAP_NET_ADMIN) != 0) {

        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");

        return ULA_EXIT_UNAVAIL;

    }

    struct ula_landlock_rule rules[] = {
        { "/etc/nftables.conf", ula_ll_ro_mask(), 1 },
        { "/etc/nftables.d", ula_ll_ro_mask(), 1 },
        { "/etc/ufw", ula_ll_ro_mask(), 1 },
        { "/etc/firewalld", ula_ll_ro_mask(), 1 },
        { "/proc/net", ula_ll_ro_mask(), 1 },
        { "/usr/bin", ula_ll_exec_ro_mask(), 1 },
        { "/usr/sbin", ula_ll_exec_ro_mask(), 1 },
        { "/bin", ula_ll_exec_ro_mask(), 1 },
        { "/sbin", ula_ll_exec_ro_mask(), 1 },
        { "/lib", ula_ll_exec_ro_mask(), 1 },
        { "/lib64", ula_ll_exec_ro_mask(), 1 },
        { "/usr/lib", ula_ll_exec_ro_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_NET_INET | ULA_SECCOMP_DENY_PTRACE) != 0) {
        return ULA_EXIT_ERR;
    }

    if (want_nft) {
        const char *nft_bin = find_bin("/usr/bin/nft", "/usr/sbin/nft");
        int rc = -1;
        if (nft_bin) {
            if (table) {
                char *args[] = { (char *)nft_bin, "list", "table", (char *)table, NULL };
                rc = run_ro_command_bounded("NFT", args, 25);
            } else {
                char *args[] = { (char *)nft_bin, "list", "ruleset", NULL };
                rc = run_ro_command_bounded("NFT", args, 25);
            }
        }
        if (rc != 0) {
            printf("NFT status=netlink_unavail_or_empty hint=\"grant cap_net_admin=ep for live kernel ruleset\"\n");
        }
        inspect_static_fw_configs();
    }

    if (want_iptables) {
        const char *ipt_bin = find_bin("/usr/bin/iptables", "/usr/sbin/iptables");
        const char *ipt_tbl = table ? table : "filter";
        int rc = -1;
        if (ipt_bin) {
            char *args[] = { (char *)ipt_bin, "-t", (char *)ipt_tbl, "-L", "-n", "-v", NULL };
            rc = run_ro_command_bounded("IPTABLES", args, 25);
        }
        if (rc != 0) {
            printf("IPTABLES table=%s status=unavailable_or_empty\n", ipt_tbl);
        }
    }

    if (want_ct) {
        inspect_conntrack_summary();
    }

    return ULA_EXIT_OK;
}
