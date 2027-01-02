#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <linux/landlock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif
#ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#endif
#ifndef LANDLOCK_ACCESS_FS_IOCTL_DEV
#define LANDLOCK_ACCESS_FS_IOCTL_DEV (1ULL << 15)
#endif

#define ULA_FS_MAX_READ_BYTES  (64 * 1024)
#define ULA_FS_MAX_READ_LINES  400
#define ULA_FS_MAX_WRITE_BYTES (1024 * 1024)
#define ULA_FS_MAX_COPY_BYTES  (4 * 1024 * 1024)

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-fs map [--kv] [dir]\n"
        "  ula-fs ls [-a] [-l] [-R] <dir>\n"
        "  ula-fs find <dir> [--name <pattern>] [--max <N>]\n"
        "  ula-fs stat <path>\n"
        "  ula-fs read <file> [--lines <start:end>]\n"
        "  ula-fs mkdir [-p] <dir>\n"
        "  ula-fs write <file> <content>\n"
        "  ula-fs append <file> <content>\n"
        "  ula-fs cp <src> <dst>\n"
        "  ula-fs mv <src> <dst>\n"
        "  ula-fs rm <path>\n"
        "  ula-fs symlink <target> <linkpath>\n"
        "  ula-fs hardlink <src> <dst>\n");
}

static int path_under_prefix(const char *path, const char *prefix) {
    if (!path || !prefix || prefix[0] == '\0') return 0;
    size_t plen = strlen(prefix);
    while (plen > 1 && prefix[plen - 1] == '/') {
        plen--;
    }
    if (plen == 1 && prefix[0] == '/') {
        return path[0] == '/';
    }
    if (strncmp(path, prefix, plen) != 0) {
        return 0;
    }
    return path[plen] == '\0' || path[plen] == '/';
}

static int has_suffix_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    if (sl < xl) return 0;
    return strcasecmp(s + sl - xl, suffix) == 0;
}

static const char *get_custom_write_root(void) {
    const char *r = getenv("ULA_FS_WRITE_ROOT");
    if (r && r[0] == '/' && !ula_has_path_traversal(r)) {
        return r;
    }
    return NULL;
}

static int is_in_write_root_lexical(const char *path) {
    if (!path || path[0] != '/' || ula_has_path_traversal(path)) {
        return 0;
    }
    if (path_under_prefix(path, "/home/ula") || path_under_prefix(path, "/tmp/ula-work")) {
        return 1;
    }
    const char *custom = get_custom_write_root();
    if (custom && path_under_prefix(path, custom)) {
        return 1;
    }
    return 0;
}

static int resolve_canonical_prefix_match(const char *raw_prefix, const char *resolved_path) {
    char resolved_pref[4096];
    if (realpath(raw_prefix, resolved_pref) != NULL) {
        if (path_under_prefix(resolved_path, resolved_pref)) {
            return 1;
        }
    }
    return path_under_prefix(resolved_path, raw_prefix);
}

static int is_in_write_root_resolved(const char *resolved_path) {
    if (!resolved_path || resolved_path[0] != '/') return 0;
    if (resolve_canonical_prefix_match("/home/ula", resolved_path)) return 1;
    if (resolve_canonical_prefix_match("/tmp/ula-work", resolved_path)) return 1;
    const char *custom = get_custom_write_root();
    if (custom && resolve_canonical_prefix_match(custom, resolved_path)) return 1;
    return 0;
}

static int check_single_layer1_path(const char *p) {
    if (!p || p[0] != '/' || ula_has_path_traversal(p)) {
        return 1;
    }

    /* Protected /etc and root secret files */
    if (strncmp(p, "/etc/shadow", 11) == 0 ||
        strncmp(p, "/etc/gshadow", 12) == 0 ||
        strncmp(p, "/etc/sudoers", 12) == 0 ||
        path_under_prefix(p, "/etc/security") ||
        path_under_prefix(p, "/etc/polkit-1") ||
        path_under_prefix(p, "/etc/pam.d") ||
        path_under_prefix(p, "/etc/ula") ||
        path_under_prefix(p, "/etc/ssl/private") ||
        path_under_prefix(p, "/etc/letsencrypt/live") ||
        path_under_prefix(p, "/etc/letsencrypt/archive") ||
        path_under_prefix(p, "/etc/wireguard")) {
        return 1;
    }

    if (strncmp(p, "/etc/ssh/ssh_host_", 18) == 0 && !has_suffix_ci(p, ".pub")) {
        return 1;
    }

    if (path_under_prefix(p, "/etc/NetworkManager/system-connections") ||
        path_under_prefix(p, "/var/lib/iwd") ||
        path_under_prefix(p, "/var/lib/ula-net") ||
        path_under_prefix(p, "/root")) {
        return 1;
    }

    /* Block human /home/<other-user> directories outside ULA workspaces */
    if (strcmp(p, "/home") == 0 || path_under_prefix(p, "/home")) {
        const char *custom = get_custom_write_root();
        int in_custom = (custom && path_under_prefix(p, custom));
        if (!path_under_prefix(p, "/home/ula") && !in_custom) {
            return 1;
        }
    }

    /* Block process memory, kcore, raw kernel memory, and raw block devices */
    if (strcmp(p, "/proc/kcore") == 0 ||
        strcmp(p, "/dev/mem") == 0 ||
        strcmp(p, "/dev/kmem") == 0 ||
        strcmp(p, "/dev/port") == 0 ||
        strncmp(p, "/dev/sd", 7) == 0 ||
        strncmp(p, "/dev/nvme", 9) == 0 ||
        strncmp(p, "/dev/vd", 7) == 0 ||
        strncmp(p, "/dev/hd", 7) == 0 ||
        strncmp(p, "/dev/mmcblk", 11) == 0 ||
        path_under_prefix(p, "/dev/mapper")) {
        return 1;
    }
    if (path_under_prefix(p, "/proc") &&
        (has_suffix_ci(p, "/mem") || has_suffix_ci(p, "/environ") ||
         has_suffix_ci(p, "/auxv") || has_suffix_ci(p, "/maps"))) {
        return 1;
    }

    /* Sensitive credential directories & files anywhere */
    if (strstr(p, "/.ssh") != NULL ||
        strstr(p, "/.gnupg") != NULL ||
        strstr(p, "/.aws") != NULL ||
        strstr(p, "/.kube") != NULL ||
        strstr(p, "/.netrc") != NULL ||
        strstr(p, "/.git-credentials") != NULL ||
        strcmp(p, "/.env") == 0 ||
        has_suffix_ci(p, "/.env") ||
        has_suffix_ci(p, "/secrets.vault") ||
        has_suffix_ci(p, "/audit.jsonl") ||
        has_suffix_ci(p, ".key") ||
        has_suffix_ci(p, ".psk")) {
        return 1;
    }

    const char *slash = strrchr(p, '/');
    const char *base = slash ? (slash + 1) : p;
    if (has_suffix_ci(base, ".pem") && strcasestr(base, "priv") != NULL) {
        return 1;
    }

    return 0;
}

