/* ula-mount-ctl: look into an ISO image or a removable disk, read-only.
 *
 * Tier C (0700 root:root): started by ula-tierc-broker for ulad only.
 *
 *   ula-mount-ctl mount [--dry-run] <image|/dev/disk> <name>
 *   ula-mount-ctl umount <name>
 *   ula-mount-ctl list
 *
 * Always ro,nosuid,nodev,noexec and always on /run/ula/mounts/<name>.
 *
 * Two processes, because the kernel lets a process under Landlock create a
 * mount but not attach or detach one:
 *   - the worker checks, reads and creates the mount, under Landlock;
 *   - the attacher can only attach what it is handed below /run/ula/mounts,
 *     and detach from there. seccomp leaves it no way to open a file.
 *
 * The kernel parses the file system, so an image must not change meanwhile:
 * its file is given to root for as long as it is mounted, and it is refused if
 * somebody still has it open for writing. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/fs.h>
#include <linux/landlock.h>
#include <linux/loop.h>
#include <linux/mount.h>
#include <linux/seccomp.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef FSCONFIG_CMD_CREATE_EXCL
#define CREATE_EXCL 8 /* Linux 6.6 */
#else
#define CREATE_EXCL FSCONFIG_CMD_CREATE_EXCL
#endif
#ifndef UMOUNT_NOFOLLOW
#define UMOUNT_NOFOLLOW 8
#endif
#define CAP(c) (1ULL << (c))
#define MOUNTS "/run/ula/mounts"
#define FLAGS "ro,nosuid,nodev,noexec"
#define MAX_MOUNTS 8
#define ATTRS (MOUNT_ATTR_RDONLY | MOUNT_ATTR_NOSUID | MOUNT_ATTR_NODEV | MOUNT_ATTR_NOEXEC)

/* Replaced by tests/c/mount_ctl.c, which includes this file. */
static const char *workspace = "/var/lib/ula/workspace";
static uid_t ula_uid, ulad_uid, root_uid = 0;
static gid_t ula_gid;

struct source {
    char path[PATH_MAX]; /* the image, or the device node */
    int fd, image, locked;
    struct stat before; /* owner and mode of an image before the lock */
    uint64_t size;
    const char *type;
    char label[40];
};

static __attribute__((format(printf, 2, 3))) int refuse(int rc, const char *fmt, ...) {
    va_list ap;
    if (rc == ULA_EXIT_POLICY) fputs("SECURITY_DENY: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    return rc;
}

/* ---- arguments ---- */

static int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n > 32 || s[0] == '-') return 0;
    for (; *s; s++)
        if (!isascii((unsigned char)*s) || (!isalnum((unsigned char)*s) && *s != '_' && *s != '-')) return 0;
    return 1;
}

/* No spaces or control characters: the path is shown to the operator. */
static int valid_path(const char *s) {
    if (s[0] != '/' || strlen(s) > 1000 || ula_has_path_traversal(s) || ula_has_shell_metachars(s)) return 0;
    for (; *s; s++)
        if (!isascii((unsigned char)*s) || !isgraph((unsigned char)*s) || strchr("\"'\\", *s)) return 0;
    return 1;
}

static int is_image_name(const char *s) {
    size_t n = strlen(s);
    return n > 4 && (strcasecmp(s + n - 4, ".iso") == 0 || strcasecmp(s + n - 4, ".img") == 0);
}

static int in_workspace(const char *path) {
    size_t n = strlen(workspace);
    return strncmp(path, workspace, n) == 0 && path[n] == '/';
}

/* ---- the source ---- */

