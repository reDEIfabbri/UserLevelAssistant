#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-etc-snapshot commit --reason <slug>\n"
        "  ula-etc-snapshot list [--limit <1..50>]\n"
        "  ula-etc-snapshot diff <commit-hash> [--file <path>]\n"
        "  ula-etc-snapshot rollback <commit-hash> [--file <path>]\n");
}

/* --file arguments are relative to /etc; patterns are matched against
 * "/<path>" so "/NetworkManager/..." also catches "NetworkManager/...". */
static int is_layer5_excluded_file(const char *rel) {
    if (!rel) return 0;
    char path[1024];
    snprintf(path, sizeof(path), "%s%s", rel[0] == '/' ? "" : "/", rel);
    static const char *const patterns[] = {
        "/shadow", "/gshadow", "/sudoers", "/polkit-1/", "/ula/",
        "/ssl/private/", "/NetworkManager/system-connections/",
        "/wpa_supplicant", "/iwd/",
        "/wireguard/", "ssh_host_", ".key", ".psk",
        ".pwd.lock", ".lock", "/pacman.d/gnupg/", "/credstore",
        "/cryptsetup-keys.d/", "/libvirt/secrets/", "/refind.d/keys/",
        "/samba/private/", "/davfs2/certs/private/", "/cups/ssl/",
        "/audit/", "/cni/net.d/", "/multipath/", NULL
    };
    for (size_t i = 0; patterns[i] != NULL; i++) {
        if (strstr(path, patterns[i]) != NULL) return 1;
    }
    return 0;
}

/* ---- Wi-Fi profile backups ---------------------------------------------
 * Wi-Fi profiles hold secrets resolved by ula-etc-patch, so they are never
 * committed to git (every rotation would stay in history forever). To keep
 * task rollback working, each commit copies them into
 * <git_dir>/ula-profile-backups/<full-hash>/ (inside the 0700 root git dir);
 * only the newest PROFILE_BACKUPS_KEPT snapshots keep a copy. */

#define PROFILE_BACKUPS_KEPT 10

static const char *const profile_dirs[] = {
    "wpa_supplicant", "NetworkManager/system-connections", "iwd", NULL
};

static int is_wifi_profile(const char *rel) {
    if (strcmp(rel, "wpa_supplicant.conf") == 0) return 1;
    for (size_t i = 0; profile_dirs[i]; i++) {
        size_t n = strlen(profile_dirs[i]);
        if (strncmp(rel, profile_dirs[i], n) == 0 && rel[n] == '/' && rel[n + 1] != '\0' &&
            strchr(rel + n + 1, '/') == NULL) {
            return 1;
        }
    }
    return 0;
}

static int copy_regular(const char *src, const char *dst) {
    int in = open(src, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (in < 0) return -1;
    struct stat st;
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(in);
        return -1;
    }
    char tmp[1200];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (out < 0) {
        close(in);
        return -1;
    }
    char buf[8192];
    ssize_t n;
    int rc = 0;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        if (write(out, buf, (size_t)n) != n) {
            rc = -1;
            break;
        }
    }
    if (n < 0) rc = -1;
    if (fchmod(out, 0600) != 0) rc = -1;
    if (close(out) != 0) rc = -1;
    close(in);
    if (rc == 0 && rename(tmp, dst) != 0) rc = -1;
    if (rc != 0) unlink(tmp);
    return rc;
}

static int rm_entry(const char *path, const struct stat *sb, int flag, struct FTW *ftw) {
    (void)sb; (void)flag; (void)ftw;
    return remove(path);
}