static int is_layer1_denied(const char *path) {
    if (check_single_layer1_path(path)) {
        return 1;
    }

    /* Resolve path or its parent directory via realpath to catch symlink escapes */
    char resolved[4096];
    if (realpath(path, resolved) != NULL) {
        if (check_single_layer1_path(resolved)) {
            return 1;
        }
    } else {
        char dup_buf[4096];
        snprintf(dup_buf, sizeof(dup_buf), "%s", path);
        char *parent = dirname(dup_buf);
        if (parent && realpath(parent, resolved) != NULL) {
            if (check_single_layer1_path(resolved)) {
                return 1;
            }
        }
    }
    return 0;
}

static int same_clean_path(const char *a, const char *b) {
    if (!a || !b) return 0;
    size_t la = strlen(a), lb = strlen(b);
    while (la > 1 && a[la - 1] == '/') la--;
    while (lb > 1 && b[lb - 1] == '/') lb--;
    return la == lb && strncmp(a, b, la) == 0;
}

static int is_exact_write_root(const char *path) {
    if (!path) return 0;
    const char *custom = get_custom_write_root();
    if (same_clean_path(path, "/home/ula")) return 1;
    if (same_clean_path(path, "/tmp/ula-work")) return 1;
    if (custom && same_clean_path(path, custom)) return 1;
    return 0;
}

static int validate_parent_in_write_root(const char *path) {
    if (!is_in_write_root_lexical(path) || is_layer1_denied(path)) {
        return 0;
    }
    char parent_dup[4096];
    snprintf(parent_dup, sizeof(parent_dup), "%s", path);
    char *parent = dirname(parent_dup);
    char resolved_parent[4096];
    if (!realpath(parent, resolved_parent) || !is_in_write_root_resolved(resolved_parent)) {
        return 0;
    }
    return 1;
}

static int validate_writable_dest(const char *path, int create_parents) {
    if (!is_in_write_root_lexical(path)) {
        fprintf(stderr, "SECURITY_DENY: write destination '%s' must reside inside /home/ula, /tmp/ula-work, or $ULA_FS_WRITE_ROOT\n",
                path ? path : "(null)");
        return 0;
    }
    if (is_layer1_denied(path)) {
        fprintf(stderr, "SECURITY_DENY: protected path '%s' blocked\n", path);
        return 0;
    }

    /* Walk from root prefix forward so every existing intermediate dir is checked */
    char matched_root[4096] = "";
    const char *custom = get_custom_write_root();
    if (custom && path_under_prefix(path, custom)) {
        snprintf(matched_root, sizeof(matched_root), "%s", custom);
    } else if (path_under_prefix(path, "/home/ula")) {
        snprintf(matched_root, sizeof(matched_root), "/home/ula");
    } else {
        snprintf(matched_root, sizeof(matched_root), "/tmp/ula-work");
    }

    if (create_parents) {
        /* Ensure parent directories down to dirname(path) */
        char dup[4096];
        snprintf(dup, sizeof(dup), "%s", path);
        char *parent = dirname(dup);
        char cur[4096] = "";
        size_t plen = strlen(parent);
        if (plen >= sizeof(cur)) return 0;

        /* Create matched_root first if it is inside /tmp/ula-work */
        struct stat root_st;
        if (strcmp(matched_root, "/tmp/ula-work") == 0 && lstat(matched_root, &root_st) != 0) {
            if (mkdir(matched_root, 0750) != 0 && errno != EEXIST) {
                fprintf(stderr, "mkdir %s failed: %s\n", matched_root, strerror(errno));
                return 0;
            }
        }

        snprintf(cur, sizeof(cur), "%s", parent);
        for (size_t i = strlen(matched_root); i <= plen; i++) {
            if (cur[i] == '/' || cur[i] == '\0') {
                char saved = cur[i];
                cur[i] = '\0';
                if (cur[0] != '\0') {
                    struct stat st;
                    if (lstat(cur, &st) == 0) {
                        if (S_ISLNK(st.st_mode)) {
                            char rp[4096];
                            if (!realpath(cur, rp) || !is_in_write_root_resolved(rp)) {
                                fprintf(stderr, "SECURITY_DENY: symlink parent '%s' escapes writable root\n", cur);
                                return 0;
                            }
                        } else if (!S_ISDIR(st.st_mode)) {
                            fprintf(stderr, "Not a directory: %s\n", cur);
                            return 0;
                        }
                    } else if (errno == ENOENT) {
                        if (mkdir(cur, 0750) != 0 && errno != EEXIST) {
                            fprintf(stderr, "mkdir %s failed: %s\n", cur, strerror(errno));
                            return 0;
                        }
                    } else {
                        return 0;
                    }
                }
                cur[i] = saved;
            }
        }
    }

    char parent_dup[4096];
    snprintf(parent_dup, sizeof(parent_dup), "%s", path);
    char *parent = dirname(parent_dup);
    char resolved_parent[4096];
    if (!realpath(parent, resolved_parent) || !is_in_write_root_resolved(resolved_parent)) {
        fprintf(stderr, "SECURITY_DENY: destination parent '%s' escapes writable workspace\n", parent ? parent : "(null)");
        return 0;
    }

    struct stat leaf_st;
    if (lstat(path, &leaf_st) == 0 && S_ISLNK(leaf_st.st_mode)) {
        fprintf(stderr, "SECURITY_DENY: refusing to follow destination symlink '%s'\n", path);
        return 0;
    }
    return 1;
}