/* Open a file below the workspace, one component at a time, no symlinks. */
static int open_in_workspace(const char *path) {
    char part[256];
    int dir = open(workspace, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    for (const char *rel = path + strlen(workspace) + 1; dir >= 0;) {
        while (*rel == '/') rel++;
        size_t n = strcspn(rel, "/");
        int last = rel[n] == '\0';
        if (n == 0 || n >= sizeof(part)) { close(dir); errno = EINVAL; return -1; }
        memcpy(part, rel, n);
        part[n] = '\0';
        int fd = openat(dir, part, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (last ? 0 : O_DIRECTORY)), e = errno;
        close(dir);
        errno = e;
        if (fd < 0 || last) return fd;
        dir = fd;
        rel += n;
    }
    return -1;
}

static int read_line(const char *path, char *buf, size_t n) {
    buf[0] = '\0';
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    if (!fgets(buf, (int)n, f)) buf[0] = '\0';
    fclose(f);
    buf[strcspn(buf, "\n")] = '\0';
    return 0;
}

/* Is the file the content of a loop device? The kernel follows renames. */
static int is_attached(const char *path) {
    DIR *d = opendir("/sys/block");
    if (!d) return 1;
    int found = 0;
    for (struct dirent *e; !found && (e = readdir(d));) {
        char p[PATH_MAX], file[PATH_MAX];
        if (strncmp(e->d_name, "loop", 4) != 0) continue;
        snprintf(p, sizeof(p), "/sys/block/%.40s/loop/backing_file", e->d_name);
        found = read_line(p, file, sizeof(file)) == 0 && strcmp(file, path) == 0;
    }
    closedir(d);
    return found;
}

static int is_lock_owner(const struct stat *st) {
    return st->st_uid == root_uid && st->st_gid == ula_gid && (st->st_mode & 07777) == 0440;
}

static int open_image(struct source *s) {
    s->image = 1;
    s->fd = open_in_workspace(s->path);
    if (s->fd < 0)
        return errno == ELOOP || errno == ENOTDIR ? refuse(ULA_EXIT_POLICY, "%s: symbolic links are not followed", s->path)
                                                  : refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot open %s: %s", s->path, strerror(errno));
    if (fstat(s->fd, &s->before) != 0 || !S_ISREG(s->before.st_mode))
        return refuse(ULA_EXIT_POLICY, "%s is not a regular file", s->path);
    if ((s->before.st_uid != ula_uid && s->before.st_uid != ulad_uid && !is_lock_owner(&s->before)) || s->before.st_nlink != 1)
        return refuse(ULA_EXIT_POLICY, "%s does not belong to ULA alone (owner or hard links)", s->path);
    s->size = (uint64_t)s->before.st_size;
    return ULA_EXIT_OK;
}

/* From here on nobody but root can change the image: the file belongs to root
 * and is read-only, and the lease shows that nobody has it open for writing. */
static int lock_image(struct source *s) {
    if (is_attached(s->path)) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: %s is already mounted (see list)", s->path);
    if (fchown(s->fd, root_uid, ula_gid) != 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot lock %s: %s", s->path, strerror(errno));
    s->locked = 1;
    if (fchmod(s->fd, 0440) != 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot lock %s: %s", s->path, strerror(errno));
    if (fcntl(s->fd, F_SETLEASE, F_RDLCK) != 0)
        return refuse(ULA_EXIT_ERR, "MOUNT_ERR: %s is still open for writing (%s); wait until it is complete", s->path, strerror(errno));
    (void)fcntl(s->fd, F_SETLEASE, F_UNLCK);
    struct stat st;
    if (fstat(s->fd, &st) != 0 || !is_lock_owner(&st) || st.st_nlink != 1)
        return refuse(ULA_EXIT_POLICY, "%s changed meanwhile", s->path);
    s->size = (uint64_t)st.st_size;
    return ULA_EXIT_OK;
}

/* Give an image back to the AI. */
static void unlock_image(int fd) {
    if (fchmod(fd, 0640) != 0 || fchown(fd, ula_uid, ula_gid) != 0)
        printf("NOTE the image still belongs to root: %s\n", strerror(errno));
}

/* A removable USB or MMC disk, or a partition of one, that nobody uses. */
static int check_disk(struct source *s, const char *sys_class) {
    struct stat st;
    char path[2 * PATH_MAX], sys[PATH_MAX], text[16], *kname = strrchr(s->path, '/') + 1;
    unsigned maj = 0, min = 0;
    if (fstat(s->fd, &st) != 0 || !S_ISBLK(st.st_mode)) return refuse(ULA_EXIT_POLICY, "%s is not a block device", s->path);
    snprintf(path, sizeof(path), "%s/%.60s", sys_class, kname);
    if (!realpath(path, sys)) return refuse(ULA_EXIT_POLICY, "%s is not a disk the kernel lists", s->path);
    snprintf(path, sizeof(path), "%s/dev", sys);
    if (read_line(path, text, sizeof(text)) != 0 || sscanf(text, "%u:%u", &maj, &min) != 2 || maj != major(st.st_rdev) || min != minor(st.st_rdev))
        return refuse(ULA_EXIT_POLICY, "%s is not the disk the kernel lists under this name", s->path);
    snprintf(path, sizeof(path), "%s/partition", sys);
    if (access(path, F_OK) == 0) *strrchr(sys, '/') = '\0';
    snprintf(path, sizeof(path), "%s/removable", sys);
    if (read_line(path, text, sizeof(text)) != 0 || strcmp(text, "1") != 0 || (!strstr(sys, "/usb") && !strstr(sys, "/mmc_host/")))
        return refuse(ULA_EXIT_POLICY, "%s is not a removable USB or MMC disk", s->path);
    if (ioctl(s->fd, BLKGETSIZE64, &s->size) != 0 || s->size == 0)
        return refuse(ULA_EXIT_ERR, "MOUNT_ERR: no medium in %s", s->path);
    /* O_EXCL on the whole disk fails if any partition is mounted (in any mount
     * namespace), is swap, or belongs to RAID, LVM or an encrypted volume. */
    snprintf(path, sizeof(path), "/dev/%.60s", strrchr(sys, '/') + 1);
    int ex = open(path, O_RDONLY | O_CLOEXEC | O_EXCL);
    if (ex < 0) return refuse(ULA_EXIT_POLICY, "%s: %s", path, errno == EBUSY ? "the disk is in use" : strerror(errno));
    close(ex);
    return ULA_EXIT_OK;
}

static int at(const struct source *s, uint64_t off, void *buf, size_t n) {
    return off + n <= s->size && pread(s->fd, buf, n, (off_t)off) == (ssize_t)n;
}

static void set_label(struct source *s, const uint8_t *p, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < n && p[i] && o + 1 < sizeof(s->label); i++)
        s->label[o++] = isascii(p[i]) && isprint(p[i]) && p[i] != '"' ? (char)p[i] : '?';
    while (o && s->label[o - 1] == ' ') o--;
    s->label[o] = '\0';
}

/* Only simple file systems for images, because the AI can write those itself. */
static int identify(struct source *s) {
    uint8_t b[512];
    s->type = NULL;
    s->label[0] = '\0';
    if (at(s, 32768, b, 512) && memcmp(b + 1, "CD001", 5) == 0) {
        s->type = "iso9660";
        set_label(s, b + 40, 32);
    }
    for (uint64_t i = 0; i < 16 && at(s, 32768 + i * 2048, b, 8); i++) /* UDF, also next to ISO 9660 */
        if (memcmp(b + 1, "NSR0", 4) == 0) s->type = "udf";
    if (!s->type && at(s, 0, b, 512) && b[510] == 0x55 && b[511] == 0xaa) {
        if (memcmp(b + 0x52, "FAT32   ", 8) == 0 || memcmp(b + 0x36, "FAT1", 4) == 0) {
            s->type = "vfat";
            set_label(s, b + (b[0x52] == 'F' ? 0x47 : 0x2b), 11);
        } else if (!s->image && memcmp(b + 3, "EXFAT   ", 8) == 0) {
            s->type = "exfat";
        } else if (!s->image && memcmp(b + 3, "NTFS    ", 8) == 0) {
            s->type = "ntfs3";
        }
    }
    if (!s->type && !s->image && at(s, 1024, b, 512) && b[0x38] == 0x53 && b[0x39] == 0xef) {
        s->type = "ext4";
        set_label(s, b + 0x78, 16);
    }
    if (s->type) return ULA_EXIT_OK;
    if (s->image)
        return refuse(ULA_EXIT_ERR, "MOUNT_ERR: no ISO 9660, UDF or FAT file system at the start of %s", s->path);
    return refuse(ULA_EXIT_ERR, "MOUNT_ERR: no supported file system on %s (a disk with partitions: name the partition, "
                  "see ula-fs-diag --probe)", s->path);
}

/* ---- the attacher ---- */

struct request { char op; char name[33]; }; /* 'a'ttach (with the mount), 'd'etach */

static int attacher_filter(void) {
#define OK_NR(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
    const struct sock_filter prog[] = {
        OK_NR(__NR_recvmsg), OK_NR(__NR_write), OK_NR(__NR_close), OK_NR(__NR_move_mount), OK_NR(__NR_umount2),
        OK_NR(__NR_wait4), OK_NR(__NR_exit_group), OK_NR(__NR_rt_sigreturn), OK_NR(__NR_restart_syscall),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    };
    return ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0]));
}

