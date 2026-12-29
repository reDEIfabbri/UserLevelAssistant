/* ula-kmod on a made-up system: order of loading and unloading, what must stay
 * loaded, which files are trusted, modprobe's configuration, what happens when
 * the kernel refuses, and the system call filter. Nothing is really loaded.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_kmod_main
#include "../../helpers/tier_c/ula-kmod.c"
#undef main

static int bad;
static char out[65536], root[PATH_MAX], calls[8192], refuse_load[256], refuse_unload[64];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n--- calls: %s\n--- output:\n%s\n", what, calls, out);
    bad = 1;
}
static void parents(char *path) {
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0755) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
}
static void full(char *path, size_t n, const char *name) { snprintf(path, n, "%s/%s", root, name); }
static void file(const char *name, const char *text) {
    char path[2 * PATH_MAX];
    full(path, sizeof(path), name);
    parents(path);
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0 || chmod(path, 0644) != 0) exit(2);
}
static void ln(const char *target, const char *name) {
    char path[2 * PATH_MAX], to[2 * PATH_MAX];
    full(path, sizeof(path), name);
    if (target[0] == '/') snprintf(to, sizeof(to), "%s", target);
    else full(to, sizeof(to), target);
    parents(path);
    if (symlink(to, path) != 0) exit(2);
}
static void mode(const char *name, mode_t m) {
    char path[2 * PATH_MAX];
    full(path, sizeof(path), name);
    if (chmod(path, m) != 0) exit(2);
}
static void gone(const char *name) {
    char path[2 * PATH_MAX];
    full(path, sizeof(path), name);
    if (unlink(path) != 0) exit(2);
}

/* The calls go to a pipe: reload makes them in a child process. */
static int log_fd = -1;
static long fake_load(int fd, const char *params, int flags) {
    char name[64] = "", line[PARAMS_LEN + 256];
    if (pread(fd, name, sizeof(name) - 1, 0) < 0) exit(2);
    snprintf(line, sizeof(line), "+%s(%s)%s ", name, params, flags == COMPRESSED_FILE ? "" : "!");
    if (*refuse_load && strstr(line, refuse_load)) { errno = EINVAL; return -1; }
    return write(log_fd, line, strlen(line)) > 0 ? 0 : -1;
}
static long fake_delete(const char *name) {
    char line[128];
    if (strcmp(name, refuse_unload) == 0) { errno = EAGAIN; return -1; }
    snprintf(line, sizeof(line), "-%s ", name);
    return write(log_fd, line, strlen(line)) > 0 ? 0 : -1;
}
static void slurp(int fd, char *buf, size_t size) {
    size_t n = 0;
    ssize_t k;
    while ((k = read(fd, buf + n, size - 1 - n)) > 0) n += (size_t)k;
    buf[n] = '\0';
    close(fd);
}
static int go(const char *action, const char *name, int dry, const char *p1, const char *p2) {
    int o[2], c[2], st;
    char *params[2] = {(char *)p1, (char *)p2};
    if (pipe(o) != 0 || pipe(c) != 0) exit(2);
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(o[1], 1);
        dup2(o[1], 2);
        log_fd = c[1];
        int rc = run(action, name, dry, params, p2 ? 2 : p1 ? 1 : 0);
        fflush(NULL);
        _exit(rc);
    }
    close(o[1]);
    close(c[1]);
    slurp(o[0], out, sizeof(out));
    slurp(c[0], calls, sizeof(calls));
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 100;
}
#define HAS(s) (strstr(out, s) != NULL)
#define DID(s) (strcmp(calls, s) == 0)

#define LIB "lib/modules/9.9/"
static void ko(const char *path, const char *name) {
    char p[512];
    snprintf(p, sizeof(p), LIB "%s", path);
    file(p, name);
}
static void drives(const char *mod, const char *device) {
    char a[256], b[600];
    snprintf(a, sizeof(a), "sys/bus/x/drivers/%s", mod);
    snprintf(b, sizeof(b), "sys/module/%s/drivers/x:%s", mod, mod);
    ln(a, b);
    snprintf(b, sizeof(b), "%s/dev0", a);
    ln(device, b);
}

