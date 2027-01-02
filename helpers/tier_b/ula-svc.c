#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-svc list [--active|--failed|--all] [--dry-run]\n"
        "  ula-svc (status|start|stop|restart|reload) <unit> [--dry-run]\n"
        "  (enable|disable need an operator: polkit does not grant manage-unit-files to ula)\n"
        "  ula-svc daemon-reload [--dry-run]\n");
}

/* Services that hold the network connection. Once stopped, the assistant has
 * no AI model left to start them again; a restart is fine. */
static int is_network_unit(const char *unit) {
    static const char *const names[] = {
        "NetworkManager", "systemd-networkd", "systemd-resolved", "wpa_supplicant", "iwd", "ModemManager",
    };
    size_t n = strlen(unit);
    if (n > 8 && strcmp(unit + n - 8, ".service") == 0) n -= 8;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strlen(names[i]) == n && strncmp(unit, names[i], n) == 0) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 2) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *action = argv[1];
    const char *unit = NULL;
    const char *list_filter = "--state=active";
    int dry_run = 0;

    if (strcmp(action, "list") == 0) {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--active") == 0) {
                list_filter = "--state=active";
            } else if (strcmp(argv[i], "--failed") == 0) {
                list_filter = "--state=failed";
            } else if (strcmp(argv[i], "--all") == 0) {
                list_filter = "--all";
            } else if (strcmp(argv[i], "--dry-run") == 0) {
                dry_run = 1;
            } else {
                print_usage();
                return ULA_EXIT_USAGE;
            }
        }
    } else {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--dry-run") == 0) {
                dry_run = 1;
            } else if (!unit) {
                unit = argv[i];
            } else {
                return ULA_EXIT_USAGE;
            }
        }
    }

    if (strcmp(action, "enable") == 0 || strcmp(action, "disable") == 0) {
        /* polkit (90-ula.rules) denies org.freedesktop.systemd1.manage-unit-files
         * for UID ula: enabling arbitrary units is a persistence/root primitive
         * and the action carries no unit detail to scope it. */
        fprintf(stderr, "POLICY_DENY: '%s' changes unit files; ask the operator to run "
                        "'systemctl %s <unit>' or allowlist it in the polkit rule\n", action, action);
        return ULA_EXIT_POLICY;
    }

    if (strcmp(action, "daemon-reload") == 0 || strcmp(action, "list") == 0) {
        unit = NULL;
    } else if (strcmp(action, "status") == 0 || strcmp(action, "start") == 0 ||
               strcmp(action, "stop") == 0 || strcmp(action, "restart") == 0 ||
               strcmp(action, "reload") == 0) {
        if (!unit || !ula_validate_unit_name(unit)) {
            return ULA_EXIT_USAGE;
        }
        if (strcmp(action, "status") != 0 && ula_is_protected_unit(unit)) {
            fprintf(stderr, "SECURITY_DENY: unit '%s' is protected by hardcoded denylist\n", unit);
            return ULA_EXIT_POLICY;
        }
        if (strcmp(action, "stop") == 0 && is_network_unit(unit)) {
            fprintf(stderr, "SECURITY_DENY: stopping '%s' can cut the connection to the AI model; use restart\n", unit);
            return ULA_EXIT_POLICY;
        }
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    struct ula_landlock_rule rules[] = {
        { "/run/dbus/system_bus_socket", ula_ll_rw_mask(), 1 },
        { "/run/systemd", ula_ll_ro_mask(), 1 },
        { "/etc/systemd/system", ula_ll_ro_mask(), 1 },
        { "/usr/lib/systemd/system", ula_ll_ro_mask(), 1 },
        { "/usr/bin", ula_ll_exec_ro_mask(), 1 },
        { "/bin", ula_ll_exec_ro_mask(), 1 },
        { "/lib", ula_ll_exec_ro_mask(), 1 },
        { "/lib64", ula_ll_exec_ro_mask(), 1 },
        { "/usr/lib", ula_ll_exec_ro_mask(), 1 },
        { "/etc", ula_ll_ro_mask(), 1 },
        { "/usr/share/zoneinfo", ula_ll_ro_mask(), 1 }, /* local time in the status */
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_ALLOW_UNIX) != 0) {
        return ULA_EXIT_ERR;
    }

    if (strcmp(action, "list") == 0) {
        if (dry_run || access("/run/systemd/system", F_OK) != 0) {
            printf("SVC_LIST filter=%s mode=%s\n", list_filter, dry_run ? "dry-run" : "no-systemd-simulated");
            return ULA_EXIT_OK;
        }
        int pipefd[2];
        if (pipe(pipefd) != 0) return ULA_EXIT_ERR;
        pid_t lpid = fork();
        if (lpid < 0) {
            close(pipefd[0]);
            close(pipefd[1]);
            return ULA_EXIT_ERR;
        }
        if (lpid == 0) {
            close(pipefd[0]);
            dup2(pipefd[1], STDOUT_FILENO);
            dup2(pipefd[1], STDERR_FILENO);
            close(pipefd[1]);
            char *args[] = {
                "/usr/bin/systemctl", "--no-pager", "--no-legend", "--plain",
                "list-units", "--type=service", (char *)list_filter, NULL
            };
            execv("/usr/bin/systemctl", args);
            _exit(127);
        }
        close(pipefd[1]);
        FILE *f = fdopen(pipefd[0], "r");
        char line[512];
        int count = 0;
        int truncated = 0;
        printf("SVC_LIST filter=%s:\n", list_filter);
        if (f) {
            while (fgets(line, sizeof(line), f)) {
                if (count < 40) {
                    printf("  %s", line);
                    count++;
                } else {
                    truncated = 1;
                }
            }
            fclose(f);
        } else {
            close(pipefd[0]);
        }
        int lstatus = 0;
        waitpid(lpid, &lstatus, 0);
        if (truncated) {
            printf("  ...(truncated after 40 units)\n");
        }
        return ULA_EXIT_OK;
    }

    if (dry_run || access("/run/systemd/system", F_OK) != 0) {
        printf("SVC_OK action=%s unit=%s mode=%s\n",
               action, unit ? unit : "-", dry_run ? "dry-run" : "no-systemd-simulated");
        return ULA_EXIT_OK;
    }

    pid_t pid = fork();
    if (pid < 0) return ULA_EXIT_ERR;
    if (pid == 0) {
        if (unit && ula_is_protected_unit(unit)) {
            /* Not "status": its process list names the people who are logged in. */
            char *args[] = { "/usr/bin/systemctl", "--no-pager", "show",
                             "--property=Id,LoadState,ActiveState,SubState,UnitFileState,Result,ExecMainCode,ExecMainStatus,"
                             "NRestarts,ActiveEnterTimestamp,InactiveEnterTimestamp", (char *)unit, NULL };
            execv("/usr/bin/systemctl", args);
        } else if (unit) {
            char *args[] = { "/usr/bin/systemctl", "--no-ask-password", (char *)action, (char *)unit, NULL };
            execv("/usr/bin/systemctl", args);
        } else {
            char *args[] = { "/usr/bin/systemctl", "--no-ask-password", "daemon-reload", NULL };
            execv("/usr/bin/systemctl", args);
        }
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return ULA_EXIT_ERR;
    int rc = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    if (rc != 0) return ULA_EXIT_ERR;

    printf("SVC_OK action=%s unit=%s\n", action, unit ? unit : "-");
    return ULA_EXIT_OK;
}