static int attacher(int sock, int dir, pid_t worker) {
    for (;;) {
        struct request rq;
        char ctl[CMSG_SPACE(sizeof(int))], path[128];
        struct iovec io = {&rq, sizeof(rq)};
        struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof(ctl)};
        int mnt = -1, e = EINVAL;
        ssize_t n = recvmsg(sock, &m, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) memcpy(&mnt, CMSG_DATA(c), sizeof(mnt));
        rq.name[sizeof(rq.name) - 1] = '\0';
        if (n == (ssize_t)sizeof(rq) && valid_name(rq.name)) {
            if (rq.op == 'a' && mnt >= 0)
                e = syscall(SYS_move_mount, mnt, "", dir, rq.name, MOVE_MOUNT_F_EMPTY_PATH) == 0 ? 0 : errno;
            if (rq.op == 'd') {
                strcpy(path, MOUNTS "/");
                strcat(path, rq.name);
                e = syscall(SYS_umount2, path, UMOUNT_NOFOLLOW) == 0 ? 0 : errno;
            }
        }
        if (mnt >= 0) close(mnt);
        if (write(sock, &e, sizeof(e)) != (ssize_t)sizeof(e)) break;
    }
    int st;
    while (waitpid(worker, &st, 0) < 0)
        if (errno != EINTR) return ULA_EXIT_ERR;
    return WIFEXITED(st) ? WEXITSTATUS(st) : ULA_EXIT_ERR;
}

