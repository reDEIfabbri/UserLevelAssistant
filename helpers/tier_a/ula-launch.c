#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-launch list\n"
        "  ula-launch [--display :99] [--dry-run] run <app> [-- args...]\n");
}

static int is_allowed_display(const char *d) {
    return d && (strcmp(d, ":99") == 0 || strcmp(d, "127.0.0.1:99") == 0);
}

static int is_denied_binary(const char *base) {
    if (!base || base[0] == '\0') return 1;
    static const char *const denied[] = {
        /* Shells */
        "sh", "bash", "dash", "zsh", "ash", "ksh", "csh", "tcsh", "fish", "busybox",
        /* Privilege escalation / auth */
        "sudo", "su", "pkexec", "doas", "passwd", "chsh", "newgrp", "sg",
        /* Script interpreters */
        "python", "python2", "python3", "perl", "ruby", "node", "nodejs", "php", "lua", "awk", "gawk", "mawk", "tclsh", "wish",
        /* Network / exfil */
        "curl", "wget", "nc", "ncat", "netcat", "socat", "ssh", "scp", "sftp", "rsync", "ftp", "telnet", "nmap", "tcpdump",
        /* Destructive / raw system / package tools */
        "dd", "mkfs", "fdisk", "parted", "wipefs", "rm", "mv", "cp", "chmod", "chown", "chgrp",
        "mount", "umount", "apt", "apt-get", "dpkg", "pacman", "yay", "paru", "systemctl",
        NULL
    };
    for (size_t i = 0; denied[i] != NULL; i++) {
        if (strcasecmp(base, denied[i]) == 0) return 1;
    }
    if (strncasecmp(base, "python", 6) == 0 || strncasecmp(base, "mkfs.", 5) == 0 ||
        strncasecmp(base, "perl", 4) == 0) {
        return 1;
    }
    return 0;
}

static int is_safe_bin_prefix(const char *path, int allow_opt_lib) {
    if (strncmp(path, "/usr/bin/", 9) == 0 ||
        strncmp(path, "/usr/local/bin/", 15) == 0 ||
        strncmp(path, "/bin/", 5) == 0) {
        return 1;
    }
    if (allow_opt_lib &&
        (strncmp(path, "/usr/lib/", 9) == 0 || strncmp(path, "/opt/", 5) == 0)) {
        return 1;
    }
    return 0;
}

static int resolve_app_path(const char *app, char *out, size_t out_sz) {
    if (!app || app[0] == '\0' || ula_has_path_traversal(app) || ula_has_shell_metachars(app)) {
        return -ULA_EXIT_POLICY;
    }
    if (strchr(app, '/') != NULL) {
        if (!is_safe_bin_prefix(app, 0)) {
            return -ULA_EXIT_POLICY;
        }
        char copy[PATH_MAX];
        snprintf(copy, sizeof(copy), "%s", app);
        if (is_denied_binary(basename(copy))) {
            return -ULA_EXIT_POLICY;
        }
        char resolved[PATH_MAX];
        if (!realpath(app, resolved)) {
            return -ULA_EXIT_ERR;
        }
        if (!is_safe_bin_prefix(resolved, 1)) {
            return -ULA_EXIT_POLICY;
        }
        char res_copy[PATH_MAX];
        snprintf(res_copy, sizeof(res_copy), "%s", resolved);
        if (is_denied_binary(basename(res_copy))) {
            return -ULA_EXIT_POLICY;
        }
        struct stat st;
        if (stat(resolved, &st) != 0 || !S_ISREG(st.st_mode) || access(resolved, X_OK) != 0) {
            return -ULA_EXIT_ERR;
        }
        if ((st.st_mode & (S_ISUID | S_ISGID)) != 0) {
            return -ULA_EXIT_POLICY;
        }
        snprintf(out, out_sz, "%s", resolved);
        return 0;
    }

    if (is_denied_binary(app)) {
        return -ULA_EXIT_POLICY;
    }

    static const char *const dirs[] = { "/usr/bin", "/usr/local/bin", "/bin", NULL };
    for (size_t i = 0; dirs[i] != NULL; i++) {
        char cand[PATH_MAX];
        snprintf(cand, sizeof(cand), "%s/%s", dirs[i], app);
        char resolved[PATH_MAX];
        if (!realpath(cand, resolved)) {
            continue;
        }
        if (!is_safe_bin_prefix(resolved, 1)) {
            continue;
        }
        char res_copy[PATH_MAX];
        snprintf(res_copy, sizeof(res_copy), "%s", resolved);
        if (is_denied_binary(basename(res_copy))) {
            return -ULA_EXIT_POLICY;
        }
        struct stat st;
        if (stat(resolved, &st) == 0 && S_ISREG(st.st_mode) &&
            (st.st_mode & (S_ISUID | S_ISGID)) == 0 && access(resolved, X_OK) == 0) {
            snprintf(out, out_sz, "%s", resolved);
            return 0;
        }
    }
    return -ULA_EXIT_ERR;
}

