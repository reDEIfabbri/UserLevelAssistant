/* ula-input-diag on a made-up sysfs: kinds, bitmaps and names, addresses stay
 * out, and what the process may still do while it holds a device: ask for the
 * ID and the axis ranges, nothing that returns events, keys or switches.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_input_diag_main
#include "../../helpers/tier_b/ula-input-diag.c"
#undef main
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>

static int bad;
static char root[PATH_MAX - 200];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static void file(int num, const char *name, const char *text) {
    char path[PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/event%d/%s", root, num, name);
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0700) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}
static void device(int num, const char *name, const char *phys, const char *ev, const char *key, const char *rel, const char *abs, const char *prop) {
    char dev[32];
    snprintf(dev, sizeof(dev), "13:%d\n", 64 + num);
    file(num, "dev", dev);
    file(num, "device/name", name);
    file(num, "device/phys", phys);
    file(num, "device/uniq", "SERIALMARK77\n");
    file(num, "device/id/bustype", "0018\n");
    file(num, "device/id/vendor", "04f3\n");
    file(num, "device/id/product", "3276\n");
    file(num, "device/id/version", "0100\n");
    file(num, "device/capabilities/ev", ev);
    file(num, "device/capabilities/key", key);
    file(num, "device/capabilities/rel", rel);
    file(num, "device/capabilities/abs", abs);
    file(num, "device/capabilities/sw", "0\n");
    file(num, "device/capabilities/led", "0\n");
    file(num, "device/properties", prop);
}
static int is(int num, const char *want) {
    static struct device d;
    return load(num, &d) == 0 && strcmp(kind(&d), want) == 0;
}
/* Signal that ended the call under the last filter, or -errno. */
static int after_open(long nr, long a, long b, long c, long d) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        if (ula_sandbox_init_no_new_privs() != 0 || ranges_only_filter() != 0) _exit(99);
        long r = syscall(nr, a, b, c, d, 0, 0);
        /* Not _exit(): AddressSanitizer adds system calls of its own to it. */
        syscall(SYS_exit_group, r == -1 ? errno : 98);
    }
    int st;
    waitpid(pid, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : -WEXITSTATUS(st);
}