/* 0, or an errno. */
static int ask(int sock, char op, const char *name, int mnt) {
    struct request rq = {.op = op};
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } ctl;
    struct iovec io = {&rq, sizeof(rq)};
    struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1};
    snprintf(rq.name, sizeof(rq.name), "%s", name);
    if (mnt >= 0) {
        memset(&ctl, 0, sizeof(ctl));
        m.msg_control = ctl.buf;
        m.msg_controllen = sizeof(ctl.buf);
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &mnt, sizeof(int));
    }
    int e;
    if (sendmsg(sock, &m, MSG_NOSIGNAL) != (ssize_t)sizeof(rq) || read(sock, &e, sizeof(e)) != (ssize_t)sizeof(e)) return EIO;
    return e;
}

/* ---- the worker ---- */

static int worker_filter(void) {
#define NO_NR(nr) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
    /* What CAP_SYS_ADMIN and CAP_DAC_READ_SEARCH would allow besides. */
    const struct sock_filter prog[] = {
        NO_NR(__NR_mount), NO_NR(__NR_umount2), NO_NR(__NR_pivot_root), NO_NR(__NR_chroot), NO_NR(__NR_setns),
        NO_NR(__NR_unshare), NO_NR(__NR_bpf), NO_NR(__NR_perf_event_open), NO_NR(__NR_swapon), NO_NR(__NR_swapoff),
        NO_NR(__NR_sethostname), NO_NR(__NR_setdomainname), NO_NR(__NR_open_by_handle_at), NO_NR(__NR_quotactl),
        NO_NR(__NR_move_mount), NO_NR(__NR_open_tree), NO_NR(__NR_mount_setattr), NO_NR(__NR_keyctl), NO_NR(__NR_add_key),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    if (ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0])) != 0) return -1;
    return ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE);
}

