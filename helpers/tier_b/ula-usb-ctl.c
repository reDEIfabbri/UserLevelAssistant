/* ula-usb-ctl: list USB devices, reset a hung one, switch its power saving, or
 * unbind and bind its driver again.
 *
 * It must never cut off the operator's keyboard or a disk in use. Refused are:
 * hubs; devices with an input (HID) interface, or with an input device behind
 * them, such as a Bluetooth adapter with a wireless keyboard; devices without
 * interfaces, which the system has blocked, so that nobody can tell what they
 * are; devices that another program drives through usbfs; and disks in use.
 *
 * The checks run without a capability. Then Landlock leaves only the files of
 * this one action writable, CAP_DAC_OVERRIDE is effective while they are
 * opened, and is dropped for good. The device's disks are opened with O_EXCL,
 * which fails if anything (a mount, LVM, RAID, encryption, swap) uses them and
 * keeps others from starting to. Then the checks run again, and only then does
 * something happen. The only ioctl allowed is USBDEVFS_RESET. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/usbdevice_fs.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define MAX_INTERFACES 32
#define MAX_DISKS 16

static const char *sys_root = "/sys"; /* tests/c/usb_ctl.c points them at made-up trees */
static const char *dev_root = "/dev";

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-usb-ctl list\n"
                    "       ula-usb-ctl reset <bus:dev | bus-port>            e.g. 001:005 or 1-4.2\n"
                    "       ula-usb-ctl autosuspend <bus-port> <on|auto>      on = never sleep\n"
                    "       ula-usb-ctl rebind <bus-port> <driver>\n");
}

/* ---- names ----------------------------------------------------------------- */

/* 1-4 or 1-4.2.1 */
static int port_ok(const char *s) {
    size_t n = strspn(s, "0123456789");
    if (n < 1 || n > 3 || s[n] != '-') return 0;
    const char *p = s + n + 1;
    if (strlen(s) > 24) return 0;
    for (;;) {
        n = strspn(p, "0123456789");
        if (n < 1 || n > 3) return 0;
        p += n;
        if (!*p) return 1;
        if (*p++ != '.') return 0;
    }
}

static int busdev_ok(const char *s) {
    return strlen(s) == 7 && s[3] == ':' && strspn(s, "0123456789") == 3 && strspn(s + 4, "0123456789") == 3;
}

static int driver_ok(const char *s) {
    size_t n = strlen(s);
    return n > 0 && n < 32 && strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == n;
}

static int driver_denied(const char *s) {
    static const char *const no[] = { "usbhid", "hid-generic", "usbkbd", "usbmouse", "hub", "usb", "usbfs", NULL };
    for (int i = 0; no[i]; i++) {
        if (strcmp(s, no[i]) == 0) return 1;
    }
    return 0;
}

/* ---- sysfs ----------------------------------------------------------------- */

/* First line of <dir>/<name>, printable ASCII only (devices choose their own
 * names); 0 = not there. */
static int get(const char *dir, const char *name, char *out, size_t sz) {
    char path[PATH_MAX], raw[512];
    out[0] = '\0';
    if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, raw, sizeof(raw) - 1);
    close(fd);
    size_t k = 0;
    for (ssize_t i = 0; i < n && raw[i] != '\n' && k + 1 < sz; i++) {
        unsigned char c = (unsigned char)raw[i];
        out[k++] = c < 32 || c > 126 ? '?' : c == '"' ? '\'' : (char)c;
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = '\0';
    return k > 0;
}

static int visible(const struct dirent *d) { return d->d_name[0] != '.'; }
static int by_number(const struct dirent **a, const struct dirent **b) { return strverscmp((*a)->d_name, (*b)->d_name); }
/* -1 = the directory cannot be read */
static int list_dir(const char *path, struct dirent ***names) {
    int n = scandir(path, names, visible, by_number);
    if (n < 0) *names = NULL;
    return n;
}
static void list_free(struct dirent **names, int n) {
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
}

struct interface {
    char name[40]; /* 1-4:1.0 */
    int class, subclass, protocol;
    char driver[32]; /* "" = none */
};

struct disk {
    char name[32]; /* sdb */
    unsigned major, minor;
};

struct device {
    char port[32];
    char dir[PATH_MAX]; /* the real directory below /sys/devices */
    int bus, num, class, hub;
    unsigned major, minor;
    int nif, ndisk;
    struct interface iface[MAX_INTERFACES];
    struct disk disk[MAX_DISKS];
};