static int apply_fs_sandbox(void) {
    uint64_t ro = ula_ll_ro_mask();
    uint64_t ws_rw = ula_ll_rw_mask() | LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER;
    const char *custom_rw = get_custom_write_root();
    const char *etc_root = getenv("ULA_ETC_ROOT");

    struct ula_landlock_rule rules[] = {
        { "/etc", ro, 1 },
        { (etc_root && etc_root[0] == '/') ? etc_root : "/etc", ro, 1 },
        { "/boot", ro, 1 },
        { "/usr", ro, 1 },
        { "/lib", ro, 1 },
        { "/lib64", ro, 1 },
        { "/bin", ro, 1 },
        { "/sbin", ro, 1 },
        { "/opt", ro, 1 },
        { "/srv", ro, 1 },
        { "/mnt", ro, 1 },
        { "/var", ro, 1 },
        { "/sys", ro, 1 },
        { "/proc", ro, 1 },
        { "/dev", ro, 1 },
        { "/tmp", ro, 1 },
        { "/run", ro, 1 },
        { "/home/ula", ws_rw, 1 },
        { "/tmp/ula-work", ws_rw, 1 },
        { custom_rw ? custom_rw : "/tmp/ula-work", ws_rw, 1 },
    };

    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return -1;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE) != 0) {
        return -1;
    }
    return 0;
}

struct dir_entry_item {
    char *name;
    struct stat st;
    int have_stat;
    char link_target[512];
};

static int cmp_entry(const void *a, const void *b) {
    const struct dir_entry_item *ea = (const struct dir_entry_item *)a;
    const struct dir_entry_item *eb = (const struct dir_entry_item *)b;
    return strcmp(ea->name, eb->name);
}

static void format_mode(mode_t m, char *out) {
    out[0] = S_ISDIR(m) ? 'd' : (S_ISLNK(m) ? 'l' : (S_ISCHR(m) ? 'c' : (S_ISBLK(m) ? 'b' : (S_ISFIFO(m) ? 'p' : (S_ISSOCK(m) ? 's' : '-')))));
    out[1] = (m & S_IRUSR) ? 'r' : '-';
    out[2] = (m & S_IWUSR) ? 'w' : '-';
    out[3] = (m & S_IXUSR) ? ((m & S_ISUID) ? 's' : 'x') : ((m & S_ISUID) ? 'S' : '-');
    out[4] = (m & S_IRGRP) ? 'r' : '-';
    out[5] = (m & S_IWGRP) ? 'w' : '-';
    out[6] = (m & S_IXGRP) ? ((m & S_ISGID) ? 's' : 'x') : ((m & S_ISGID) ? 'S' : '-');
    out[7] = (m & S_IROTH) ? 'r' : '-';
    out[8] = (m & S_IWOTH) ? 'w' : '-';
    out[9] = (m & S_IXOTH) ? ((m & S_ISVTX) ? 't' : 'x') : ((m & S_ISVTX) ? 'T' : '-');
    out[10] = '\0';
}

static void ls_recursive_walk(const char *dir_path, int depth, int show_all, int long_fmt, int *emitted) {
    if (depth > 4 || *emitted >= 200 || is_layer1_denied(dir_path)) return;
    DIR *d = opendir(dir_path);
    if (!d) return;

    struct dir_entry_item *items = calloc(64, sizeof(*items));
    if (!items) {
        closedir(d);
        return;
    }
    size_t cap = 64, n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (!show_all && de->d_name[0] == '.') continue;
        char full[8192];
        int fw = snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
        if (fw < 0 || (size_t)fw >= sizeof(full) || is_layer1_denied(full)) continue;
        if (n >= cap) {
            cap *= 2;
            struct dir_entry_item *grown = realloc(items, cap * sizeof(*items));
            if (!grown) break;
            items = grown;
        }
        items[n].name = strdup(de->d_name);
        items[n].have_stat = 0;
        items[n].link_target[0] = '\0';
        if (lstat(full, &items[n].st) == 0) {
            items[n].have_stat = 1;
            if (S_ISLNK(items[n].st.st_mode)) {
                ssize_t r = readlink(full, items[n].link_target, sizeof(items[n].link_target) - 1);
                if (r >= 0) items[n].link_target[r] = '\0';
            }
        }
        n++;
    }
    closedir(d);

    qsort(items, n, sizeof(*items), cmp_entry);
    for (size_t i = 0; i < n; i++) {
        if (*emitted < 200) {
            char full[8192];
            int fw = snprintf(full, sizeof(full), "%s/%s", dir_path, items[i].name);
            if (fw > 0 && (size_t)fw < sizeof(full)) {
                if (long_fmt && items[i].have_stat) {
                    char mbuf[16];
                    format_mode(items[i].st.st_mode, mbuf);
                    if (items[i].link_target[0] != '\0') {
                        printf("%s %10lld %s -> %s\n", mbuf, (long long)items[i].st.st_size, full, items[i].link_target);
                    } else {
                        printf("%s %10lld %s\n", mbuf, (long long)items[i].st.st_size, full);
                    }
                } else {
                    printf("%s\n", full);
                }
                (*emitted)++;
                if (items[i].have_stat && S_ISDIR(items[i].st.st_mode) && !S_ISLNK(items[i].st.st_mode)) {
                    ls_recursive_walk(full, depth + 1, show_all, long_fmt, emitted);
                }
            }
        }
        free(items[i].name);
    }
    free(items);
}