static int cmd_list(void) {
    char seen[40][64];
    int n_seen = 0;

    static const char *const common_bins[] = {
        "kitty", "xterm", "alacritty", "dmenu_run", "rofi",
        "firefox", "chromium", "pavucontrol", "nm-connection-editor", "thunar", "pcmanfm", NULL
    };
    printf("APP_LIST:\n");
    for (size_t i = 0; common_bins[i] != NULL && n_seen < 40; i++) {
        char resolved[PATH_MAX];
        if (resolve_app_path(common_bins[i], resolved, sizeof(resolved)) == 0) {
            snprintf(seen[n_seen++], 64, "%s", common_bins[i]);
            printf("APP name=%s exec=%s\n", common_bins[i], resolved);
        }
    }

    DIR *d = opendir("/usr/share/applications");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && n_seen < 40) {
            size_t len = strlen(ent->d_name);
            if (len < 9 || strcmp(ent->d_name + len - 8, ".desktop") != 0) continue;
            char fpath[512];
            snprintf(fpath, sizeof(fpath), "/usr/share/applications/%.255s", ent->d_name);
            FILE *f = fopen(fpath, "r");
            if (!f) continue;

            char name[96] = "", exec_tok[128] = "";
            char line[512];
            int hidden = 0;
            while (fgets(line, sizeof(line), f)) {
                size_t l = strlen(line);
                while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
                if (strncmp(line, "NoDisplay=true", 14) == 0 || strncmp(line, "Hidden=true", 11) == 0) {
                    hidden = 1;
                    break;
                }
                if (name[0] == '\0' && strncmp(line, "Name=", 5) == 0) {
                    snprintf(name, sizeof(name), "%.95s", line + 5);
                } else if (exec_tok[0] == '\0' && strncmp(line, "Exec=", 5) == 0) {
                    char *sp = line + 5;
                    while (*sp == ' ') sp++;
                    size_t k = 0;
                    while (sp[k] && sp[k] != ' ' && k + 1 < sizeof(exec_tok)) {
                        exec_tok[k] = sp[k];
                        k++;
                    }
                    exec_tok[k] = '\0';
                }
            }
            fclose(f);
            if (hidden || exec_tok[0] == '\0') continue;

            char exec_copy[128];
            snprintf(exec_copy, sizeof(exec_copy), "%.127s", exec_tok);
            const char *bname = basename(exec_copy);
            int dup = 0;
            for (int j = 0; j < n_seen; j++) {
                if (strcmp(seen[j], bname) == 0) {
                    dup = 1;
                    break;
                }
            }
            if (dup) continue;

            char resolved[PATH_MAX];
            if (resolve_app_path(exec_tok, resolved, sizeof(resolved)) == 0) {
                snprintf(seen[n_seen++], 64, "%.63s", bname);
                printf("APP name=\"%s\" bin=%s exec=%s\n", name[0] ? name : bname, bname, resolved);
            }
        }
        closedir(d);
    }
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *arg_disp = NULL;
    int dry_run = 0;
    int idx = 1;

    while (idx < argc && strncmp(argv[idx], "--", 2) == 0) {
        if (strcmp(argv[idx], "--display") == 0) {
            if (idx + 1 >= argc) return ULA_EXIT_USAGE;
            arg_disp = argv[idx + 1];
            idx += 2;
        } else if (strcmp(argv[idx], "--dry-run") == 0) {
            dry_run = 1;
            idx++;
        } else {
            break;
        }
    }

    if (arg_disp && !is_allowed_display(arg_disp)) {
        fprintf(stderr, "SECURITY_DENY: display '%s' blocked (only :99 or 127.0.0.1:99 allowed)\n", arg_disp);
        return ULA_EXIT_POLICY;
    }
    const char *env_disp = getenv("DISPLAY");
    if (env_disp && env_disp[0] != '\0' && !is_allowed_display(env_disp)) {
        fprintf(stderr, "SECURITY_DENY: DISPLAY='%s' blocked (only :99 or 127.0.0.1:99 allowed)\n", env_disp);
        return ULA_EXIT_POLICY;
    }

    if (idx >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    if (strcmp(argv[idx], "list") == 0) {
        return cmd_list();
    }

    if (strcmp(argv[idx], "run") != 0 || idx + 1 >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *app = argv[idx + 1];
    char resolved[PATH_MAX];
    int r = resolve_app_path(app, resolved, sizeof(resolved));
    if (r == -ULA_EXIT_POLICY) {
        fprintf(stderr, "SECURITY_DENY: binary '%s' blocked by ula-launch policy\n", app);
        return ULA_EXIT_POLICY;
    }
    if (r != 0) {
        fprintf(stderr, "Executable not found or denied: %s\n", app);
        return ULA_EXIT_ERR;
    }

    int arg_start = idx + 2;
    if (arg_start < argc && strcmp(argv[arg_start], "--") == 0) {
        arg_start++;
    }
    if (argc - arg_start > 16) {
        fprintf(stderr, "Too many launch arguments (max 16)\n");
        return ULA_EXIT_USAGE;
    }

    char *child_argv[18];
    child_argv[0] = resolved;
    int ca = 1;
    for (int i = arg_start; i < argc; i++) {
        if (ula_has_shell_metachars(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: shell metacharacters blocked in launch arg\n");
            return ULA_EXIT_POLICY;
        }
        child_argv[ca++] = argv[i];
    }
    child_argv[ca] = NULL;

    const char *eff_disp = arg_disp ? arg_disp : (env_disp && env_disp[0] ? env_disp : ":99");
    if (dry_run) {
        printf("LAUNCH_DRYRUN app=%s path=%s display=%s\n", app, resolved, eff_disp);
        return ULA_EXIT_OK;
    }

    char disp_env[64];
    snprintf(disp_env, sizeof(disp_env), "DISPLAY=%.48s", eff_disp);
    const char *home_val = getenv("HOME");
    char home_env[256];
    snprintf(home_env, sizeof(home_env), "HOME=%.240s", (home_val && home_val[0]) ? home_val : "/home/ula");
    /* Xvfb :99 requires the MIT-MAGIC-COOKIE file written by ula-x11-session. */
    const char *xauth_val = getenv("XAUTHORITY");
    char xauth_env[256];
    int has_xauth = xauth_val && xauth_val[0] == '/' && strlen(xauth_val) < 230 &&
                    !ula_has_path_traversal(xauth_val);
    if (has_xauth) {
        snprintf(xauth_env, sizeof(xauth_env), "XAUTHORITY=%s", xauth_val);
    }
    const char *xdg_val = getenv("XDG_RUNTIME_DIR");
    char xdg_env[256];
    if (xdg_val && xdg_val[0]) {
        snprintf(xdg_env, sizeof(xdg_env), "XDG_RUNTIME_DIR=%.230s", xdg_val);
    }

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "fork failed: %s\n", strerror(errno));
        return ULA_EXIT_ERR;
    }
    if (pid == 0) {
        (void)setsid();
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        const char *envp[7];
        int ei = 0;
        envp[ei++] = disp_env;
        envp[ei++] = "PATH=/usr/local/bin:/usr/bin:/bin";
        envp[ei++] = home_env;
        envp[ei++] = "TERM=xterm-256color";
        if (has_xauth) {
            envp[ei++] = xauth_env;
        }
        if (xdg_val && xdg_val[0]) {
            envp[ei++] = xdg_env;
        }
        envp[ei] = NULL;
        execve(resolved, child_argv, (char *const *)envp);
        _exit(127);
    }

    struct timespec ts = { 0, 150000000L };
    nanosleep(&ts, NULL);
    int st = 0;
    pid_t w = waitpid(pid, &st, WNOHANG);
    if (w > 0) {
        int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
        if (rc != 0) {
            fprintf(stderr, "LAUNCH_ERR app=%s path=%s exit=%d\n", app, resolved, rc);
            return ULA_EXIT_ERR;
        }
    }

    printf("LAUNCH_OK app=%s path=%s pid=%ld display=%s\n", app, resolved, (long)pid, eff_disp);
    return ULA_EXIT_OK;
}