static int hex(const char *dir, const char *name) {
    char s[16], *end;
    if (!get(dir, name, s, sizeof(s))) return -1;
    long v = strtol(s, &end, 16);
    return *end || v < 0 || v > 0xffff ? -1 : (int)v;
}

static int decimal(const char *dir, const char *name) {
    char s[16], *end;
    if (!get(dir, name, s, sizeof(s))) return -1;
    long v = strtol(s, &end, 10);
    return *end || v < 0 || v > 99999 ? -1 : (int)v;
}

static int is_below(const char *path, const char *dir) {
    size_t n = strlen(dir);
    return strncmp(path, dir, n) == 0 && path[n] == '/';
}

/* Reads the device at <port>. 0 = ok, -1 = it is not there or cannot be read. */
static int load(const char *port, struct device *d) {
    char path[PATH_MAX];
    memset(d, 0, sizeof(*d));
    snprintf(d->port, sizeof(d->port), "%s", port);
    snprintf(path, sizeof(path), "%s/bus/usb/devices/%s", sys_root, port);
    if (!realpath(path, d->dir)) return -1;
    char devno[24];
    d->bus = decimal(d->dir, "busnum");
    d->num = decimal(d->dir, "devnum");
    d->class = hex(d->dir, "bDeviceClass");
    d->hub = d->class == 0x09 || decimal(d->dir, "maxchild") > 0;
    if (d->bus < 1 || d->num < 1 || d->class < 0 || !get(d->dir, "dev", devno, sizeof(devno)) || sscanf(devno, "%u:%u", &d->major, &d->minor) != 2) return -1;

    struct dirent **e;
    int n = list_dir(d->dir, &e), rc = n < 0 ? -1 : 0;
    size_t plen = strlen(port);
    for (int i = 0; i < n && rc == 0; i++) {
        const char *name = e[i]->d_name;
        if (strncmp(name, port, plen) != 0 || name[plen] != ':') continue;
        if (d->nif == MAX_INTERFACES || strlen(name) >= sizeof(d->iface[0].name)) {
            rc = -1;
            break;
        }
        struct interface *f = &d->iface[d->nif];
        char idir[PATH_MAX], link[PATH_MAX];
        if ((size_t)snprintf(idir, sizeof(idir), "%s/%s", d->dir, name) >= sizeof(idir) - 16) {
            rc = -1;
            break;
        }
        snprintf(f->name, sizeof(f->name), "%.39s", name);
        f->class = hex(idir, "bInterfaceClass");
        f->subclass = hex(idir, "bInterfaceSubClass");
        f->protocol = hex(idir, "bInterfaceProtocol");
        if (f->class < 0) rc = -1;
        if (f->class == 0x09) d->hub = 1;
        strcat(idir, "/driver");
        ssize_t k = readlink(idir, link, sizeof(link) - 1);
        if (k > 0) {
            link[k] = '\0';
            const char *base = strrchr(link, '/');
            snprintf(f->driver, sizeof(f->driver), "%.31s", base ? base + 1 : link);
        }
        d->nif++;
    }
    list_free(e, n);
    if (rc != 0) return -1;

    snprintf(path, sizeof(path), "%s/block", sys_root);
    n = list_dir(path, &e);
    for (int i = 0; i < n && rc == 0; i++) {
        char real[PATH_MAX];
        if ((size_t)snprintf(path, sizeof(path), "%s/block/%s", sys_root, e[i]->d_name) >= sizeof(path) || !realpath(path, real) || !is_below(real, d->dir)) continue;
        struct disk *k = &d->disk[d->ndisk];
        if (d->ndisk == MAX_DISKS || strlen(e[i]->d_name) >= sizeof(k->name) || !get(real, "dev", devno, sizeof(devno)) ||
            sscanf(devno, "%u:%u", &k->major, &k->minor) != 2) {
            rc = -1;
            break;
        }
        snprintf(k->name, sizeof(k->name), "%.31s", e[i]->d_name);
        d->ndisk++;
    }
    list_free(e, n);
    return rc;
}

static int is_bluetooth(const struct device *d) {
    for (int i = 0; i < d->nif; i++) {
        if ((d->iface[i].class == 0xe0 && d->iface[i].subclass == 0x01 && d->iface[i].protocol == 0x01) || strcmp(d->iface[i].driver, "btusb") == 0) return 1;
    }
    return 0;
}