static int cmd_ls(int argc, char **argv) {
    int show_all = 0;
    int long_fmt = 0;
    int recursive = 0;
    const char *dir_path = NULL;

    for (int i = 2; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][1] != '-') {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'a') show_all = 1;
                else if (*p == 'l') long_fmt = 1;
                else if (*p == 'R' || *p == 'r') recursive = 1;
                else {
                    print_usage();
                    return ULA_EXIT_USAGE;
                }
            }
        } else if (argv[i][0] == '-') {
            print_usage();
            return ULA_EXIT_USAGE;
        } else {
            dir_path = argv[i];
        }
    }
    if (!dir_path) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (is_layer1_denied(dir_path)) {
        fprintf(stderr, "SECURITY_DENY: directory '%s' blocked by Layer 1 policy\n", dir_path);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    if (recursive) {
        struct stat st;
        if (stat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            fprintf(stderr, "ls %s failed: not an accessible directory\n", dir_path);
            return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
        }
        printf("FS_LS path=%s recursive=true\n", dir_path);
        int emitted = 0;
        ls_recursive_walk(dir_path, 0, show_all, long_fmt, &emitted);
        return ULA_EXIT_OK;
    }

    DIR *d = opendir(dir_path);
    if (!d) {
        fprintf(stderr, "ls %s failed: %s\n", dir_path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }

    size_t cap = 64, n = 0;
    struct dir_entry_item *items = calloc(cap, sizeof(*items));
    if (!items) {
        closedir(d);
        return ULA_EXIT_ERR;
    }

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (!show_all && de->d_name[0] == '.') continue;
        if (n >= cap) {
            cap *= 2;
            struct dir_entry_item *grown = realloc(items, cap * sizeof(*items));
            if (!grown) break;
            items = grown;
        }
        items[n].name = strdup(de->d_name);
        items[n].have_stat = 0;
        items[n].link_target[0] = '\0';
        if (long_fmt) {
            char full[4096];
            snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
            if (lstat(full, &items[n].st) == 0) {
                items[n].have_stat = 1;
                if (S_ISLNK(items[n].st.st_mode)) {
                    ssize_t r = readlink(full, items[n].link_target, sizeof(items[n].link_target) - 1);
                    if (r >= 0) items[n].link_target[r] = '\0';
                }
            }
        }
        n++;
    }
    closedir(d);

    qsort(items, n, sizeof(*items), cmp_entry);
    printf("FS_LS path=%s entries=%zu\n", dir_path, n);
    for (size_t i = 0; i < n; i++) {
        if (long_fmt && items[i].have_stat) {
            char mbuf[16];
            format_mode(items[i].st.st_mode, mbuf);
            if (items[i].link_target[0] != '\0') {
                printf("%s %10lld %s -> %s\n", mbuf, (long long)items[i].st.st_size, items[i].name, items[i].link_target);
            } else {
                printf("%s %10lld %s\n", mbuf, (long long)items[i].st.st_size, items[i].name);
            }
        } else {
            printf("%s\n", items[i].name);
        }
        free(items[i].name);
    }
    free(items);
    return ULA_EXIT_OK;
}