/* One line of mountinfo below MOUNTS: name, options, type, source. */
static int parse_mount(char *line, char **name, char **opts, char **type, char **src) {
    char *save = NULL, *dash = strstr(line, " - "), *f[6] = {0};
    if (!dash) return 0;
    *dash = '\0';
    for (int i = 0; i < 6; i++)
        if (!(f[i] = strtok_r(i ? NULL : line, " ", &save))) return 0;
    size_t n = strlen(MOUNTS "/");
    if (strncmp(f[4], MOUNTS "/", n) != 0 || !valid_name(f[4] + n)) return 0;
    *name = f[4] + n;
    *opts = f[5];
    *type = strtok_r(dash + 3, " \n", &save);
    *src = strtok_r(NULL, " \n", &save);
    return *type && *src;
}

static int has_opt(const char *opts, const char *want) {
    size_t n = strlen(want);
    for (const char *p = opts; (p = strstr(p, want)); p++)
        if ((p == opts || p[-1] == ',') && (p[n] == ',' || p[n] == '\0')) return 1;
    return 0;
}

/* Number of mounts, or -1. With `want`, the source and options of that one. */
static int scan_mounts(int show, const char *want, char *src_out, size_t n_src, int *flags_ok) {
    FILE *f = fopen("/proc/self/mountinfo", "re");
    if (!f) return -1;
    char *line = NULL, *name, *opts, *type, *src;
    size_t cap = 0;
    int count = 0;
    if (src_out) src_out[0] = '\0';
    while (getline(&line, &cap, f) > 0) {
        if (!parse_mount(line, &name, &opts, &type, &src)) continue;
        count++;
        if (want && strcmp(name, want) == 0) {
            snprintf(src_out, n_src, "%s", src);
            *flags_ok = has_opt(opts, "ro") && has_opt(opts, "nosuid") && has_opt(opts, "nodev") && has_opt(opts, "noexec");
        }
        if (show) {
            char path[128], file[PATH_MAX];
            snprintf(path, sizeof(path), "/sys/class/block/%.60s/loop/backing_file", strrchr(src, '/') ? strrchr(src, '/') + 1 : src);
            printf("MOUNT target=" MOUNTS "/%s src=%s type=%s flags=%s\n", name, read_line(path, file, sizeof(file)) == 0 ? file : src, type, opts);
        }
    }
    free(line);
    fclose(f);
    return count;
}

static int set_options(int fs, const char *type) {
    /* Readable for the AI's user where the file system has no owners; ext4
     * keeps its own, and its journal is not replayed (that would write). */
    static const char *const list[][3] = {
        {"iso9660", "mode", "0444"}, {"iso9660", "dmode", "0555"}, {"iso9660", "overriderockperm", NULL},
        {"udf", "mode", "0444"}, {"udf", "dmode", "0555"}, {"vfat", "umask", "0022"}, {"vfat", "utf8", NULL},
        {"exfat", "umask", "0022"}, {"ntfs3", "umask", "0022"}, {"ext4", "noload", NULL},
    };
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        if (strcmp(list[i][0], type) != 0) continue;
        if (syscall(SYS_fsconfig, fs, list[i][2] ? FSCONFIG_SET_STRING : FSCONFIG_SET_FLAG, list[i][1], list[i][2], 0) != 0) return -1;
    }
    return syscall(SYS_fsconfig, fs, FSCONFIG_SET_FLAG, "ro", NULL, 0) == 0 ? 0 : -1;
}

/* The mount, not attached anywhere yet, or -1. */
static int create_mount(const char *node, const char *type) {
    for (int excl = 1; excl >= 0; excl--) {
        int fs = (int)syscall(SYS_fsopen, type, FSOPEN_CLOEXEC);
        if (fs < 0) return -1;
        int ok = syscall(SYS_fsconfig, fs, FSCONFIG_SET_STRING, "source", node, 0) == 0 && set_options(fs, type) == 0;
        int made = ok && syscall(SYS_fsconfig, fs, excl ? CREATE_EXCL : FSCONFIG_CMD_CREATE, NULL, NULL, 0) == 0;
        int e = errno, mnt = made ? (int)syscall(SYS_fsmount, fs, FSMOUNT_CLOEXEC, ATTRS) : -1;
        if (made) e = errno;
        close(fs);
        errno = e;
        if (mnt >= 0 || !ok || made || !excl || e != EOPNOTSUPP) return mnt;
    }
    return -1;
}