/* Why the device must be left alone; NULL = nothing found. Disks in use are
 * found later, by opening them. */
static const char *protected_as(const struct device *d) {
    if (d->hub) return "hub: everything behind it would be cut off";
    if (d->nif == 0) return "no interfaces: the system has blocked the device or it is not set up, so nobody can tell what it is";
    for (int i = 0; i < d->nif; i++) {
        if (d->iface[i].class == 0x03) return "input device (keyboard, mouse, or keys on a headset)";
        if (strcmp(d->iface[i].driver, "usbfs") == 0) return "another program uses it directly (usbfs)";
    }
    /* Input devices behind it: a receiver with its own driver, or a Bluetooth
     * adapter. Bluetooth LE keyboards are not below their adapter in sysfs
     * (uhid), so any Bluetooth input device protects every adapter. */
    char path[PATH_MAX], real[PATH_MAX];
    snprintf(path, sizeof(path), "%s/bus/hid/devices", sys_root);
    struct dirent **e;
    int n = list_dir(path, &e);
    const char *why = n < 0 && errno != ENOENT ? "cannot list the input devices" : NULL;
    for (int i = 0; i < n && !why; i++) {
        if ((size_t)snprintf(path, sizeof(path), "%s/bus/hid/devices/%s", sys_root, e[i]->d_name) >= sizeof(path)) continue;
        if (realpath(path, real) && is_below(real, d->dir)) why = "input devices are connected through it";
        else if (strncmp(e[i]->d_name, "0005:", 5) == 0 && is_bluetooth(d)) why = "a Bluetooth keyboard, mouse or controller is connected";
    }
    list_free(e, n);
    return why;
}

/* bus:dev -> port */
static int find_port(const char *busdev, char *out, size_t sz) {
    int bus = atoi(busdev), num = atoi(busdev + 4), found = 0;
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/bus/usb/devices", sys_root);
    struct dirent **e;
    int n = list_dir(path, &e);
    for (int i = 0; i < n && !found; i++) {
        if (strchr(e[i]->d_name, ':')) continue;
        if ((size_t)snprintf(path, sizeof(path), "%s/bus/usb/devices/%s", sys_root, e[i]->d_name) >= sizeof(path)) continue;
        if (decimal(path, "busnum") == bus && decimal(path, "devnum") == num) {
            snprintf(out, sz, "%.31s", e[i]->d_name);
            found = 1;
        }
    }
    list_free(e, n);
    return found;
}

/* ---- list ------------------------------------------------------------------ */

static const char *class_name(int c) {
    switch (c) {
    case 0x01: return "audio";
    case 0x02: case 0x0a: return "serial/network";
    case 0x03: return "input";
    case 0x06: return "camera/phone";
    case 0x07: return "printer";
    case 0x08: return "storage";
    case 0x09: return "hub";
    case 0x0b: return "smartcard";
    case 0x0e: return "video";
    case 0xe0: return "wireless";
    case 0xff: return "vendor";
    default: return "other";
    }
}

static int list_devices(void) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/bus/usb/devices", sys_root);
    struct dirent **e;
    int n = list_dir(path, &e), shown = 0;
    static struct device d;
    for (int i = 0; i < n; i++) {
        if (!port_ok(e[i]->d_name) || load(e[i]->d_name, &d) != 0) continue;
        char maker[40], product[56], vid[8], pid[8], speed[16], control[8], status[16];
        get(d.dir, "manufacturer", maker, sizeof(maker));
        get(d.dir, "product", product, sizeof(product));
        get(d.dir, "idVendor", vid, sizeof(vid));
        get(d.dir, "idProduct", pid, sizeof(pid));
        get(d.dir, "speed", speed, sizeof(speed));
        get(d.dir, "power/control", control, sizeof(control));
        get(d.dir, "power/runtime_status", status, sizeof(status));
        printf("USB %s dev=%03d:%03d id=%s:%s name=\"%s%s%s\" speed=%sM autosuspend=%s power=%s", d.port, d.bus, d.num, vid, pid, maker,
               maker[0] && product[0] ? " " : "", product, speed, control[0] ? control : "?", status[0] ? status : "?");
        for (int k = 0; k < d.nif; k++) printf("%s%s:%s", k ? "," : " drivers=", class_name(d.iface[k].class), d.iface[k].driver[0] ? d.iface[k].driver : "none");
        for (int k = 0; k < d.ndisk; k++) printf("%s%s", k ? "," : " disks=", d.disk[k].name);
        const char *why = protected_as(&d);
        if (why) printf(" protected=\"%s\"", why);
        putchar('\n');
        shown++;
    }
    list_free(e, n);
    if (shown) return ULA_EXIT_OK;
    fprintf(stderr, "UNAVAILABLE: no USB devices\n");
    return ULA_EXIT_UNAVAIL;
}