static int cmd_stat(int argc, char **argv) {
    if (argc != 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *path = argv[2];
    if (is_layer1_denied(path)) {
        fprintf(stderr, "SECURITY_DENY: stat '%s' blocked by Layer 1 policy\n", path);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    struct stat st;
    if (lstat(path, &st) != 0) {
        fprintf(stderr, "stat %s failed: %s\n", path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }

    const char *ftype = S_ISDIR(st.st_mode) ? "dir" :
                        (S_ISLNK(st.st_mode) ? "symlink" :
                        (S_ISREG(st.st_mode) ? "file" : "special"));
    char mbuf[16];
    format_mode(st.st_mode, mbuf);
    printf("FS_STAT path=%s type=%s mode=%04o perms=%s uid=%u gid=%u size=%lld nlink=%lu",
           path, ftype, (unsigned)(st.st_mode & 07777), mbuf,
           (unsigned)st.st_uid, (unsigned)st.st_gid,
           (long long)st.st_size, (unsigned long)st.st_nlink);
    if (S_ISLNK(st.st_mode)) {
        char lt[512];
        ssize_t r = readlink(path, lt, sizeof(lt) - 1);
        if (r >= 0) {
            lt[r] = '\0';
            printf(" target=%s", lt);
        }
    }
    printf("\n");
    return ULA_EXIT_OK;
}

static int cmd_read(int argc, char **argv) {
    if (argc < 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *path = argv[2];
    long start_line = 1;
    long end_line = ULA_FS_MAX_READ_LINES;

    if (argc >= 5 && strcmp(argv[3], "--lines") == 0) {
        if (sscanf(argv[4], "%ld:%ld", &start_line, &end_line) != 2 || start_line <= 0 || end_line < start_line) {
            return ULA_EXIT_USAGE;
        }
        if (end_line - start_line + 1 > ULA_FS_MAX_READ_LINES) {
            end_line = start_line + ULA_FS_MAX_READ_LINES - 1;
        }
    } else if (argc != 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    if (is_layer1_denied(path)) {
        fprintf(stderr, "SECURITY_DENY: read '%s' blocked by Layer 1 policy\n", path);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open %s failed: %s\n", path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        fprintf(stderr, "read target '%s' is not a regular file\n", path);
        return ULA_EXIT_USAGE;
    }
    FILE *f = fdopen(fd, "r");
    if (!f) {
        close(fd);
        return ULA_EXIT_ERR;
    }

    char line[4096];
    long cur = 0;
    size_t total_bytes = 0;
    while (fgets(line, sizeof(line), f)) {
        cur++;
        if (cur < start_line) continue;
        if (cur > end_line) break;
        size_t l = strlen(line);
        if (total_bytes + l > ULA_FS_MAX_READ_BYTES) {
            printf("\n[TRUNCATED at %d bytes]\n", ULA_FS_MAX_READ_BYTES);
            break;
        }
        fputs(line, stdout);
        total_bytes += l;
    }
    fclose(f);
    return ULA_EXIT_OK;
}

static int cmd_mkdir(int argc, char **argv) {
    int recursive = 0;
    const char *dir_path = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-p") == 0) {
            recursive = 1;
        } else if (argv[i][0] == '-') {
            print_usage();
            return ULA_EXIT_USAGE;
        } else {
            dir_path = argv[i];
        }
    }
    if (!dir_path) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    /* Validate target and create parents cleanly prior to Landlock if -p is set */
    if (!validate_writable_dest(dir_path, recursive)) {
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    struct stat st;
    if (stat(dir_path, &st) == 0 && S_ISDIR(st.st_mode)) {
        printf("FS_OK action=mkdir path=%s mode=0750\n", dir_path);
        return ULA_EXIT_OK;
    }
    if (mkdir(dir_path, 0750) != 0) {
        if (errno == EEXIST) {
            printf("FS_OK action=mkdir path=%s mode=0750\n", dir_path);
            return ULA_EXIT_OK;
        }
        fprintf(stderr, "mkdir %s failed: %s\n", dir_path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    printf("FS_OK action=mkdir path=%s mode=0750\n", dir_path);
    return ULA_EXIT_OK;
}

/* Models sometimes escape line breaks twice, so a whole file arrives as one
 * line with "\\n" in it (a settings file became one comment that way). */
static int has_escaped_line_breaks(const char *s) {
    return strchr(s, '\n') == NULL && strstr(s, "\\n") != NULL;
}

static int cmd_write_or_append(int argc, char **argv, int is_append) {
    if (argc != 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *path = argv[2];
    const char *content = argv[3];
    size_t clen = strlen(content);
    if (clen > ULA_FS_MAX_WRITE_BYTES) {
        fprintf(stderr, "content exceeds max write size (%d bytes)\n", ULA_FS_MAX_WRITE_BYTES);
        return ULA_EXIT_USAGE;
    }
    if (has_escaped_line_breaks(content)) {
        fprintf(stderr, "nothing written: the text is one line containing \\n as two characters. Send real line breaks "
                        "(\\n in the JSON string, not \\\\n). If the two characters are meant, end the text with a line break.\n");
        return ULA_EXIT_USAGE;
    }
    if (!validate_writable_dest(path, 1)) {
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    int flags = O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC | (is_append ? O_APPEND : O_TRUNC);
    int fd = open(path, flags, 0640);
    if (fd < 0 && !is_append && (errno == EACCES || errno == EPERM)) {
        (void)unlink(path);
        fd = open(path, flags, 0640);
    }
    if (fd < 0) {
        fprintf(stderr, "open %s failed: %s\n", path, strerror(errno));
        return (errno == EACCES || errno == EPERM || errno == ELOOP) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    size_t off = 0;
    while (off < clen) {
        ssize_t w = write(fd, content + off, clen - off);
        if (w <= 0) {
            close(fd);
            return ULA_EXIT_ERR;
        }
        off += (size_t)w;
    }
    if (!is_append) {
        (void)fchmod(fd, 0640);
    }
    close(fd);
    printf("FS_OK action=%s path=%s bytes=%zu\n", is_append ? "append" : "write", path, clen);
    return ULA_EXIT_OK;
}

static int cmd_cp(int argc, char **argv) {
    if (argc != 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *src = argv[2];
    const char *dst = argv[3];
    if (is_layer1_denied(src)) {
        fprintf(stderr, "SECURITY_DENY: source '%s' blocked by Layer 1 policy\n", src);
        return ULA_EXIT_POLICY;
    }
    if (!validate_writable_dest(dst, 1)) {
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    int sfd = open(src, O_RDONLY | O_CLOEXEC);
    if (sfd < 0) {
        fprintf(stderr, "open src %s failed: %s\n", src, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    struct stat sst;
    if (fstat(sfd, &sst) != 0 || !S_ISREG(sst.st_mode)) {
        close(sfd);
        fprintf(stderr, "cp src '%s' must be a regular file\n", src);
        return ULA_EXIT_USAGE;
    }
    if (sst.st_size > ULA_FS_MAX_COPY_BYTES) {
        close(sfd);
        fprintf(stderr, "cp src '%s' exceeds max size (%d bytes)\n", src, ULA_FS_MAX_COPY_BYTES);
        return ULA_EXIT_USAGE;
    }

    int dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (dfd < 0) {
        close(sfd);
        fprintf(stderr, "open dst %s failed: %s\n", dst, strerror(errno));
        return (errno == EACCES || errno == EPERM || errno == ELOOP) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }

    char buf[8192];
    ssize_t nr;
    size_t total = 0;
    while ((nr = read(sfd, buf, sizeof(buf))) > 0) {
        ssize_t off = 0;
        while (off < nr) {
            ssize_t nw = write(dfd, buf + off, (size_t)(nr - off));
            if (nw <= 0) {
                close(sfd);
                close(dfd);
                return ULA_EXIT_ERR;
            }
            off += nw;
        }
        total += (size_t)nr;
    }
    (void)fchmod(dfd, 0640);
    close(sfd);
    close(dfd);
    if (nr < 0) {
        return ULA_EXIT_ERR;
    }
    printf("FS_OK action=cp src=%s dst=%s bytes=%zu\n", src, dst, total);
    return ULA_EXIT_OK;
}

static int cmd_mv(int argc, char **argv) {
    if (argc != 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *src = argv[2];
    const char *dst = argv[3];
    if (!validate_parent_in_write_root(src)) {
        fprintf(stderr, "SECURITY_DENY: mv source '%s' must reside inside writable workspace\n", src);
        return ULA_EXIT_POLICY;
    }
    if (!validate_writable_dest(dst, 1)) {
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    if (rename(src, dst) != 0) {
        fprintf(stderr, "mv %s -> %s failed: %s\n", src, dst, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    printf("FS_OK action=mv src=%s dst=%s\n", src, dst);
    return ULA_EXIT_OK;
}

static int cmd_rm(int argc, char **argv) {
    if (argc != 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *path = argv[2];
    if (!validate_parent_in_write_root(path)) {
        fprintf(stderr, "SECURITY_DENY: rm '%s' restricted to writable workspace\n", path);
        return ULA_EXIT_POLICY;
    }
    if (is_exact_write_root(path)) {
        fprintf(stderr, "SECURITY_DENY: refusing to remove workspace root '%s'\n", path);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    struct stat st;
    if (lstat(path, &st) != 0) {
        fprintf(stderr, "rm %s failed: %s\n", path, strerror(errno));
        return ULA_EXIT_ERR;
    }
    int rc = S_ISDIR(st.st_mode) ? rmdir(path) : unlink(path);
    if (rc != 0) {
        fprintf(stderr, "rm %s failed: %s\n", path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    printf("FS_OK action=rm path=%s\n", path);
    return ULA_EXIT_OK;
}

static int cmd_symlink(int argc, char **argv) {
    if (argc != 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *target = argv[2];
    const char *linkpath = argv[3];
    if (ula_has_path_traversal(target) || (target[0] == '/' && is_layer1_denied(target))) {
        fprintf(stderr, "SECURITY_DENY: symlink target '%s' blocked by Layer 1 policy\n", target);
        return ULA_EXIT_POLICY;
    }
    if (target[0] != '/') {
        /* Reject relative symlink targets containing sensitive suffixes or parent escapes */
        char resolved_link_dir[4096];
        char dup_lp[4096];
        snprintf(dup_lp, sizeof(dup_lp), "%s", linkpath);
        char *lp_dir = dirname(dup_lp);
        if (realpath(lp_dir, resolved_link_dir) != NULL) {
            char combined[8192];
            int nw = snprintf(combined, sizeof(combined), "%s/%s", resolved_link_dir, target);
            if (nw < 0 || (size_t)nw >= sizeof(combined) || is_layer1_denied(combined)) {
                fprintf(stderr, "SECURITY_DENY: resolved relative symlink '%s' blocked\n", target);
                return ULA_EXIT_POLICY;
            }
        }
    }
    if (!validate_writable_dest(linkpath, 1)) {
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    if (symlink(target, linkpath) != 0) {
        fprintf(stderr, "symlink %s -> %s failed: %s\n", linkpath, target, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    printf("FS_OK action=symlink target=%s link=%s\n", target, linkpath);
    return ULA_EXIT_OK;
}

static int cmd_hardlink(int argc, char **argv) {
    if (argc != 4) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *src = argv[2];
    const char *dst = argv[3];
    if (is_layer1_denied(src)) {
        fprintf(stderr, "SECURITY_DENY: hardlink source '%s' blocked by Layer 1 policy\n", src);
        return ULA_EXIT_POLICY;
    }
    if (!validate_writable_dest(dst, 1)) {
        return ULA_EXIT_POLICY;
    }

    struct stat sst;
    if (lstat(src, &sst) != 0) {
        fprintf(stderr, "hardlink stat %s failed: %s\n", src, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    if (!S_ISREG(sst.st_mode)) {
        fprintf(stderr, "SECURITY_DENY: hardlink source '%s' must be a regular non-symlink file\n", src);
        return ULA_EXIT_POLICY;
    }
    if ((sst.st_mode & (S_ISUID | S_ISGID)) != 0) {
        fprintf(stderr, "SECURITY_DENY: refusing to hardlink setuid/setgid binary '%s'\n", src);
        return ULA_EXIT_POLICY;
    }
    uid_t my_uid = geteuid();
    if (sst.st_uid != my_uid && (sst.st_mode & S_IROTH) == 0) {
        fprintf(stderr, "SECURITY_DENY: refusing to hardlink non-world-readable file '%s'\n", src);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    if (link(src, dst) != 0) {
        fprintf(stderr, "hardlink %s -> %s failed: %s\n", src, dst, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }
    printf("FS_OK action=hardlink src=%s dst=%s inode=%lu\n", src, dst, (unsigned long)sst.st_ino);
    return ULA_EXIT_OK;
}

static const char *active_write_root_path(void) {
    const char *custom = get_custom_write_root();
    if (custom) return custom;
    struct stat st;
    if (stat("/home/ula", &st) == 0 && S_ISDIR(st.st_mode)) {
        return "/home/ula";
    }
    return "/tmp/ula-work";
}

static void append_sanitized_token(char *dst, size_t dst_sz, size_t *pos, const char *tok) {
    if (!tok || *pos + 2 >= dst_sz) return;
    for (size_t i = 0; tok[i] != '\0' && *pos + 2 < dst_sz; i++) {
        unsigned char c = (unsigned char)tok[i];
        if (c == ' ' || c == '"' || c == '\t' || c == '\n' || c == '\r') {
            dst[(*pos)++] = '_';
        } else if (c >= 0x20 && c < 0x7f) {
            dst[(*pos)++] = (char)c;
        }
    }
    dst[*pos] = '\0';
}

static void collect_dir_entries_csv(const char *dir, int max_items, int mark_dirs, char *out, size_t out_sz) {
    size_t pos = 0;
    out[0] = '\0';
    DIR *d = opendir(dir);
    if (!d) return;

    char *names[32];
    int n = 0;
    if (max_items > 32) max_items = 32;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max_items) {
        if (de->d_name[0] == '.') continue;
        char full[4096];
        int fw = snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        if (fw < 0 || (size_t)fw >= sizeof(full)) continue;
        if (is_layer1_denied(full)) continue;
        names[n++] = strdup(de->d_name);
    }
    closedir(d);

    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (strcmp(names[i], names[j]) > 0) {
                char *tmp = names[i];
                names[i] = names[j];
                names[j] = tmp;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        if (i > 0 && pos + 2 < out_sz) {
            out[pos++] = ',';
            out[pos] = '\0';
        }
        append_sanitized_token(out, out_sz, &pos, names[i]);
        if (mark_dirs) {
            char full[4096];
            struct stat st;
            int fw = snprintf(full, sizeof(full), "%s/%s", dir, names[i]);
            if (fw > 0 && (size_t)fw < sizeof(full) && stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                append_sanitized_token(out, out_sz, &pos, "/");
            }
        }
        free(names[i]);
    }
}

static void print_map_tree_root(const char *root_dir, const char *label) {
    if (!root_dir || root_dir[0] == '\0' || is_layer1_denied(root_dir)) return;
    DIR *d = opendir(root_dir);
    if (!d) return;

    printf("[FS_MAP %s path=%s]\n", label, root_dir);
    char *entries[48];
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < 48) {
        if (de->d_name[0] == '.') continue;
        char full[4096];
        int fw = snprintf(full, sizeof(full), "%s/%s", root_dir, de->d_name);
        if (fw < 0 || (size_t)fw >= sizeof(full) || is_layer1_denied(full)) continue;
        entries[n++] = strdup(de->d_name);
    }
    closedir(d);

    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (strcmp(entries[i], entries[j]) > 0) {
                char *t = entries[i]; entries[i] = entries[j]; entries[j] = t;
            }
        }
    }

    int printed = 0;
    for (int i = 0; i < n && printed < 40; i++) {
        char full[4096];
        int fw = snprintf(full, sizeof(full), "%s/%s", root_dir, entries[i]);
        if (fw > 0 && (size_t)fw < sizeof(full)) {
            struct stat st;
            if (lstat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                char sub[192];
                collect_dir_entries_csv(full, 8, 1, sub, sizeof(sub));
                printf("  %s/ [%s]\n", entries[i], sub[0] ? sub : "empty");
            } else {
                printf("  %s\n", entries[i]);
            }
            printed++;
        }
        free(entries[i]);
    }
}

static int cmd_map(int argc, char **argv) {
    int kv_mode = 0;
    const char *target_dir = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--kv") == 0) {
            kv_mode = 1;
        } else if (argv[i][0] == '-') {
            print_usage();
            return ULA_EXIT_USAGE;
        } else {
            target_dir = argv[i];
        }
    }

    if (target_dir && is_layer1_denied(target_dir)) {
        fprintf(stderr, "SECURITY_DENY: map target '%s' blocked by Layer 1 policy\n", target_dir);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *ws_root = active_write_root_path();
    const char *etc_root = getenv("ULA_ETC_ROOT");
    if (!etc_root || etc_root[0] != '/') {
        etc_root = "/etc";
    }

    if (!kv_mode) {
        if (target_dir) {
            print_map_tree_root(target_dir, "dir");
        } else {
            print_map_tree_root(ws_root, "workspace");
            print_map_tree_root(etc_root, "etc");
            print_map_tree_root("/var/log", "logs");
        }
        return ULA_EXIT_OK;
    }

    /* The workspace is written by the AI (and by downloads), so its file
     * names are untrusted text. FSMAP goes into the cached fact sheet that
     * starts every future prompt, so it carries only a count: a file named
     * like an instruction must not become a standing instruction. Use
     * `ula-fs map` (tool output, read as data) to see the names. */
    char ws_items[32] = "empty";
    {
        DIR *wd = opendir(ws_root);
        if (wd) {
            int wn = 0;
            struct dirent *we;
            while ((we = readdir(wd)) != NULL) {
                if (we->d_name[0] != '.') wn++;
            }
            closedir(wd);
            if (wn > 0) snprintf(ws_items, sizeof(ws_items), "%d_entries", wn);
        }
    }

    /* Collect known high-signal non-secret config entries under etc_root, plus dir scan if needed */
    static const char *const etc_probes[] = {
        "os-release", "fstab", "resolv.conf", "apt/sources.list", "pacman.conf",
        "NetworkManager", "systemd/system", "nftables.conf", "default/grub",
        "nginx", "hosts", "hostname", "ssh/sshd_config", NULL
    };
    char etc_items[224] = "";
    size_t epos = 0;
    int ecount = 0;
    for (int i = 0; etc_probes[i] != NULL && ecount < 9; i++) {
        char p[4096];
        struct stat st;
        int pw = snprintf(p, sizeof(p), "%s/%s", etc_root, etc_probes[i]);
        if (pw > 0 && (size_t)pw < sizeof(p) && !is_layer1_denied(p) && stat(p, &st) == 0) {
            if (ecount > 0 && epos + 2 < sizeof(etc_items)) {
                etc_items[epos++] = ',';
                etc_items[epos] = '\0';
            }
            append_sanitized_token(etc_items, sizeof(etc_items), &epos, etc_probes[i]);
            ecount++;
        }
    }
    if (ecount < 5) {
        char extra[128] = "";
        collect_dir_entries_csv(etc_root, 6, 1, extra, sizeof(extra));
        if (extra[0] != '\0') {
            if (ecount > 0 && epos + 2 < sizeof(etc_items)) {
                etc_items[epos++] = ',';
                etc_items[epos] = '\0';
            }
            append_sanitized_token(etc_items, sizeof(etc_items), &epos, extra);
        }
    }

    static const char *const log_probes[] = {
        "/var/log/ula", "/var/log/journal", "/var/log/apt", "/var/log/syslog", "/var/log/dpkg.log", "/var/log/pacman.log", NULL
    };
    char log_items[128] = "";
    size_t lpos = 0;
    int lcount = 0;
    for (int i = 0; log_probes[i] != NULL; i++) {
        struct stat st;
        if (stat(log_probes[i], &st) == 0) {
            const char *name = log_probes[i] + 9; /* skip /var/log/ */
            if (lcount > 0 && lpos + 2 < sizeof(log_items)) {
                log_items[lpos++] = ',';
                log_items[lpos] = '\0';
            }
            append_sanitized_token(log_items, sizeof(log_items), &lpos, name);
            lcount++;
        }
    }

    static const char *const sys_probes[] = {
        "/usr/local/libexec/ula", "/lib/firmware", "/lib/modules", "/boot", "/run/ula", NULL
    };
    char sys_items[128] = "";
    size_t spos = 0;
    int scount = 0;
    for (int i = 0; sys_probes[i] != NULL; i++) {
        struct stat st;
        if (stat(sys_probes[i], &st) == 0) {
            if (scount > 0 && spos + 2 < sizeof(sys_items)) {
                sys_items[spos++] = ',';
                sys_items[spos] = '\0';
            }
            append_sanitized_token(sys_items, sizeof(sys_items), &spos, sys_probes[i]);
            scount++;
        }
    }

    char clean_ws_root[128] = "";
    size_t wpos = 0;
    append_sanitized_token(clean_ws_root, sizeof(clean_ws_root), &wpos, ws_root);

    printf("FSMAP=ws=%s[%s];etc=[%s];logs=[%s];sys=[%s]\n",
           clean_ws_root[0] ? clean_ws_root : "/tmp/ula-work",
           ws_items,
           etc_items[0] ? etc_items : "none",
           log_items[0] ? log_items : "none",
           sys_items[0] ? sys_items : "none");
    return ULA_EXIT_OK;
}

static int glob_match_ci(const char *pat, const char *str) {
    if (!pat || pat[0] == '\0') return 1;
    if (strchr(pat, '*') == NULL && strchr(pat, '?') == NULL) {
        return strcasestr(str, pat) != NULL;
    }
    const char *p = pat, *s = str;
    const char *star_p = NULL, *star_s = NULL;
    while (*s != '\0') {
        if (*p == '*') {
            star_p = p++;
            star_s = s;
        } else if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) {
            p++;
            s++;
        } else if (star_p != NULL) {
            p = star_p + 1;
            s = ++star_s;
        } else {
            return 0;
        }
    }
    while (*p == '*') p++;
    return *p == '\0';
}

static void find_walk(const char *dir_path, int depth, const char *pattern, int max_results, int files_only, int *found) {
    if (depth > 6 || *found >= max_results || is_layer1_denied(dir_path)) return;
    DIR *d = opendir(dir_path);
    if (!d) return;

    struct dirent *de;
    while ((de = readdir(d)) != NULL && *found < max_results) {
        if (de->d_name[0] == '.') continue;
        char full[8192];
        int fw = snprintf(full, sizeof(full), "%s/%s", dir_path, de->d_name);
        if (fw < 0 || (size_t)fw >= sizeof(full) || is_layer1_denied(full)) continue;

        struct stat st;
        if (lstat(full, &st) != 0) continue;

        int is_dir = S_ISDIR(st.st_mode);
        if ((!files_only || !is_dir) && glob_match_ci(pattern, de->d_name)) {
            printf("%s\n", full);
            (*found)++;
        }
        if (is_dir && !S_ISLNK(st.st_mode)) {
            find_walk(full, depth + 1, pattern, max_results, files_only, found);
        }
    }
    closedir(d);
}

static int cmd_find(int argc, char **argv) {
    const char *dir_path = NULL;
    const char *pattern = NULL;
    int max_results = 50;
    int files_only = 0;

    for (int i = 2; i < argc; i++) {
        if ((strcmp(argv[i], "--name") == 0 || strcmp(argv[i], "-name") == 0 || strcmp(argv[i], "-iname") == 0) && i + 1 < argc) {
            pattern = argv[++i];
        } else if (strcmp(argv[i], "--max") == 0 && i + 1 < argc) {
            max_results = atoi(argv[++i]);
            if (max_results <= 0) max_results = 1;
            if (max_results > 200) max_results = 200;
        } else if (strcmp(argv[i], "-type") == 0 && i + 1 < argc) {
            const char *tp = argv[++i];
            if (strcmp(tp, "f") == 0) files_only = 1;
        } else if (strcmp(argv[i], "-maxdepth") == 0 && i + 1 < argc) {
            i++; /* accepted cleanly; hard cap depth=6 enforced */
        } else if (argv[i][0] == '-') {
            print_usage();
            return ULA_EXIT_USAGE;
        } else if (!dir_path) {
            dir_path = argv[i];
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }
    if (!dir_path) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (is_layer1_denied(dir_path)) {
        fprintf(stderr, "SECURITY_DENY: find target '%s' blocked by Layer 1 policy\n", dir_path);
        return ULA_EXIT_POLICY;
    }
    if (apply_fs_sandbox() != 0) {
        return ULA_EXIT_ERR;
    }

    struct stat st;
    if (stat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "find %s failed: %s\n", dir_path, strerror(errno));
        return (errno == EACCES || errno == EPERM) ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }

    printf("FS_FIND path=%s pattern=%s\n", dir_path, pattern ? pattern : "*");
    int found = 0;
    find_walk(dir_path, 0, pattern, max_results, files_only, &found);
    if (found == 0) {
        printf("(no matches)\n");
    }
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(0) != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 2) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *sub = argv[1];
    /* A relative file name means a file in the workspace, as it does for the
     * --template of ula-etc-patch. All path checks run on the result. */
    static char in_workspace[4096];
    if (argc > 2 && argv[2][0] != '/' && argv[2][0] != '-' && argv[2][0] != '\0' &&
        (strcmp(sub, "read") == 0 || strcmp(sub, "write") == 0 || strcmp(sub, "append") == 0)) {
        int n = snprintf(in_workspace, sizeof(in_workspace), "%s/%s", active_write_root_path(), argv[2]);
        if (n < 0 || (size_t)n >= sizeof(in_workspace)) {
            fprintf(stderr, "file name too long\n");
            return ULA_EXIT_USAGE;
        }
        argv[2] = in_workspace;
    }
    if (strcmp(sub, "map") == 0)      return cmd_map(argc, argv);
    if (strcmp(sub, "ls") == 0)       return cmd_ls(argc, argv);
    if (strcmp(sub, "find") == 0)     return cmd_find(argc, argv);
    if (strcmp(sub, "stat") == 0)     return cmd_stat(argc, argv);
    if (strcmp(sub, "read") == 0)     return cmd_read(argc, argv);
    if (strcmp(sub, "mkdir") == 0)    return cmd_mkdir(argc, argv);
    if (strcmp(sub, "write") == 0)    return cmd_write_or_append(argc, argv, 0);
    if (strcmp(sub, "append") == 0)   return cmd_write_or_append(argc, argv, 1);
    if (strcmp(sub, "cp") == 0)       return cmd_cp(argc, argv);
    if (strcmp(sub, "mv") == 0)       return cmd_mv(argc, argv);
    if (strcmp(sub, "rm") == 0)       return cmd_rm(argc, argv);
    if (strcmp(sub, "symlink") == 0)  return cmd_symlink(argc, argv);
    if (strcmp(sub, "hardlink") == 0) return cmd_hardlink(argc, argv);

    print_usage();
    return ULA_EXIT_USAGE;
}
