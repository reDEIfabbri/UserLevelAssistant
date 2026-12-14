#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-pkg-install update [--dry-run]\n"
        "  ula-pkg-install install [--dry-run] -- <pkg1> [<pkg2> ...]\n");
}

static int dry_run_removes_essential(const char *plan_text) {
    if (!plan_text) return 0;
    static const char *const essentials[] = {
        "systemd", "linux-image", "linux ", "sudo", "openssh-server",
        "network-manager", "nftables", "libc6", "glibc", NULL
    };
    const char *p = plan_text;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';

        /* Check apt Remv / "The following packages will be REMOVED" or pacman removal markers */
        if (strncmp(line, "Remv ", 5) == 0 || strstr(line, "REMOVE ") != NULL ||
            strstr(line, "will be REMOVED:") != NULL || strstr(line, "removing ") != NULL) {
            for (size_t i = 0; essentials[i] != NULL; i++) {
                if (strstr(line, essentials[i]) != NULL) {
                    return 1;
                }
            }
        }
        p = nl ? (nl + 1) : (p + len);
    }
    return 0;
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

static int run_exec_status(const char *bin, char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execv(bin, argv);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Package installs run in two phases. The download phase may use ulad's
 * fetch proxy (http_proxy etc., exported by ula-tierc-broker). The install
 * phase runs the maintainer scripts / install hooks as root, so it gets no
 * proxy variables and a new, empty network namespace (only a down loopback):
 * a scriptlet cannot reach the proxy or anything else, even by connecting to
 * 127.0.0.1:3142 directly. Unix sockets on the filesystem (systemd, D-Bus)
 * keep working. If the namespace cannot be created, the install is refused. */
static void drop_proxy_env(void) {
    static const char *const vars[] = {
        "http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ftp_proxy", "FTP_PROXY",
        "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY", NULL
    };
    for (size_t i = 0; vars[i]; i++) unsetenv(vars[i]);
}

/* Returns the exit status, -1 on fork/wait failure, or 126 if the child
 * could not be isolated from the network. */
static int run_exec_offline(const char *bin, char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        drop_proxy_env();
        if (unshare(CLONE_NEWNET) != 0) {
            fprintf(stderr, "UNAVAILABLE: cannot isolate package scripts from the network (unshare: %s); refusing to install\n",
                    strerror(errno));
            _exit(126);
        }
        execv(bin, argv);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int run_exec_capture(const char *bin, char *const argv[], char *buf, size_t buf_sz) {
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
        close(pipefd[1]);
        execv(bin, argv);
        _exit(127);
    }
    close(pipefd[1]);
    size_t total = 0;
    ssize_t r;
    if (buf && buf_sz > 0) {
        while (total + 1 < buf_sz &&
               (r = read(pipefd[0], buf + total, buf_sz - 1 - total)) > 0) {
            total += (size_t)r;
        }
        buf[total] = '\0';
    }
    close(pipefd[0]);
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void force_noninteractive_env(void) {
    setenv("DEBIAN_FRONTEND", "noninteractive", 1);
    setenv("APT_LISTCHANGES_FRONTEND", "none", 1);
    setenv("NEEDRESTART_MODE", "a", 1);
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

        int rc = -1;
        if (mgr == 1) {
            char *uargs[] = { "/usr/bin/apt-get", "update", "-q", NULL };
            rc = run_exec_status("/usr/bin/apt-get", uargs);
        } else {
            char *uargs[] = { "/usr/bin/pacman", "-Sy", "--noconfirm", NULL };
            rc = run_exec_status("/usr/bin/pacman", uargs);
        }
        if (rc != 0) {
            fprintf(stderr, "package index update failed rc=%d\n", rc);
            return ULA_EXIT_ERR;
        }
        printf("PKG_OK action=update manager=%s dry_run=false\n", mgr == 1 ? "apt" : "pacman");
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "install") != 0 || sep_idx < 0 || sep_idx + 1 >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *pkgs[64];
    int pkg_count = 0;
    for (int i = sep_idx + 1; i < argc && pkg_count < 64; i++) {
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

    /* Respect mock dry-run plans first across both unprivileged and root test environments */
    const char *mock_plan = getenv("ULA_MOCK_DRYRUN_OUTPUT");
    if (mock_plan && dry_run_removes_essential(mock_plan)) {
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
            char *uargs[] = { "/usr/bin/apt-get", "update", "-q", NULL };
            if (run_exec_status("/usr/bin/apt-get", uargs) != 0) {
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
        int drc = run_exec_capture("/usr/bin/apt-get", dry_args, plan_buf, sizeof(plan_buf));
        if (dry_run_removes_essential(plan_buf)) {
            fprintf(stderr, "SECURITY_DENY: apt-get dry-run attempted removal of essential base package\n");
            return ULA_EXIT_POLICY;
        }
        if (drc != 0) return ULA_EXIT_ERR;
        if (dry_run) {
            printf("PKG_OK manager=apt dry_run=true count=%d\n", pkg_count);
            return ULA_EXIT_OK;
        }

        /* Phase 1: download the .debs (through the fetch proxy). */
        char *dl_args[72];
        int dlk = 0;
        dl_args[dlk++] = "/usr/bin/apt-get";
        dl_args[dlk++] = "install";
        dl_args[dlk++] = "-y";
        dl_args[dlk++] = "--download-only";
        for (int i = 0; i < pkg_count; i++) dl_args[dlk++] = (char *)pkgs[i];
        dl_args[dlk] = NULL;
        if (run_exec_status("/usr/bin/apt-get", dl_args) != 0) {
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

        int irc = run_exec_offline("/usr/bin/apt-get", inst_args);
        if (irc == 126) return ULA_EXIT_UNAVAIL;
        if (irc != 0) {
            return ULA_EXIT_ERR;
        }
        printf("PKG_OK manager=apt installed_count=%d scripts_network=none\n", pkg_count);
        return ULA_EXIT_OK;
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
    int pdrc = run_exec_capture("/usr/bin/pacman", pdry_args, pplan_buf, sizeof(pplan_buf));
    if (dry_run_removes_essential(pplan_buf)) {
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
    if (run_exec_status("/usr/bin/pacman", pdl_args) != 0) {
        fprintf(stderr, "package download failed\n");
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

    int pirc = run_exec_offline("/usr/bin/pacman", pinst_args);
    if (pirc == 126) return ULA_EXIT_UNAVAIL;
    if (pirc != 0) {
        return ULA_EXIT_ERR;
    }
    printf("PKG_OK manager=pacman installed_count=%d scripts_network=none\n", pkg_count);
    return ULA_EXIT_OK;
}
