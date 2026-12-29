/* ula-usb-ctl on a made-up sysfs: what must be left alone is recognised, a disk
 * that cannot be checked counts as in use, serial numbers stay out, and only
 * the files of one action are writable and only one ioctl is allowed.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_usb_ctl_main
#include "../../helpers/tier_b/ula-usb-ctl.c"
#undef main
#include <sys/wait.h>

static int bad;
static char out[65536], root[PATH_MAX], sys_dir[PATH_MAX + 8], dev_dir[PATH_MAX + 8];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static void parents(char *path) {
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0700) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
}
static void file(const char *dir, const char *name, const char *text) {
    char path[2 * PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s/%s", root, dir, name);
    parents(path);
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}
static void ln(const char *target, const char *name) {
    char path[2 * PATH_MAX], to[2 * PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    snprintf(to, sizeof(to), "%s/%s", root, target);
    parents(path);
    if (symlink(to, path) != 0) exit(2);
}
#define USB "sys/devices/pci/usb1/"
static void device(const char *port, int num, const char *class) {
    char dir[128], text[32], link[128];
    snprintf(dir, sizeof(dir), USB "%s", port);
    file(dir, "busnum", "1\n");
    snprintf(text, sizeof(text), "%d\n", num);
    file(dir, "devnum", text);
    snprintf(text, sizeof(text), "189:%d\n", num - 1);
    file(dir, "dev", text);
    file(dir, "bDeviceClass", class);
    file(dir, "maxchild", "0\n");
    file(dir, "serial", "SERIALMARK77\n");
    file(dir, "product", "Bad\x1b[31m \"name\"\n");
    file(dir, "power/control", "auto\n");
    snprintf(link, sizeof(link), "sys/bus/usb/devices/%s", port);
    ln(dir, link);
}
static void interface(const char *port, int n, const char *class, const char *sub, const char *proto, const char *driver) {
    char dir[128], drv[128];
    snprintf(dir, sizeof(dir), USB "%s/%s:1.%d", port, port, n);
    file(dir, "bInterfaceClass", class);
    file(dir, "bInterfaceSubClass", sub);
    file(dir, "bInterfaceProtocol", proto);
    if (!driver) return;
    snprintf(drv, sizeof(drv), "sys/bus/usb/drivers/%s", driver);
    file(drv, "bind", "");
    file(drv, "unbind", "");
    strcat(dir, "/driver");
    ln(drv, dir);
}
static int is_protected(const char *port, const char *as) {
    static struct device d;
    if (load(port, &d) != 0) return -1;
    const char *why = protected_as(&d);
    return as ? why && strstr(why, as) != NULL : why == NULL;
}
/* act() confines the process, so each call gets its own. */
static int run(const char *action, const char *port, const char *arg) {
    int p[2], st;
    if (pipe(p) != 0) exit(2);
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        dup2(p[1], 2);
        if (ula_sandbox_init_no_new_privs() != 0) _exit(99);
        int rc = act(action, port, arg);
        fflush(NULL);
        _exit(rc);
    }
    close(p[1]);
    size_t n = 0;
    ssize_t k;
    while ((k = read(p[0], out + n, sizeof(out) - 1 - n)) > 0) n += (size_t)k;
    out[n] = '\0';
    close(p[0]);
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 100;
}