static void prune_profile_backups(const char *root) {
    char names[64][48];
    struct timespec mtimes[64];
    int n = 0;
    DIR *d = opendir(root);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < 64) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(names[0])) continue;
        char p[1024];
        struct stat st;
        snprintf(p, sizeof(p), "%s/%s", root, e->d_name);
        if (lstat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(names[n], sizeof(names[n]), "%s", e->d_name);
        mtimes[n++] = st.st_mtim;
    }
    closedir(d);
    while (n > PROFILE_BACKUPS_KEPT) {
        int oldest = 0;
        for (int i = 1; i < n; i++) {
            if (mtimes[i].tv_sec < mtimes[oldest].tv_sec ||
                (mtimes[i].tv_sec == mtimes[oldest].tv_sec && mtimes[i].tv_nsec < mtimes[oldest].tv_nsec)) {
                oldest = i;
            }
        }
        char p[1024];
        snprintf(p, sizeof(p), "%s/%s", root, names[oldest]);
        (void)nftw(p, rm_entry, 8, FTW_DEPTH | FTW_PHYS);
        names[oldest][0] = '\0';
        mtimes[oldest] = mtimes[n - 1];
        memcpy(names[oldest], names[n - 1], sizeof(names[0]));
        n--;
    }
}

/* Copies the current Wi-Fi profiles into <git_dir>/ula-profile-backups/<hash>/.
 * A file missing from the backup did not exist at that snapshot. */
static int backup_profiles(const char *git_dir, const char *work_tree, const char *hash) {
    char root[600], dir[700], sub[900], src[1100], dst[1400];
    snprintf(root, sizeof(root), "%s/ula-profile-backups", git_dir);
    (void)mkdir(root, 0700);
    snprintf(dir, sizeof(dir), "%s/%s", root, hash);
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) return -1;
    int rc = 0;
    snprintf(src, sizeof(src), "%s/wpa_supplicant.conf", work_tree);
    snprintf(dst, sizeof(dst), "%s/wpa_supplicant.conf", dir);
    if (access(src, F_OK) == 0 && copy_regular(src, dst) != 0) rc = -1;
    for (size_t i = 0; profile_dirs[i]; i++) {
        snprintf(src, sizeof(src), "%s/%s", work_tree, profile_dirs[i]);
        DIR *d = opendir(src);
        if (!d) continue;
        snprintf(sub, sizeof(sub), "%s/%s", dir, profile_dirs[i]);
        /* NetworkManager/system-connections needs its parent first. */
        char parent[900];
        snprintf(parent, sizeof(parent), "%s", sub);
        char *slash = strrchr(parent, '/');
        if (slash && strchr(profile_dirs[i], '/')) {
            *slash = '\0';
            (void)mkdir(parent, 0700);
        }
        (void)mkdir(sub, 0700);
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char f[1400];
            struct stat st;
            int fl = snprintf(f, sizeof(f), "%s/%s", src, e->d_name);
            if (fl < 0 || (size_t)fl >= sizeof(f)) continue;
            if (lstat(f, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            int dl = snprintf(dst, sizeof(dst), "%s/%s", sub, e->d_name);
            if (dl < 0 || (size_t)dl >= sizeof(dst)) {
                rc = -1;
                continue;
            }
            if (copy_regular(f, dst) != 0) rc = -1;
        }
        closedir(d);
    }
    prune_profile_backups(root);
    return rc;
}

static int valid_hash(const char *h) {
    if (!h) return 0;
    size_t l = strlen(h);
    if (l < 7 || l > 40) return 0;
    for (size_t i = 0; i < l; i++) {
        if (!isxdigit((unsigned char)h[i])) return 0;
    }
    return 1;
}

static int sanitize_slug(const char *in, char *out, size_t out_sz) {
    if (!in || !out || out_sz < 2) return 0;
    size_t j = 0;
    int last_dash = 1;
    for (const char *p = in; *p != '\0' && j + 1 < out_sz && j < 64; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '_' || c == '-') {
            out[j++] = (char)c;
            last_dash = (c == '-');
        } else if (!last_dash) {
            out[j++] = '-';
            last_dash = 1;
        }
    }
    while (j > 0 && out[j - 1] == '-') {
        j--;
    }
    out[j] = '\0';
    return j > 0;
}