/* ---- actions --------------------------------------------------------------- */

static int only_usb_reset(void) {
    const struct sock_filter f[] = {
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ioctl, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)USBDEVFS_RESET, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

struct files {
    char write[2][PATH_MAX]; /* "" = unused */
    char disk[MAX_DISKS][PATH_MAX];
    int fd[2], disk_fd[MAX_DISKS];
};

static int confine(const struct files *f, int ndisk) {
    char r1[PATH_MAX], r2[PATH_MAX], r3[PATH_MAX], r4[PATH_MAX];
    struct ula_landlock_rule rules[4 + 2 + MAX_DISKS];
    size_t k = 0;
    snprintf(r1, sizeof(r1), "%s/bus", sys_root);
    snprintf(r2, sizeof(r2), "%s/devices", sys_root);
    snprintf(r3, sizeof(r3), "%s/block", sys_root);
    snprintf(r4, sizeof(r4), "%s/class/block", sys_root);
    rules[k++] = (struct ula_landlock_rule){ r1, ula_ll_ro_mask(), 1 };
    rules[k++] = (struct ula_landlock_rule){ r2, ula_ll_ro_mask(), 1 };
    rules[k++] = (struct ula_landlock_rule){ r3, ula_ll_ro_mask(), 1 };
    rules[k++] = (struct ula_landlock_rule){ r4, ula_ll_ro_mask(), 1 };
    for (int i = 0; f && i < 2; i++) {
        if (f->write[i][0]) rules[k++] = (struct ula_landlock_rule){ f->write[i], ula_ll_rw_mask(), 0 };
    }
    for (int i = 0; f && i < ndisk; i++) rules[k++] = (struct ula_landlock_rule){ f->disk[i], ula_ll_ro_mask(), 0 };
    if (ula_sandbox_apply_landlock(rules, k) != 0 || (!f && ula_sandbox_files_read_only() != 0) || only_usb_reset() != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the helper\n");
        return -1;
    }
    return 0;
}

/* Opens a device node that must be the one sysfs names. */
static int open_node(const char *path, int flags, mode_t type, unsigned major, unsigned minor) {
    int fd = open(path, flags | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;
    if (fd < 0) return -1;
    if (fstat(fd, &st) == 0 && (st.st_mode & S_IFMT) == type && st.st_rdev == makedev(major, minor)) return fd;
    close(fd);
    errno = ENXIO;
    return -1;
}

static int deny(const struct device *d, const char *action, const char *why) {
    fprintf(stderr, "SECURITY_DENY: %s of USB device %s refused: %s\n", action, d->port, why);
    return ULA_EXIT_POLICY;
}

static int same_device(const struct device *a, const struct device *b) {
    return a->bus == b->bus && a->num == b->num && a->major == b->major && a->minor == b->minor && strcmp(a->dir, b->dir) == 0 &&
           a->nif == b->nif && a->ndisk == b->ndisk && memcmp(a->iface, b->iface, sizeof(a->iface)) == 0 && memcmp(a->disk, b->disk, sizeof(a->disk)) == 0;
}

static int put(int fd, const char *s) {
    size_t n = strlen(s);
    return write(fd, s, n) == (ssize_t)n ? 0 : -1;
}

static int do_reset(const struct device *d, struct files *f) {
    static struct device now;
    int rc = ioctl(f->fd[0], USBDEVFS_RESET, NULL), err = errno;
    if (rc != 0 && err != ENODEV) {
        fprintf(stderr, "USB_ERROR reset dev=%s: %s. Unplug the device and plug it in again\n", d->port, strerror(err));
        return ULA_EXIT_ERR;
    }
    if (rc != 0 || load(d->port, &now) != 0 || now.num != d->num) {
        printf("USB_OK action=reset dev=%s NOTE: the device logged off and comes back as a new one; see ula-usb-ctl list\n", d->port);
        return ULA_EXIT_OK;
    }
    printf("USB_OK action=reset dev=%s", d->port);
    for (int i = 0; i < now.nif; i++) printf("%s%s", i ? "," : " drivers=", now.iface[i].driver[0] ? now.iface[i].driver : "none");
    putchar('\n');
    return ULA_EXIT_OK;
}

static int do_autosuspend(const struct device *d, struct files *f, const char *value) {
    char old[8], now[8];
    get(d->dir, "power/control", old, sizeof(old));
    if (put(f->fd[0], value) != 0 || !get(d->dir, "power/control", now, sizeof(now)) || strcmp(now, value) != 0) {
        fprintf(stderr, "USB_ERROR autosuspend dev=%s: %s\n", d->port, errno ? strerror(errno) : "the kernel did not take the value");
        return ULA_EXIT_ERR;
    }
    printf("USB_OK action=autosuspend dev=%s old=%s control=%s until=unplugged or reboot\n", d->port, old, now);
    if (strcmp(old, now) != 0) printf("undo: ula-usb-ctl autosuspend %s %s\n", d->port, old);
    return ULA_EXIT_OK;
}

static int do_rebind(const struct device *d, struct files *f, const char *driver) {
    static struct device now;
    int done = 0;
    for (int i = 0; i < d->nif; i++) {
        const struct interface *it = &d->iface[i];
        int bound = strcmp(it->driver, driver) == 0;
        if (!bound && it->driver[0]) continue; /* belongs to another driver */
        /* One driver can hold several interfaces and lets go of all at once. */
        if (bound && put(f->fd[0], it->name) != 0 && errno != ENODEV) {
            fprintf(stderr, "USB_ERROR rebind dev=%s: unbind %s: %s\n", d->port, it->name, strerror(errno));
            return ULA_EXIT_ERR;
        }
        done += bound;
    }
    int err = 0;
    for (int i = 0; i < d->nif; i++) {
        const struct interface *it = &d->iface[i];
        if (strcmp(it->driver, driver) != 0 && it->driver[0]) continue;
        /* EBUSY: bound already with an earlier interface. ENODEV: not for this driver. */
        if (put(f->fd[1], it->name) != 0 && errno != EBUSY && strcmp(it->driver, driver) == 0) err = errno;
    }
    int bound = 0;
    if (load(d->port, &now) == 0) {
        for (int i = 0; i < now.nif; i++) bound += strcmp(now.iface[i].driver, driver) == 0;
    }
    if (bound == 0 || bound < done) {
        fprintf(stderr, "USB_ERROR rebind dev=%s: %s has %d of %d interfaces%s%s. Try: ula-usb-ctl reset %s\n", d->port, driver, bound, done ? done : d->nif,
                err ? ": " : "", err ? strerror(err) : "", d->port);
        return ULA_EXIT_ERR;
    }
    printf("USB_OK action=rebind dev=%s driver=%s interfaces=%d\n", d->port, driver, bound);
    return ULA_EXIT_OK;
}

static int act(const char *action, const char *port, const char *arg) {
    static struct device d, again;
    static struct files f;
    int reset = strcmp(action, "reset") == 0, rebind = strcmp(action, "rebind") == 0;
    if (load(port, &d) != 0) {
        fprintf(stderr, "UNAVAILABLE: no USB device %s; see ula-usb-ctl list\n", port);
        return ULA_EXIT_UNAVAIL;
    }
    const char *why = protected_as(&d);
    if (why) return deny(&d, action, why);
    if (rebind) {
        int fits = 0;
        for (int i = 0; i < d.nif; i++) fits |= !d.iface[i].driver[0] || strcmp(d.iface[i].driver, arg) == 0;
        if (!fits) {
            fprintf(stderr, "USB_ERROR rebind dev=%s: no interface uses the driver %s; see ula-usb-ctl list\n", port, arg);
            return ULA_EXIT_ERR;
        }
    }

    if (reset) {
        snprintf(f.write[0], sizeof(f.write[0]), "%s/bus/usb/%03d/%03d", dev_root, d.bus, d.num);
    } else if (rebind) {
        snprintf(f.write[0], sizeof(f.write[0]), "%s/bus/usb/drivers/%s/unbind", sys_root, arg);
        snprintf(f.write[1], sizeof(f.write[1]), "%s/bus/usb/drivers/%s/bind", sys_root, arg);
    } else if ((size_t)snprintf(f.write[0], sizeof(f.write[0]), "%.4000s/power/control", d.dir) >= sizeof(f.write[0])) {
        return ULA_EXIT_ERR;
    }
    /* Never sleeping does no harm to a disk in use; the other actions do. */
    int ndisk = reset || rebind || strcmp(arg, "auto") == 0 ? d.ndisk : 0;
    for (int i = 0; i < ndisk; i++) snprintf(f.disk[i], sizeof(f.disk[i]), "%s/%s", dev_root, d.disk[i].name);
    for (int i = 0; i < 2; i++) {
        if (f.write[i][0] && access(f.write[i], F_OK) != 0) {
            fprintf(stderr, "UNAVAILABLE: %s is not there%s\n", f.write[i], rebind ? " (driver not loaded?)" : "");
            return ULA_EXIT_UNAVAIL;
        }
    }
    if (confine(&f, ndisk) != 0) return ULA_EXIT_UNAVAIL;

    if (ula_sandbox_set_effective_caps(1ULL << CAP_DAC_OVERRIDE) != 0) return ULA_EXIT_UNAVAIL;
    int err = 0, busy = -1, unsure = -1;
    for (int i = 0; i < 2 && f.write[i][0]; i++) {
        f.fd[i] = reset ? open_node(f.write[i], O_RDWR, S_IFCHR, d.major, d.minor) : open(f.write[i], O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (f.fd[i] < 0 && !err) err = errno;
    }
    for (int i = 0; i < ndisk; i++) {
        f.disk_fd[i] = open_node(f.disk[i], O_RDONLY | O_EXCL, S_IFBLK, d.disk[i].major, d.disk[i].minor);
        if (f.disk_fd[i] >= 0 || errno == ENOMEDIUM) continue; /* an empty card reader */
        if (errno == EBUSY) busy = i;
        else unsure = i;
    }
    if (ula_sandbox_keep_only_caps(0) != 0) return ULA_EXIT_UNAVAIL;

    if (busy >= 0 || unsure >= 0) {
        char text[128];
        snprintf(text, sizeof(text), busy >= 0 ? "disk %s is in use (mounted, LVM, RAID, encryption or swap)" : "cannot check whether disk %s is in use",
                 d.disk[busy >= 0 ? busy : unsure].name);
        return deny(&d, action, text);
    }
    if (err) {
        fprintf(stderr, "USB_ERROR %s dev=%s: cannot open the device: %s\n", action, port, strerror(err));
        return err == EACCES || err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
    }
    /* Something else may have been plugged in at this port meanwhile. */
    if (load(port, &again) != 0 || !same_device(&d, &again)) {
        fprintf(stderr, "USB_ERROR %s dev=%s: the device changed just now; try again\n", action, port);
        return ULA_EXIT_ERR;
    }
    if ((why = protected_as(&again)) != NULL) return deny(&d, action, why);
    errno = 0;
    return reset ? do_reset(&d, &f) : rebind ? do_rebind(&d, &f, arg) : do_autosuspend(&d, &f, arg);
}

/* ---- main ------------------------------------------------------------------ */

int main(int argc, char **argv) {
    const char *action = argc > 1 ? argv[1] : "", *dev = argc > 2 ? argv[2] : "", *arg = argc > 3 ? argv[3] : "";
    int list = argc == 2 && strcmp(action, "list") == 0;
    int ok = list || (argc == 3 && strcmp(action, "reset") == 0 && (port_ok(dev) || busdev_ok(dev))) ||
             (argc == 4 && strcmp(action, "autosuspend") == 0 && port_ok(dev) && (strcmp(arg, "on") == 0 || strcmp(arg, "auto") == 0)) ||
             (argc == 4 && strcmp(action, "rebind") == 0 && port_ok(dev) && driver_ok(arg));

    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(ok && !list ? 1ULL << CAP_DAC_OVERRIDE : 0) != 0 ||
        ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (!ok) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (strcmp(action, "rebind") == 0 && driver_denied(arg)) {
        fprintf(stderr, "SECURITY_DENY: the driver %s serves input devices, hubs or whole devices\n", arg);
        return ULA_EXIT_POLICY;
    }
    int rc;
    char port[32];
    if (list) {
        rc = confine(NULL, 0) == 0 ? list_devices() : ULA_EXIT_UNAVAIL;
    } else if (busdev_ok(dev)) {
        if (!find_port(dev, port, sizeof(port))) {
            fprintf(stderr, "UNAVAILABLE: no USB device %s; see ula-usb-ctl list\n", dev);
            return ULA_EXIT_UNAVAIL;
        }
        rc = act(action, port, arg);
    } else {
        rc = act(action, dev, arg);
    }
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