int main(int argc, char **argv) {
    char buf[256];
    static struct device d;
    if (argc != 2 || strlen(argv[1]) >= sizeof(root)) return 2;
    strcpy(root, argv[1]);
    sys_class = root;

    /* 64-bit words, as the kernel prints them on the machines we support. */
    device(3, "AT Translated Set 2 keyboard\n", "isa0060/serio0/input0\n", "120013\n", "402000002 3803078f800d001 feffffdfffefffff fffffffffffffffe\n", "0\n", "0\n", "0\n");
    device(10, "ELAN \x1b[31m\"Touchpad\"\n", "i2c-ELAN07BA:00\n", "1b\n", "e520 10000 0 0 0 0\n", "0\n", "2e0800000000003\n", "5\n");
    device(4, "Anna's Mouse 11:22:33:AA:bb:cc\n", "a0:b1:c2:d3:e4:f5\n", "17\n", "1f0000 0 0 0 0\n", "903\n", "0\n", "0\n");
    device(5, "Pen\n", "\n", "b\n", "1c01 0 0 0 0 0\n", "0\n", "f000003\n", "1\n");
    device(6, "Screen\n", "\n", "b\n", "400 0 0 0 0 0\n", "0\n", "260800000000003\n", "2\n");
    device(7, "Stick\n", "\n", "7\n", "70000 0 0 0 0\n", "3\n", "0\n", "21\n");
    device(8, "Pad\n", "\n", "b\n", "7fdb000000000000 0 0 0 0\n", "0\n", "3003f\n", "0\n");
    device(9, "Power Button\n", "\n", "3\n", "8000 10000000000000 0\n", "0\n", "0\n", "0\n");
    device(11, "Lid Switch\n", "\n", "21\n", "0\n", "0\n", "0\n", "0\n");
    device(12, "Broken\n", "\n", "zz\n", "1 2 3 4 5 6 7 8 9 a b c d e f 10\n", "\n", "ffffffffffffffffff\n", "-1\n");
    file(12, "device/inhibited", "1\n");
    check(is(3, "keyboard") && is(10, "touchpad") && is(4, "mouse") && is(5, "tablet") && is(6, "touchscreen") && is(7, "trackpoint") &&
          is(8, "gamepad") && is(9, "buttons") && is(11, "switch") && is(12, "other"), "kinds of devices");

    out_len = 0;
    int o = open("/dev/null", O_WRONLY), keep = dup(STDOUT_FILENO);
    dup2(o, STDOUT_FILENO);
    check(list() == 0, "list");
    dup2(keep, STDOUT_FILENO);
    check(strstr(out, "INPUTS count=10\n") && strstr(out, "dev=/dev/input/event12 ") && strstr(out, "inhibited=yes") &&
          strstr(out, "event3 ") < strstr(out, "event10 "), "the list is complete and in order");
    check(!strstr(out, "SERIALMARK77") && !strstr(out, "11:22:33") && !strstr(out, "a0:b1:c2") && strstr(out, "Mouse xx:xx:xx:xx:xx:xx\""), "serial numbers and Bluetooth addresses");
    check(!strchr(out, '\x1b') && strstr(out, "name=\"ELAN ?[31m?Touchpad?\""), "names cannot add fields or control codes");

    check(load(10, &d) == 0, "touchpad");
    out_len = 0;
    put_device(&d, 1);
    put_type("key", &d.key, keys);
    put_type("abs", &d.abs, axes);
    check(strstr(out, "bus=0x18 id=04f3:3276 ver=0100") && strstr(out, "props=[POINTER,BUTTONPAD]") && strstr(out, "BTN_LEFT,BTN_TOOL_FINGER,") &&
          strstr(out, "codes=ABS_X,ABS_Y,ABS_MT_SLOT,"), "what a touchpad can do");
    out_len = 0;
    check(load(3, &d) == 0, "keyboard");
    put_type("key", &d.key, keys);
    check(strstr(out, "codes=1-83,85-") != NULL, "ranges of keys");
    check(load(1, &d) != 0 && load(999, &d) != 0, "no such device");

    check(event_number("event0") == 0 && event_number("event255") == 255 && event_number("event") == -1 && event_number("event01") == -1 &&
          event_number("event1000") == -1 && event_number("event1x") == -1 && event_number("event-1") == -1 && event_number("mouse0") == -1, "device numbers");
    strcpy(buf, "0a:1b:2c:3d:4e:5f");
    clean(buf);
    check(strcmp(buf, "xx:xx:xx:xx:xx:xx") == 0, "an address alone");

    /* The guarantee. fd 0 stands for the device: only the call matters. */
    static const struct { long nr; const char *what; } gone[] = {
        {SYS_read, "read"}, {SYS_readv, "readv"}, {SYS_pread64, "pread64"}, {SYS_preadv, "preadv"}, {SYS_preadv2, "preadv2"},
        {SYS_recvfrom, "recvfrom"}, {SYS_recvmsg, "recvmsg"}, {SYS_recvmmsg, "recvmmsg"}, {SYS_splice, "splice"}, {SYS_tee, "tee"},
        {SYS_sendfile, "sendfile"}, {SYS_copy_file_range, "copy_file_range"}, {SYS_mmap, "mmap"}, {SYS_mremap, "mremap"},
        {SYS_io_uring_setup, "io_uring_setup"}, {SYS_io_uring_enter, "io_uring_enter"}, {SYS_openat, "openat"}, {SYS_openat2, "openat2"},
        {SYS_execve, "execve"}, {SYS_socket, "socket"}, {SYS_sendmsg, "sendmsg"}, {SYS_dup, "dup"}, {SYS_fcntl, "fcntl"}, {SYS_ptrace, "ptrace"},
        {SYS_clone, "clone"}, {SYS_setresgid, "setresgid"}, {SYS_ppoll, "ppoll"}, {SYS_pidfd_getfd, "pidfd_getfd"}};
    for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); i++) check(after_open(gone[i].nr, -1, 0, 0, 0) == SIGSYS, gone[i].what);
    static const struct { unsigned long rq; const char *what; } live[] = {
        {EVIOCGKEY(96), "EVIOCGKEY"}, {EVIOCGSW(8), "EVIOCGSW"}, {EVIOCGLED(8), "EVIOCGLED"}, {EVIOCGSND(8), "EVIOCGSND"},
        {EVIOCGMTSLOTS(64), "EVIOCGMTSLOTS"}, {EVIOCGRAB, "EVIOCGRAB"}, {EVIOCREVOKE, "EVIOCREVOKE"}, {EVIOCGKEYCODE, "EVIOCGKEYCODE"},
        {EVIOCGKEYCODE_V2, "EVIOCGKEYCODE_V2"}, {EVIOCSCLOCKID, "EVIOCSCLOCKID"}, {EVIOCSMASK, "EVIOCSMASK"}, {EVIOCSABS(0), "EVIOCSABS"},
        {EVIOCSREP, "EVIOCSREP"}, {EVIOCSFF, "EVIOCSFF"}, {EVIOCGNAME(64), "EVIOCGNAME"}, {EVIOCGUNIQ(64), "EVIOCGUNIQ"},
        {EVIOCGABS(0) - 1, "below the axes"}, {EVIOCGABS(ABS_MAX) + 1, "above the axes"}, {0x5401 /* TCGETS */, "TCGETS"}};
    for (size_t i = 0; i < sizeof(live) / sizeof(live[0]); i++) check(after_open(SYS_ioctl, -1, (long)live[i].rq, 0, 0) == SIGSYS, live[i].what);
    check(after_open(SYS_ioctl, -1, EVIOCGID, 0, 0) == -EBADF && after_open(SYS_ioctl, -1, EVIOCGABS(0), 0, 0) == -EBADF &&
          after_open(SYS_ioctl, -1, EVIOCGABS(ABS_MAX), 0, 0) == -EBADF, "ID and axis ranges can be asked");
    check(after_open(SYS_write, 1, 0, 0, 0) != SIGSYS && after_open(SYS_write, 2, 0, 0, 0) != SIGSYS && after_open(SYS_write, 3, 0, 0, 0) == SIGSYS, "output goes to stdout and stderr only");
    return bad;
}
