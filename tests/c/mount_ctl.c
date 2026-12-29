/* ula-mount-ctl without root: names and paths, which images are accepted, what
 * the headers say, the mount list, and what the two processes may still do.
 * Nothing is mounted. Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_mount_ctl_main
#include "../../helpers/tier_c/ula-mount-ctl.c"
#undef main

static int bad;
static char root[PATH_MAX - 200], space[PATH_MAX - 100];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static void put(const char *name, uint64_t off, const char *data, size_t n) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", space, name);
    int fd = open(path, O_RDWR | O_CREAT, 0600);
    if (fd < 0 || pwrite(fd, data, n, (off_t)off) != (ssize_t)n) exit(2);
    struct stat st;
    if (fstat(fd, &st) != 0 || (st.st_size < 65536 && ftruncate(fd, 65536) != 0)) exit(2);
    close(fd);
}
static int image(const char *name, const char *type, const char *label) {
    struct source s = {.fd = -1};
    snprintf(s.path, sizeof(s.path), "%s/%s", space, name);
    int rc = open_image(&s);
    if (rc == ULA_EXIT_OK) rc = identify(&s);
    if (rc == ULA_EXIT_OK && type) check(strcmp(s.type, type) == 0 && strcmp(s.label, label) == 0, name);
    if (s.fd >= 0) close(s.fd);
    return rc;
}
/* Signal that ended the call, or 0. confine() first. */
static int killed(int (*confine)(void), long nr, long a, long b, long c) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        if (ula_sandbox_init_no_new_privs() != 0 || confine() != 0) _exit(99);
        /* Not _exit(): AddressSanitizer adds system calls of its own to it. */
        syscall(SYS_exit_group, syscall(nr, a, b, c) == -1 ? 0 : 98);
    }
    int st;
    waitpid(pid, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : -WEXITSTATUS(st);
}