/* Signal that ended a system call made under the filter, or 0. */
static int filtered(long nr, long a, long b, long c) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        if (ula_sandbox_init_no_new_privs() != 0 || confine() != 0) _exit(99);
        long r = syscall(nr, a, b, c);
        _exit(r == -1 ? 0 : 98);
    }
    int st;
    waitpid(pid, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : -WEXITSTATUS(st);
}

int main(int argc, char **argv) {
    umask(022);
    if (argc != 2 || !realpath(argv[1], root) || chmod(root, 0755) != 0) return 2;
    sys_root = root;
    trusted_uid = getuid();
    trusted_gid = getgid();
    do_finit = fake_load;
    do_delete = fake_delete;
    snprintf(release_dir, sizeof(release_dir), "%.4000s/lib/modules/9.9", root);

    check(valid_name("snd-hda_intel") && !valid_name("") && !valid_name("a/b") && !valid_name("..") && !valid_name("-f") && !valid_name("a b") && !valid_name("a;b"), "module names");
    check(valid_param("power_save=0") && valid_param("debug") && !valid_param("a b") && !valid_param("a=/x") && !valid_param("a=\"b\"") && !valid_param("-f") && !valid_param("=1") && !valid_param(""), "parameters");
    check(has_key("10000 0 0 0", 256 - 48) && has_key("1000000000000000 40000000", 30) && has_key("1000000000000000 0", 124) && !has_key("0", 700), "key bitmap");

    file(LIB "modules.dep",
         "kernel/net/cfg.ko.xz: kernel/net/rf-kill.ko.xz\n"
         "kernel/net/rf-kill.ko.xz:\n"
         "kernel/drivers/net/wifi.ko.xz: kernel/net/cfg.ko.xz kernel/net/rf-kill.ko.xz\n"
         "kernel/drivers/net/wifimvm.ko.xz: kernel/drivers/net/wifi.ko.xz kernel/net/cfg.ko.xz kernel/net/rf-kill.ko.xz\n"
         "kernel/fs/ext9.ko.xz:\nkernel/drivers/ata/diskdrv.ko.xz:\nkernel/drivers/usb/host/hostpci.ko.xz:\n"
         "kernel/drivers/hid/keys.ko.xz:\nkernel/sound/hda.ko.xz:\nkernel/drivers/bluetooth/btusb.ko.xz:\n"
         "kernel/drivers/net/off.ko.xz:\nkernel/drivers/net/netconsole.ko.xz:\nkernel/x/link.ko.xz:\nkernel/x/loose.ko.xz:\n"
         "kernel/x/zst.ko.zst:\nkernel/loosedir/m.ko.xz:\n../../evil.ko.xz:\n/tmp/abs.ko.xz:\nupdates/dkms/third.ko.xz:\n"
         "kernel/x/plain.ko:\nkernel/x/permanent.ko.xz:\nkernel/x/tun_nel.ko.xz:\n");
    file(LIB "modules.builtin", "kernel/drivers/pci/virtio_pci.ko\n");
    static const char *const kos[][2] = {
        {"kernel/net/cfg.ko.xz", "cfg"}, {"kernel/net/rf-kill.ko.xz", "rf_kill"}, {"kernel/drivers/net/wifi.ko.xz", "wifi"},
        {"kernel/drivers/net/wifimvm.ko.xz", "wifimvm"}, {"kernel/fs/ext9.ko.xz", "ext9"}, {"kernel/sound/hda.ko.xz", "hda"},
        {"kernel/drivers/net/off.ko.xz", "off"}, {"kernel/drivers/net/netconsole.ko.xz", "netconsole"}, {"kernel/x/real.ko.xz", "link"},
        {"kernel/x/loose.ko.xz", "loose"}, {"kernel/x/zst.ko.zst", "zst"}, {"kernel/loosedir/m.ko.xz", "m"},
        {"updates/dkms/third.ko.xz", "third"}, {"kernel/x/plain.ko", "plain"}, {"kernel/x/tun_nel.ko.xz", "tun_nel"}};
    for (size_t i = 0; i < sizeof(kos) / sizeof(kos[0]); i++) ko(kos[i][0], kos[i][1]);
    file("lib/evil.ko.xz", "evil");
    ln(LIB "kernel/x/real.ko.xz", LIB "kernel/x/link.ko.xz");
    mode(LIB "kernel/x/loose.ko.xz", 0666);
    mode(LIB "kernel/loosedir", 0777);
    file("sys/module/compression", "xz\n");
    file("proc/cmdline", "BOOT_IMAGE=/x quiet wifi.led=1 wifi-x.led=2 other.wifi.a=1 cfg.dom=\"a b\" rf-kill.x\n");
    file("etc/modprobe.d/a.conf", "# options wifi no=1\noptions wifi \\\n  amsdu=1 bt=0\nblacklist hda\ninstall off /bin/false\n");
    file("usr/lib/modprobe.d/a.conf", "options wifi hidden=1\n"); /* /etc wins */
    file("usr/lib/modprobe.d/b.conf", "options cfg last=1");
    ln("/dev/null", "etc/modprobe.d/masked.conf");
    file("proc/modules", "ext9 1 1 - Live 0x0\n");

    /* load */
    check(go("load", "wifi", 0, "power=0", "x=a_b-c") == 0 && DID("+rf_kill(x) +cfg(last=1 dom=\"a b\") +wifi(amsdu=1 bt=0 led=1 power=0 x=a_b-c) "), "dependencies first; configuration before the new parameters");
    check(HAS("PARAM power not visible") && HAS("options in /etc/modprobe.d/a.conf") && HAS("from the kernel command line"), "what took effect and where it came from is shown");
    check(go("load", "wifi", 1, "power=0", NULL) == 0 && DID("") && HAS("LOAD rf_kill cfg wifi\n") && HAS("params=\"power=0\""), "a dry run does nothing");
    check(go("load", "nosuch", 0, NULL, NULL) == 1 && HAS("KMOD_NOT_FOUND"), "unknown module");
    check(go("unload", "virtio_pci", 0, NULL, NULL) == 1 && HAS("KMOD_BUILTIN"), "built-in module");
    check(go("load", "off", 0, NULL, NULL) == 3 && DID("") && HAS("administrator"), "an install line turns a module off");
    check(go("load", "netconsole", 0, NULL, NULL) == 3 && DID(""), "forbidden module");
    check(go("load", "link", 0, NULL, NULL) == 3 && DID(""), "a symlink is not followed");
    check(go("load", "loose", 0, NULL, NULL) == 3 && DID(""), "a file others may write");
    check(go("load", "m", 0, NULL, NULL) == 3 && DID(""), "a directory others may write");
    check(go("load", "evil", 0, NULL, NULL) == 3 && DID(""), "a path that leaves the module directory");
    check(go("load", "abs", 0, NULL, NULL) == 3 && DID(""), "an absolute path");
    check(go("load", "zst", 0, NULL, NULL) == 4 && DID(""), "a compression the kernel cannot unpack");
    check(go("load", "plain", 0, NULL, NULL) == 0 && DID("+plain()! "), "an uncompressed module");
    check(go("load", "hda", 0, NULL, NULL) == 0 && HAS("hda is blacklisted in /etc/modprobe.d/a.conf"), "a blacklisted module is pointed out");
    check(go("load", "third", 1, NULL, NULL) == 0 && HAS("not part of the distribution"), "a third-party module is pointed out");
    trusted_uid++;
    check(go("load", "plain", 0, NULL, NULL) == 3 && DID(""), "files of another user");
    trusted_uid--;
    mode("etc/modprobe.d/a.conf", 0664);
    check(go("load", "plain", 0, NULL, NULL) == 3 && DID(""), "a configuration file others may write");
    mode("etc/modprobe.d/a.conf", 0644);
    snprintf(refuse_load, sizeof(refuse_load), "+cfg(");
    check(go("load", "wifi", 0, NULL, NULL) == 1 && DID("+rf_kill(x) ") && HAS("KMOD_FAILED load cfg"), "stops at a dependency that fails");
    refuse_load[0] = '\0';

    /* unload and reload */
    file("proc/modules",
         "wifimvm 1 0 - Live 0x0\nwifi 1 1 wifimvm, Live 0x0\ncfg 1 2 wifimvm,wifi, Live 0x0\nrf_kill 1 1 cfg, Live 0x0\n"
         "ext9 1 1 - Live 0x0\ndiskdrv 1 0 - Live 0x0\nhostpci 1 0 - Live 0x0\nkeys 1 0 - Live 0x0\nhda 1 0 - Live 0x0\n"
         "btusb 1 0 - Live 0x0\npermanent 1 0 [permanent], Live 0x0\ntun_nel 1 0 - Live 0x0\nbusy 1 3 - Live 0x0\ncoming 1 0 - Loading 0x0\n");
    file("sys/devices/pci/a/net/wlan0/operstate", "up\n");
    drives("wifi", "sys/devices/pci/a");
    file("sys/devices/pci/b/ata1/host0/block/sda/size", "1\n");
    drives("diskdrv", "sys/devices/pci/b");
    file("sys/devices/pci/c/usb1/1-1/hid/input/input3/capabilities/key", "1000000000007 ff9f207ac14057ff febeffdfffefffff fffffffffffffffe\n");
    drives("hostpci", "sys/devices/pci/c");
    drives("keys", "sys/devices/pci/c/usb1/1-1/hid");
    file("sys/devices/pci/d/sound/card0/input9/capabilities/key", "0\n");
    file("sys/devices/pci/d/input/input10/capabilities/key", "100000 0 0 0\n"); /* KEY_CAMERA */
    drives("hda", "sys/devices/pci/d");
    file("sys/class/net/vpn0/uevent", "DEVTYPE=tun_nel\nINTERFACE=vpn0\n");

    check(go("load", "wifi", 0, NULL, NULL) == 0 && DID("") && HAS("already_loaded"), "already loaded");
    check(go("load", "wifi", 0, "a=1", NULL) == 1 && DID(""), "parameters for a loaded module need reload");
    check(go("unload", "nosuch", 0, NULL, NULL) == 0 && DID("") && HAS("not_loaded"), "not loaded");
    check(go("unload", "wifi", 0, NULL, NULL) == 1 && DID("") && HAS("used by the modules wifimvm"), "unload does not take other modules along");
    check(go("unload", "wifimvm", 0, NULL, NULL) == 0 && DID("-wifimvm "), "unload");
    check(go("reload", "wifi", 1, "p=1", NULL) == 0 && DID("") && HAS("UNLOAD wifimvm wifi\nLOAD wifi\nLOAD AGAIN wifimvm\n") && HAS("wlan0 (up)"), "the plan names every module and the connection");
    check(go("reload", "wifi", 0, "p=1", NULL) == 0 && DID("-wifimvm -wifi +wifi(amsdu=1 bt=0 led=1 p=1) +wifimvm() "), "reload with the module that uses it");
    snprintf(refuse_load, sizeof(refuse_load), "p=1");
    check(go("reload", "wifi", 0, "p=1", NULL) == 1 && DID("-wifimvm -wifi +wifi(amsdu=1 bt=0 led=1) +wifimvm() ") && HAS("KMOD_RESTORED yes"), "refused parameters: the driver comes back without them");
    refuse_load[0] = '\0';
    snprintf(refuse_unload, sizeof(refuse_unload), "wifi");
    check(go("reload", "wifi", 0, NULL, NULL) == 1 && DID("-wifimvm +wifimvm() ") && HAS("KMOD_RESTORED yes"), "in use after all: what was unloaded comes back");
    refuse_unload[0] = '\0';
    check(go("reload", "nosuch", 0, NULL, NULL) == 1 && DID(""), "reload of an unknown module");
    gone(LIB "kernel/drivers/net/wifimvm.ko.xz");
    check(go("reload", "wifi", 0, NULL, NULL) == 1 && DID(""), "nothing is unloaded if a file is missing for the way back");

    check(go("unload", "ext9", 0, NULL, NULL) == 3 && DID(""), "a file system in use");
    check(go("unload", "diskdrv", 0, NULL, NULL) == 3 && go("reload", "diskdrv", 0, NULL, NULL) == 3 && DID("") && HAS("disk sda"), "the driver of a disk, although its use count is 0");
    check(go("unload", "keys", 0, NULL, NULL) == 3 && DID(""), "the driver of a keyboard");
    check(go("unload", "hostpci", 0, NULL, NULL) == 3 && DID(""), "the USB controller of a keyboard");
    check(go("unload", "hda", 0, NULL, NULL) == 0 && DID("-hda "), "jack sensors and webcam buttons are no keyboards");
    check(go("unload", "btusb", 0, NULL, NULL) == 0, "Bluetooth without input devices");
    file("sys/bus/hid/devices/0005:046D:B33C.0004", "");
    check(go("unload", "btusb", 0, NULL, NULL) == 3 && DID(""), "Bluetooth with a keyboard");
    check(go("unload", "permanent", 0, NULL, NULL) == 1 && DID(""), "a permanent module");
    check(go("unload", "busy", 0, NULL, NULL) == 1 && DID(""), "a module in use");
    check(go("unload", "coming", 0, NULL, NULL) == 1 && DID(""), "a module that is being loaded");
    check(go("unload", "tun_nel", 0, NULL, NULL) == 0 && HAS("the interface vpn0 is removed"), "a virtual interface is pointed out");
    if (getuid() != 0) {
        gone("sys/devices/pci/c/usb1/1-1/hid/input/input3/capabilities/key");
        check(go("unload", "keys", 0, NULL, NULL) == 3, "an input device that cannot be checked counts as a keyboard");
        mode("sys/devices/pci/d/sound", 0);
        check(go("unload", "hda", 0, NULL, NULL) == 3 && DID(""), "a device that cannot be checked");
        mode("sys/devices/pci/d/sound", 0755);
    }
    file("proc/sys/kernel/modules_disabled", "1\n");
    check(go("load", "plain", 0, NULL, NULL) == 4 && DID(""), "module loading switched off");

    /* the filter: fd -1 and an empty name, so nothing can happen even as root */
    out[0] = calls[0] = '\0';
    check(filtered(SYS_finit_module, -1, (long)"", 0) == 0 && filtered(SYS_finit_module, -1, (long)"", COMPRESSED_FILE) == 0, "a normal load reaches the kernel");
    check(filtered(SYS_finit_module, -1, (long)"", 1) == SIGSYS && filtered(SYS_finit_module, -1, (long)"", 6) == SIGSYS, "a load without version checks is stopped");
    check(filtered(SYS_delete_module, (long)"", O_NONBLOCK, 0) == 0 && filtered(SYS_delete_module, (long)"", O_NONBLOCK | O_TRUNC, 0) == SIGSYS && filtered(SYS_delete_module, (long)"", 0, 0) == SIGSYS, "a forced removal is stopped");
    check(filtered(SYS_init_module, 0, 0, (long)"") == SIGSYS, "a module from memory is stopped");
    check(filtered(SYS_openat, AT_FDCWD, (long)"/etc/passwd", O_RDONLY) == 0 && filtered(SYS_socket, 1, 1, 0) == 0 && filtered(SYS_openat, AT_FDCWD, (long)"/proc/modules", O_RDWR) == 0, "no other files, no sockets, no writing");
    check(filtered(SYS_openat, AT_FDCWD, (long)"/proc/modules", O_RDONLY) == -98, "its own files can be read");
    return bad;
}