static int run_git(const char *git_dir, const char *work_tree, char *const extra_args[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        char *argv_buf[24];
        int k = 0;
        argv_buf[k++] = "/usr/bin/git";
        argv_buf[k++] = "--git-dir";
        argv_buf[k++] = (char *)git_dir;
        if (work_tree) {
            argv_buf[k++] = "--work-tree";
            argv_buf[k++] = (char *)work_tree;
        }
        for (int i = 0; extra_args[i] != NULL && k < 23; i++) {
            argv_buf[k++] = extra_args[i];
        }
        argv_buf[k] = NULL;
        execv("/usr/bin/git", argv_buf);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int run_git_capture(const char *git_dir, const char *work_tree, char *const extra_args[], char *out, size_t out_sz) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        char *argv_buf[24];
        int k = 0;
        argv_buf[k++] = "/usr/bin/git";
        argv_buf[k++] = "--git-dir";
        argv_buf[k++] = (char *)git_dir;
        if (work_tree) {
            argv_buf[k++] = "--work-tree";
            argv_buf[k++] = (char *)work_tree;
        }
        for (int i = 0; extra_args[i] != NULL && k < 23; i++) {
            argv_buf[k++] = extra_args[i];
        }
        argv_buf[k] = NULL;
        execv("/usr/bin/git", argv_buf);
        _exit(127);
    }
    close(pfd[1]);
    size_t pos = 0;
    while (pos + 1 < out_sz) {
        ssize_t n = read(pfd[0], out + pos, out_sz - 1 - pos);
        if (n <= 0) break;
        pos += (size_t)n;
    }
    out[pos] = '\0';
    close(pfd[0]);
    while (pos > 0 && (out[pos - 1] == '\n' || out[pos - 1] == '\r' || out[pos - 1] == ' ')) {
        out[--pos] = '\0';
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void ensure_layer5_exclude(const char *git_dir) {
    char excl_dir[512], excl_file[512];
    snprintf(excl_dir, sizeof(excl_dir), "%s/info", git_dir);
    mkdir(excl_dir, 0700);
    snprintf(excl_file, sizeof(excl_file), "%s/info/exclude", git_dir);
    FILE *f = fopen(excl_file, "w");
    if (!f) return;
    fprintf(f,
        "shadow*\ngshadow*\nsecurity/opasswd\nsudoers*\npolkit-1/*\n"
        "ula/*\nssl/private/*\nletsencrypt/\nssh/ssh_host_*_key*\n"
        "wireguard/*.key\nNetworkManager/system-connections/*\n*.key\n*.psk\n"
        "wpa_supplicant.conf\nwpa_supplicant/\niwd/\n"
        ".pwd.lock\n*.lock\nld.so.cache\nudev/hwdb.bin\n"
        "pacman.d/gnupg/*\ncredstore*\ncryptsetup-keys.d/*\nlibvirt/secrets/*\n"
        "refind.d/keys/*\nsamba/private/*\ndavfs2/certs/private/*\ncups/ssl/*\n"
        "audit/*\ncni/net.d/*\nmultipath/*\n");
    fclose(f);
}

/* Restores a Wi-Fi profile from the backup of snapshot <hash>: copies it
 * back (mode 0600) or, if it did not exist then, removes it. */
static int rollback_profile(const char *git_dir, const char *work_tree, const char *hash, const char *rel) {
    char spec[80], full[64] = {0};
    snprintf(spec, sizeof(spec), "%s^{commit}", hash);
    char *args[] = { "rev-parse", "--verify", "-q", spec, NULL };
    if (run_git_capture(git_dir, NULL, args, full, sizeof(full)) != 0 || !valid_hash(full)) {
        fprintf(stderr, "ula-etc-snapshot: unknown snapshot %s\n", hash);
        return ULA_EXIT_ERR;
    }
    char dir[700], src[1100], dst[1100];
    snprintf(dir, sizeof(dir), "%s/ula-profile-backups/%s", git_dir, full);
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "ula-etc-snapshot: no Wi-Fi profile backup for %s (only the newest %d snapshots keep one); "
                        "re-apply an earlier sanitized template with ula-etc-patch instead\n", hash, PROFILE_BACKUPS_KEPT);
        return ULA_EXIT_ERR;
    }
    snprintf(src, sizeof(src), "%s/%s", dir, rel);
    snprintf(dst, sizeof(dst), "%s/%s", work_tree, rel);
    if (lstat(src, &st) == 0) {
        if (!S_ISREG(st.st_mode) || copy_regular(src, dst) != 0) return ULA_EXIT_ERR;
    } else if (unlink(dst) != 0 && errno != ENOENT) {
        return ULA_EXIT_ERR;
    }
    printf("SNAPSHOT_OK action=rollback hash=%s file=%s source=profile_backup\n", hash, rel);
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

    const char *git_dir = "/var/lib/ula/config-history.git";
    const char *work_tree = "/etc";
    if (geteuid() != 0) {
        const char *tg = getenv("ULA_GIT_DIR");
        const char *te = getenv("ULA_ETC_ROOT");
        if (tg && tg[0] != '\0') git_dir = tg;
        if (te && te[0] != '\0') work_tree = te;
    }

    const char *sub = argv[1];

    if (strcmp(sub, "commit") == 0) {
        char raw_reason[256] = "manual";
        if (argc >= 4 && strcmp(argv[2], "--reason") == 0) {
            raw_reason[0] = '\0';
            for (int i = 3; i < argc; i++) {
                if (i > 3 && strlen(raw_reason) + 2 < sizeof(raw_reason)) {
                    strcat(raw_reason, "-");
                }
                strncat(raw_reason, argv[i], sizeof(raw_reason) - strlen(raw_reason) - 1);
            }
        }
        char reason[68];
        if (!sanitize_slug(raw_reason, reason, sizeof(reason))) return ULA_EXIT_USAGE;

        char head_path[512];
        snprintf(head_path, sizeof(head_path), "%s/HEAD", git_dir);
        if (access(head_path, F_OK) != 0) {
            (void)mkdir(git_dir, 0700);
            char *init_args[] = { "init", "--bare", "--quiet", NULL };
            if (run_git(git_dir, NULL, init_args) != 0) return ULA_EXIT_UNAVAIL;
            char *cfg1[] = { "config", "user.name", "ula-snapshot", NULL };
            char *cfg2[] = { "config", "user.email", "ula@localhost", NULL };
            char *cfg3[] = { "config", "core.bare", "false", NULL };
            (void)run_git(git_dir, NULL, cfg1);
            (void)run_git(git_dir, NULL, cfg2);
            (void)run_git(git_dir, NULL, cfg3);
        }
        ensure_layer5_exclude(git_dir);
        /* Wi-Fi profiles hold resolved secrets (ula-etc-patch injects them).
         * Excludes do not untrack files an older snapshot already added, so
         * drop them from the index explicitly; otherwise each secret rotation
         * would leave the old value in history. Their sanitized templates
         * stay in the task's patches/ directory for re-applying. */
        char *untrack_args[] = { "rm", "-r", "-q", "--cached", "--ignore-unmatch", "--",
                                 "wpa_supplicant.conf", "wpa_supplicant", "iwd",
                                 "NetworkManager/system-connections", NULL };
        (void)run_git(git_dir, work_tree, untrack_args);

        char *add_args[] = { "add", "-A", "--ignore-errors", NULL };
        (void)run_git(git_dir, work_tree, add_args);

        char msg[128];
        snprintf(msg, sizeof(msg), "ula-snapshot: %s", reason);
        char *commit_args[] = { "commit", "--allow-empty", "-q", "-m", msg, NULL };
        if (run_git(git_dir, work_tree, commit_args) != 0) {
            return ULA_EXIT_ERR;
        }
        char full_hash[64] = {0};
        char *full_args[] = { "rev-parse", "HEAD", NULL };
        if (run_git_capture(git_dir, NULL, full_args, full_hash, sizeof(full_hash)) != 0 ||
            !valid_hash(full_hash) || backup_profiles(git_dir, work_tree, full_hash) != 0) {
            fprintf(stderr, "ula-etc-snapshot: could not back up Wi-Fi profiles\n");
            return ULA_EXIT_ERR;
        }
        char hash_buf[64] = {0};
        char *rev_args[] = { "rev-parse", "--short", "HEAD", NULL };
        if (run_git_capture(git_dir, NULL, rev_args, hash_buf, sizeof(hash_buf)) == 0 && hash_buf[0] != '\0') {
            printf("SNAPSHOT_OK action=commit reason=%s hash=%s exclude=layer5_active\n", reason, hash_buf);
        } else {
            printf("SNAPSHOT_OK action=commit reason=%s exclude=layer5_active\n", reason);
        }
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "list") == 0) {
        char head_path[512];
        snprintf(head_path, sizeof(head_path), "%s/HEAD", git_dir);
        if (access(head_path, F_OK) != 0) {
            printf("SNAPSHOT_EMPTY dir=%s (no snapshots committed yet)\n", git_dir);
            return ULA_EXIT_OK;
        }
        char rev_buf[64] = {0};
        char *rev_args[] = { "rev-parse", "--verify", "-q", "HEAD", NULL };
        if (run_git_capture(git_dir, NULL, rev_args, rev_buf, sizeof(rev_buf)) != 0 || rev_buf[0] == '\0') {
            printf("SNAPSHOT_EMPTY dir=%s (no snapshots committed yet)\n", git_dir);
            return ULA_EXIT_OK;
        }
        char *log_args[] = { "log", "--oneline", "-n", "20", NULL };
        return (run_git(git_dir, NULL, log_args) == 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }

    if (strcmp(sub, "diff") == 0 || strcmp(sub, "rollback") == 0) {
        if (argc < 3 || !valid_hash(argv[2])) return ULA_EXIT_USAGE;
        const char *file = NULL;
        if (argc >= 5 && strcmp(argv[3], "--file") == 0) {
            file = argv[4];
            if (ula_has_path_traversal(file)) {
                fprintf(stderr, "SECURITY_DENY: path traversal in '%s'\n", file);
                return ULA_EXIT_POLICY;
            }
            if (strcmp(sub, "rollback") == 0 && is_wifi_profile(file)) {
                return rollback_profile(git_dir, work_tree, argv[2], file);
            }
            if (is_layer5_excluded_file(file)) {
                fprintf(stderr, "SECURITY_DENY: secret/excluded file '%s' blocked from %s\n", file, sub);
                return ULA_EXIT_POLICY;
            }
        }
        if (strcmp(sub, "diff") == 0) {
            char *d_args[] = { "show", "--stat", (char *)argv[2], NULL };
            return (run_git(git_dir, work_tree, d_args) == 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
        } else {
            if (!file) {
                fprintf(stderr, "Specify --file <relative-path> for safe rollback\n");
                return ULA_EXIT_USAGE;
            }
            char *r_args[] = { "checkout", (char *)argv[2], "--", (char *)file, NULL };
            if (run_git(git_dir, work_tree, r_args) != 0) {
                char commit_spec[80], blob_spec[560], rev_buf[64] = {0};
                snprintf(commit_spec, sizeof(commit_spec), "%s^{commit}", argv[2]);
                char *chk_commit[] = { "rev-parse", "--verify", "-q", commit_spec, NULL };
                if (run_git_capture(git_dir, NULL, chk_commit, rev_buf, sizeof(rev_buf)) != 0 || rev_buf[0] == '\0') {
                    return ULA_EXIT_ERR;
                }
                snprintf(blob_spec, sizeof(blob_spec), "%s:%s", argv[2], file);
                char *chk_blob[] = { "cat-file", "-e", blob_spec, NULL };
                if (run_git(git_dir, NULL, chk_blob) == 0) {
                    return ULA_EXIT_ERR;
                }
                char full_path[1024];
                snprintf(full_path, sizeof(full_path), "%s/%s", work_tree, file);
                if (unlink(full_path) != 0 && errno != ENOENT) {
                    return ULA_EXIT_ERR;
                }
                /* --cached: without it git also deletes the folder when it is
                 * empty now, e.g. the distribution's /etc/systemd/network. */
                char *rm_args[] = { "rm", "--cached", "-f", "--ignore-unmatch", "-q", "--", (char *)file, NULL };
                (void)run_git(git_dir, work_tree, rm_args);
            }
            printf("SNAPSHOT_OK action=rollback hash=%s file=%s\n", argv[2], file);
            return ULA_EXIT_OK;
        }
    }

    print_usage();
    return ULA_EXIT_USAGE;
}