int main(int argc, char **argv) {
    char path[PATH_MAX], other[PATH_MAX], out[PATH_MAX];
    if (argc != 2 || !realpath(argv[1], path) || strlen(path) > sizeof(root) - 1) return 2;
    strcpy(root, path);
    snprintf(space, sizeof(space), "%s/ws", root);
    snprintf(path, sizeof(path), "%s/sub", space);
    if (mkdir(space, 0700) != 0 || mkdir(path, 0700) != 0) return 2;
    workspace = space;
    ula_uid = ulad_uid = getuid();
    ula_gid = getgid();
    root_uid = getuid() + 1; /* somebody else */

    check(valid_name("drv_1-a") && !valid_name("") && !valid_name("..") && !valid_name("a/b") && !valid_name("-o") && !valid_name("a.b") && !valid_name("a b") && !valid_name("123456789012345678901234567890123"), "mount names");
    check(valid_path("/dev/sdb1") && !valid_path("dev/sdb1") && !valid_path("/dev/../etc") && !valid_path("/a b") && !valid_path("/a;b") && !valid_path("/a\nb") && !valid_path("/a\"b") && !valid_path("/a\\040"), "paths");
    check(is_image_name("a.iso") && is_image_name("a.IMG") && !is_image_name(".iso") && !is_image_name("a.iso.sh"), "image names");
    check(in_workspace(space) == 0 && in_workspace("/var/lib/ula/workspace2/a.iso") == 0, "the workspace itself and its neighbours");

    put("cd.iso", 32768, "\1CD001\1", 7);
    put("cd.iso", 32768 + 40, "DRV\"\x1b[1m             ", 21);
    check(image("cd.iso", "iso9660", "DRV??[1m") == 0, "ISO 9660, label cleaned");
    put("bridge.iso", 32768, "\1CD001\1", 7);
    put("bridge.iso", 32768 + 2048 * 3, "\0NSR02\1", 7);
    check(image("bridge.iso", "udf", "") == 0, "UDF next to ISO 9660");
    put("sub/fat.img", 510, "\x55\xaa", 2);
    put("sub/fat.img", 0x36, "FAT16   ", 8);
    put("sub/fat.img", 0x2b, "FWDISK     ", 11);
    check(image("sub/fat.img", "vfat", "FWDISK") == 0, "FAT in a subdirectory");
    put("ext.img", 1024 + 0x38, "\x53\xef", 2);
    check(image("ext.img", NULL, NULL) == 1, "no ext images");
    put("ntfs.img", 3, "NTFS    ", 8);
    put("ntfs.img", 510, "\x55\xaa", 2);
    check(image("ntfs.img", NULL, NULL) == 1, "no NTFS images");
    put("empty.iso", 0, "", 0);
    check(image("empty.iso", NULL, NULL) == 1, "no file system");
    check(image("none.iso", NULL, NULL) == 1, "no such image");

    snprintf(path, sizeof(path), "%s/link.iso", space);
    snprintf(other, sizeof(other), "%s/cd.iso", space);
    if (symlink(other, path) != 0) return 2;
    check(image("link.iso", NULL, NULL) == 3, "a symbolic link");
    snprintf(path, sizeof(path), "%s/dir", space);
    snprintf(other, sizeof(other), "%s/sub", space);
    if (symlink(other, path) != 0) return 2;
    check(image("dir/fat.img", NULL, NULL) == 3, "a symbolic link on the way");
    snprintf(path, sizeof(path), "%s/fifo.iso", space);
    if (mkfifo(path, 0600) != 0) return 2;
    check(image("fifo.iso", NULL, NULL) == 3, "a named pipe");
    ula_uid = ulad_uid = getuid() + 2;
    check(image("cd.iso", NULL, NULL) == 3, "an image of another user");
    ula_uid = ulad_uid = getuid();
    snprintf(path, sizeof(path), "%s/cd.iso", space);
    snprintf(other, sizeof(other), "%s/second", space);
    if (link(path, other) != 0) return 2;
    check(image("cd.iso", NULL, NULL) == 3, "an image with a second name");
    if (unlink(other) != 0) return 2;

    /* The lock, played with our own user: a writer is found. */
    struct source s = {.fd = -1};
    snprintf(s.path, sizeof(s.path), "%s/cd.iso", space);
    root_uid = getuid();
    int writer = open(s.path, O_WRONLY | O_CLOEXEC);
    check(open_image(&s) == 0 && lock_image(&s) == 1 && s.locked, "an image that is still being written");
    close(writer);
    struct stat st;
    check(lock_image(&s) == 0 && fstat(s.fd, &st) == 0 && (st.st_mode & 07777) == 0440, "the lock");
    unlock_image(s.fd);
    check(fstat(s.fd, &st) == 0 && (st.st_mode & 07777) == 0640, "the image is given back");
    check(check_disk(&s, "/sys/class/block") == 3, "a file is not a disk");
    close(s.fd);

    char l1[] = "214 28 7:0 / /run/ula/mounts/drv ro,nosuid,nodev,noexec,relatime shared:179 - iso9660 /dev/loop0 ro\n";
    char l2[] = "215 28 7:0 / /run/ula/mounts2/drv ro - iso9660 /dev/loop0 ro\n";
    char l3[] = "216 28 8:1 / / rw,relatime - ext4 /dev/sda1 rw\n";
    char *name, *opts, *type, *src;
    check(parse_mount(l1, &name, &opts, &type, &src) && strcmp(name, "drv") == 0 && strcmp(type, "iso9660") == 0 && strcmp(src, "/dev/loop0") == 0 && has_opt(opts, "ro") && has_opt(opts, "noexec") && !has_opt(opts, "no") && !has_opt("rw,errors=ro", "nodev"), "a line of the mount list");
    check(!parse_mount(l2, &name, &opts, &type, &src) && !parse_mount(l3, &name, &opts, &type, &src), "other mounts are not listed");
    int ok;
    check(scan_mounts(0, "x", out, sizeof(out), &ok) >= 0 && !*out, "nothing mounted");

    /* What is left to the process outside Landlock, and to the other one.
     * Bad arguments, so that nothing can happen even as root. */
    check(killed(attacher_filter, SYS_openat, AT_FDCWD, (long)"/dev/null", O_RDONLY) == SIGSYS && killed(attacher_filter, SYS_execve, 0, 0, 0) == SIGSYS &&
          killed(attacher_filter, SYS_socket, 1, 1, 0) == SIGSYS && killed(attacher_filter, SYS_mount, 0, 0, 0) == SIGSYS &&
          killed(attacher_filter, SYS_ioctl, -1, 0, 0) == SIGSYS && killed(attacher_filter, SYS_unshare, -1, 0, 0) == SIGSYS, "the attacher can only attach and detach");
    check(killed(attacher_filter, SYS_move_mount, -1, 0, -1) == 0 && killed(attacher_filter, SYS_umount2, 0, 0, 0) == 0, "attach and detach reach the kernel");
    check(killed(worker_filter, SYS_execve, 0, 0, 0) == 0 && killed(worker_filter, SYS_socket, 1, 1, 0) == 0 && killed(worker_filter, SYS_move_mount, -1, 0, -1) == 0, "the worker starts no programs and attaches nothing");

    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) return 2;
    pid_t pid = fork();
    if (pid == 0) {
        close(sv[1]);
        _exit(attacher(sv[0], -1, -1) == ULA_EXIT_ERR ? 0 : 1);
    }
    close(sv[0]);
    check(ask(sv[1], 'd', "../../etc", -1) == EINVAL && ask(sv[1], 'a', "x", -1) == EINVAL && ask(sv[1], 'z', "x", -1) == EINVAL, "the attacher checks what it is asked");
    int null = open("/dev/null", O_RDONLY | O_CLOEXEC);
    check(ask(sv[1], 'a', "x", null) != 0, "only a mount can be attached");
    close(sv[1]);
    int st2;
    check(waitpid(pid, &st2, 0) == pid && WIFEXITED(st2) && WEXITSTATUS(st2) == 0, "the attacher ends with its worker");
    return bad;
}