static int do_mount(struct source *s, const char *name, int dir, int sock, int loop, const char *loop_node) {
    int rc = s->image ? lock_image(s) : ULA_EXIT_OK;
    if (rc != ULA_EXIT_OK) return rc;
    if ((rc = identify(s)) != ULA_EXIT_OK) return rc;
    const char *node = s->path;
    if (s->image) {
        struct loop_config lc;
        memset(&lc, 0, sizeof(lc));
        lc.fd = (uint32_t)s->fd;
        lc.info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR; /* gone with the mount */
        if (ioctl(loop, LOOP_CONFIGURE, &lc) != 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: loop device: %s", strerror(errno));
        node = loop_node;
    }
    int mnt = create_mount(node, s->type);
    if (mnt < 0)
        return errno == ENODEV ? refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: this kernel has no %s support", s->type)
                               : refuse(ULA_EXIT_ERR, "MOUNT_ERR: the kernel cannot read the %s file system on %s: %s", s->type, s->path, strerror(errno));
    if (mkdirat(dir, name, 0700) != 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: " MOUNTS "/%s: %s", name, strerror(errno));
    int e = ask(sock, 'a', name, mnt), ok = 0;
    close(mnt);
    char src[PATH_MAX];
    /* What counts is what the kernel says: the attacher may have been killed
     * after it did its part. */
    int seen = scan_mounts(0, name, src, sizeof(src), &ok) >= 0 && *src;
    if (seen && !ok) {
        seen = ask(sock, 'd', name, -1) != 0;
        if (seen) s->locked = 0; /* still mounted: the image must not change */
        e = EPERM;
    } else if (seen) {
        e = 0;
    } else if (e == 0) {
        e = EIO;
    }
    if (e != 0) {
        (void)unlinkat(dir, name, AT_REMOVEDIR);
        return refuse(ULA_EXIT_ERR, "MOUNT_ERR: " MOUNTS "/%s: %s", name, strerror(e));
    }
    s->locked = 0; /* stays with root until umount */
    printf("MOUNT_OK src=%s target=" MOUNTS "/%s type=%s label=\"%s\" flags=" FLAGS "\n", s->path, name, s->type, s->label);
    if (strcmp(s->type, "ext4") == 0) printf("NOTE its journal was not replayed: the newest changes may be missing\n");
    if (s->image) printf("NOTE the image is read-only until umount\n");
    return ULA_EXIT_OK;
}

static int do_umount(const char *name, int dir, int sock) {
    char src[PATH_MAX], path[128], file[PATH_MAX];
    int ok, image = -1;
    if (scan_mounts(0, name, src, sizeof(src), &ok) < 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot read the mounts");
    if (!*src) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: nothing is mounted on " MOUNTS "/%s", name);
    const char *base = strrchr(src, '/') ? strrchr(src, '/') + 1 : src;
    snprintf(path, sizeof(path), "/sys/class/block/%.60s/loop/backing_file", base);
    /* Open the image now: afterwards nothing tells which file it was. */
    if (strncmp(base, "loop", 4) == 0 && read_line(path, file, sizeof(file)) == 0 && in_workspace(file)) {
        struct stat st;
        image = open_in_workspace(file);
        if (image >= 0 && (fstat(image, &st) != 0 || !S_ISREG(st.st_mode) || !is_lock_owner(&st) || st.st_nlink != 1)) {
            close(image);
            image = -1;
        }
    }
    int e = ask(sock, 'd', name, -1);
    if (e == EIO && scan_mounts(0, name, src, sizeof(src), &ok) >= 0 && !*src) e = 0;
    if (e != 0)
        return refuse(ULA_EXIT_ERR, "MOUNT_ERR: " MOUNTS "/%s: %s", name, e == EBUSY ? "in use; close the programs that read it" : strerror(e));
    (void)unlinkat(dir, name, AT_REMOVEDIR);
    /* The path could have been exchanged for another image that is mounted. */
    if (image >= 0 && !is_attached(file)) unlock_image(image);
    printf("MOUNT_OK action=umount target=" MOUNTS "/%s\n", name);
    return ULA_EXIT_OK;
}

static int worker(const char *action, const char *source, const char *name, int dry_run, int sock) {
    struct source s = {.fd = -1};
    int mount = strcmp(action, "mount") == 0, loop = -1;
    char loop_node[64] = "";
    int dir = open(MOUNTS, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (dir < 0 || fstat(dir, &st) != 0 || st.st_uid != 0 || (st.st_mode & 0022))
        return refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: " MOUNTS " is missing or not root's (run systemd-tmpfiles --create)");
    if (mount) {
        s.image = in_workspace(source);
        if (s.image) {
            snprintf(s.path, sizeof(s.path), "%s", source);
            if (!dry_run) {
                int ctl = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
                int n = ctl < 0 ? -1 : ioctl(ctl, LOOP_CTL_GET_FREE);
                snprintf(loop_node, sizeof(loop_node), "/dev/loop%d", n);
                if (n < 0 || (loop = open(loop_node, O_RDONLY | O_CLOEXEC)) < 0)
                    return refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: no loop device: %s", strerror(errno));
                close(ctl);
            }
        } else if (!realpath(source, s.path) || strncmp(s.path, "/dev/", 5) != 0) {
            return refuse(ULA_EXIT_ERR, "MOUNT_ERR: no such device: %s", source);
        }
    }
    struct ula_landlock_rule rules[] = {
        {MOUNTS, ula_ll_ro_mask() | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_REMOVE_DIR, 0},
        {"/proc/self/mountinfo", ula_ll_ro_mask(), 0},
        {"/sys/block", ula_ll_ro_mask(), 0},
        {"/sys/class/block", ula_ll_ro_mask(), 0},
        {"/sys/devices", ula_ll_ro_mask(), 0},
        {workspace, ula_ll_ro_mask(), 1},
        {NULL, ula_ll_ro_dev_mask(), 0}, /* the disk */
        {NULL, ula_ll_ro_dev_mask(), 0}, /* the disk it is a partition of */
    };
    char whole[96], sys[PATH_MAX];
    if (mount && !s.image) {
        rules[6].path = s.path;
        snprintf(whole, sizeof(whole), "/sys/class/block/%.60s", strrchr(s.path, '/') + 1);
        if (realpath(whole, sys)) {
            char part[PATH_MAX + 16];
            snprintf(part, sizeof(part), "%s/partition", sys);
            if (access(part, F_OK) == 0) *strrchr(sys, '/') = '\0';
            snprintf(whole, sizeof(whole), "/dev/%.60s", strrchr(sys, '/') + 1);
            if (access(whole, F_OK) == 0) rules[7].path = whole;
        }
    }
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0 || worker_filter() != 0)
        return refuse(ULA_EXIT_POLICY, "cannot confine the process");

    const uint64_t change = dry_run || strcmp(action, "list") == 0 ? 0 : CAP(CAP_SYS_ADMIN) | CAP(CAP_CHOWN) | CAP(CAP_FOWNER);
    if (ula_sandbox_keep_only_caps(change | CAP(CAP_DAC_READ_SEARCH)) != 0) return refuse(ULA_EXIT_POLICY, "cannot drop privileges");
    int count = scan_mounts(strcmp(action, "list") == 0, NULL, NULL, 0, NULL);
    if (count < 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot read the mounts");
    if (strcmp(action, "list") == 0) {
        printf("MOUNTS count=%d max=%d\n", count, MAX_MOUNTS);
        return ULA_EXIT_OK;
    }
    if (!mount) return do_umount(name, dir, sock);

    if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) == 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: " MOUNTS "/%s is taken (see list)", name);
    if (count >= MAX_MOUNTS) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: already %d mounts; umount one first", count);
    int rc;
    if (s.image) {
        rc = open_image(&s);
    } else {
        s.fd = open(s.path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        rc = s.fd < 0 ? refuse(ULA_EXIT_ERR, "MOUNT_ERR: cannot open %s: %s", s.path, strerror(errno)) : check_disk(&s, "/sys/class/block");
    }
    if (rc != ULA_EXIT_OK) return rc;
    if (ula_sandbox_keep_only_caps(change) != 0) return refuse(ULA_EXIT_POLICY, "cannot drop privileges");
    if (dry_run) {
        if ((rc = identify(&s)) != ULA_EXIT_OK) return rc;
        printf("MOUNT_PLAN src=%s target=" MOUNTS "/%s type=%s label=\"%s\" size_kib=%" PRIu64 " flags=" FLAGS "\n", s.path, name, s.type, s.label, s.size >> 10);
        printf("NOTE the AI can read %s until umount or the next boot; nothing on it is changed\n", s.image ? "the image" : "what is on this disk");
        return ULA_EXIT_OK;
    }
    rc = do_mount(&s, name, dir, sock, loop, loop_node);
    if (s.locked) unlock_image(s.fd);
    return rc;
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-mount-ctl mount [--dry-run] <%s/... .iso|.img, or a removable disk> <name>\n"
                    "       ula-mount-ctl umount <name>\n       ula-mount-ctl list\n", workspace);
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    const uint64_t caps = CAP(CAP_SYS_ADMIN) | CAP(CAP_CHOWN) | CAP(CAP_FOWNER) | CAP(CAP_DAC_READ_SEARCH);
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(caps) != 0) return refuse(ULA_EXIT_POLICY, "cannot drop privileges");
    const char *action = argc > 1 ? argv[1] : "", *source = NULL, *name = NULL;
    int i = 2, dry_run = 0;
    if (strcmp(action, "mount") == 0) {
        if (argc > i && strcmp(argv[i], "--dry-run") == 0) { dry_run = 1; i++; }
        if (argc != i + 2) return usage();
        source = argv[i];
        name = argv[i + 1];
        if (!valid_path(source) || !valid_name(name)) return usage();
        if (in_workspace(source) ? !is_image_name(source) : strncmp(source, "/dev/", 5) != 0)
            return refuse(ULA_EXIT_POLICY, "only .iso and .img files in %s and removable disks can be mounted", workspace);
    } else if (strcmp(action, "umount") == 0) {
        if (argc != 3 || !valid_name(argv[2])) return usage();
        name = argv[2];
    } else if (strcmp(action, "list") != 0 || argc != 2) {
        return usage();
    }
    if (geteuid() != 0) return refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: needs root (run by ula-tierc-broker)");
    struct passwd *p = getpwnam("ula");
    if (!p || p->pw_uid == 0) return refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: there is no user ula");
    ula_uid = p->pw_uid;
    ula_gid = p->pw_gid;
    p = getpwnam("ulad");
    ulad_uid = p && p->pw_uid != 0 ? p->pw_uid : ula_uid;
    umask(022);

    int sv[2], dir = open(MOUNTS, O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dir < 0) return refuse(ULA_EXIT_UNAVAIL, "MOUNT_UNAVAIL: " MOUNTS " is missing (run systemd-tmpfiles --create)");
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: %s", strerror(errno));
    pid_t pid = fork();
    if (pid < 0) return refuse(ULA_EXIT_ERR, "MOUNT_ERR: %s", strerror(errno));
    if (pid == 0) {
        /* The broker may kill its child at any time; the work is finished, so
         * that no image stays locked and no mount half done. */
        close(sv[0]);
        (void)signal(SIGPIPE, SIG_IGN);
        (void)setsid();
        int rc = worker(action, source, name, dry_run, sv[1]);
        fflush(NULL);
        _exit(rc);
    }
    close(sv[1]);
    if (ula_sandbox_keep_only_caps(CAP(CAP_SYS_ADMIN)) != 0 || attacher_filter() != 0) {
        kill(pid, SIGKILL);
        return refuse(ULA_EXIT_POLICY, "cannot confine the process");
    }
    _exit(attacher(sv[0], dir, pid));
}