int main(int argc, char **argv) {
    if (argc != 2 || !realpath(argv[1], root)) return 2;
    snprintf(sys_dir, sizeof(sys_dir), "%s/sys", root);
    snprintf(dev_dir, sizeof(dev_dir), "%s/dev", root);
    sys_root = sys_dir;
    dev_root = dev_dir;

    check(port_ok("1-4") && port_ok("12-4.2.1") && !port_ok("usb1") && !port_ok("1-4:1.0") && !port_ok("1-4.") && !port_ok("1-") && !port_ok("../1-4") && !port_ok(""), "bus-port syntax");
    check(busdev_ok("001:005") && !busdev_ok("1:5") && !busdev_ok("001:0055") && !busdev_ok("001/005"), "bus:dev syntax");
    check(driver_ok("snd-usb-audio") && !driver_ok("../usb") && !driver_ok("a/b") && !driver_ok("") && !driver_ok("x."), "driver syntax");
    check(driver_denied("usbhid") && driver_denied("hub") && driver_denied("usb") && !driver_denied("btusb"), "driver denylist");

    device("1-1", 2, "00\n"); /* wireless network adapter */
    interface("1-1", 0, "ff\n", "ff\n", "ff\n", "rtl8xxxu");
    device("1-2", 3, "ef\n"); /* headset with keys */
    interface("1-2", 0, "01\n", "01\n", "00\n", "snd-usb-audio");
    interface("1-2", 3, "03\n", "00\n", "00\n", "usbhid");
    device("1-3", 4, "09\n");
    interface("1-3", 0, "09\n", "00\n", "00\n", "hub");
    device("1-3.1", 5, "00\n"); /* hub that hides its class */
    interface("1-3.1", 0, "ff\n", "00\n", "00\n", NULL);
    file(USB "1-3.1", "maxchild", "4\n");
    device("1-4", 6, "00\n"); /* blocked by the system */
    device("1-5", 7, "00\n");
    interface("1-5", 0, "08\n", "06\n", "50\n", "usb-storage");
    file(USB "1-5/1-5:1.0/host6/block/sdb", "dev", "8:16\n");
    ln(USB "1-5/1-5:1.0/host6/block/sdb", "sys/block/sdb");
    device("1-6", 8, "e0\n"); /* Bluetooth */
    interface("1-6", 0, "e0\n", "01\n", "01\n", "btusb");
    device("1-7", 9, "00\n"); /* keyboard receiver with its own driver */
    interface("1-7", 0, "ff\n", "00\n", "00\n", "receiver");
    file("sys/devices/pci/usb1/1-7/1-7:1.0/0003:046D:C52B.0001", "x", "");
    ln("sys/devices/pci/usb1/1-7/1-7:1.0/0003:046D:C52B.0001", "sys/bus/hid/devices/0003:046D:C52B.0001");
    device("1-8", 10, "00\n");
    interface("1-8", 0, "ff\n", "00\n", "00\n", "usbfs");
    device("1-9", 11, "00\n"); /* its class cannot be read */
    interface("1-9", 0, "\n", "00\n", "00\n", NULL);

    check(is_protected("1-1", NULL) == 1, "a network adapter may be reset");
    check(is_protected("1-2", "input device") == 1, "a headset with keys is an input device");
    check(is_protected("1-3", "hub") == 1 && is_protected("1-3.1", "hub") == 1, "hubs");
    check(is_protected("1-4", "no interfaces") == 1, "a blocked device");
    check(is_protected("1-5", NULL) == 1, "a disk is checked by opening it");
    check(is_protected("1-6", NULL) == 1, "a Bluetooth adapter without keyboards");
    check(is_protected("1-7", "connected through it") == 1, "a receiver");
    check(is_protected("1-8", "usbfs") == 1, "a device in use by a program");
    check(is_protected("1-9", NULL) == -1, "unknown class: refused");

    int pfd[2];
    if (pipe(pfd) != 0) return 2;
    FILE *saved = stdout;
    stdout = fdopen(pfd[1], "w");
    check(list_devices() == ULA_EXIT_OK, "list");
    fclose(stdout);
    stdout = saved;
    out[read(pfd[0], out, sizeof(out) - 1)] = '\0';
    check(strstr(out, "USB 1-1 dev=001:002") && strstr(out, "name=\"Bad?[31m 'name'\"") && strstr(out, "drivers=storage:usb-storage disks=sdb") && !strstr(out, "SERIALMARK"), "list output");

    check(run("reset", "1-2", "") == ULA_EXIT_POLICY && run("rebind", "1-2", "snd-usb-audio") == ULA_EXIT_POLICY && run("autosuspend", "1-2", "auto") == ULA_EXIT_POLICY, "input devices are refused");
    check(run("reset", "2-9", "") == ULA_EXIT_UNAVAIL, "no such device");
    check(run("rebind", "1-1", "btusb") == ULA_EXIT_ERR, "a driver the device does not use");
    /* Files instead of device nodes: neither the disk nor the device is what sysfs says. */
    file("dev/bus/usb/001", "007", "");
    file("dev", "sdb", "");
    check(run("reset", "1-5", "") == ULA_EXIT_POLICY && strstr(out, "cannot check"), "a disk that cannot be checked counts as in use");
    file("dev/bus/usb/001", "002", "");
    check(run("reset", "1-1", "") == ULA_EXIT_ERR && strstr(out, "cannot open the device"), "not a device node");
    check(run("autosuspend", "1-5", "on") == ULA_EXIT_ERR || strstr(out, "USB_OK"), "power saving can be switched off for any disk");

    /* A Bluetooth LE keyboard is not below its adapter. */
    file("sys/devices/virtual/misc/uhid/0005:046D:B342.0002", "x", "");
    ln("sys/devices/virtual/misc/uhid/0005:046D:B342.0002", "sys/bus/hid/devices/0005:046D:B342.0002");
    check(is_protected("1-6", "Bluetooth") == 1 && is_protected("1-1", NULL) == 1, "a Bluetooth keyboard protects the adapter");

    /* Confined for one action. */
    static struct files f;
    snprintf(f.write[0], sizeof(f.write[0]), "%.3000s/bus/usb/drivers/rtl8xxxu/unbind", sys_dir);
    char other[PATH_MAX];
    snprintf(other, sizeof(other), "%.3000s/bus/usb/drivers/usbhid/unbind", sys_dir);
    if (ula_sandbox_init_no_new_privs() != 0 || confine(&f, 0) != 0) return 2;
    int fd = open(f.write[0], O_WRONLY);
    check(fd >= 0 && open(other, O_WRONLY) < 0 && errno == EACCES, "only the files of the action are writable");
    check(open("/etc/passwd", O_RDONLY) < 0, "nothing outside sysfs is readable");
    check(ioctl(fd, USBDEVFS_RESET, NULL) != 0 && errno == ENOTTY, "USBDEVFS_RESET passes the filter");
    check(ioctl(fd, USBDEVFS_SUBMITURB, NULL) != 0 && errno == EPERM && ioctl(fd, USBDEVFS_CONTROL, NULL) != 0 && errno == EPERM, "no other request does");
    return bad;
}
