/* ula-bt-ctl: state of a Bluetooth adapter, restart it when it hangs, switch it
 * on or off, and list the named devices nearby.
 *
 * It must never see what Bluetooth devices send, nor their pairing keys. Sockets
 * are raw HCI sockets only, and without CAP_NET_RAW the kernel passes neither
 * data packets nor key events to them. A scan needs the management interface,
 * which reports new keys to sockets that CAP_NET_ADMIN has bound: before the
 * bind, a socket filter that only lets scan results through is attached and
 * locked, so that the kernel drops everything else.
 *
 * CAP_NET_ADMIN is effective for that bind, or for the ioctls that switch the
 * adapter, and is dropped for good before anything from outside is parsed.
 * An adapter is left alone while a Bluetooth keyboard or mouse is connected. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SO_LOCK_FILTER
#define SO_LOCK_FILTER 44
#endif

static const char *sys_root = "/sys"; /* tests/c/bt_ctl.c points it at a made-up tree */

/* ---- kernel interface (include/net/bluetooth/{hci,hci_sock,mgmt}.h) --------- */

#define BT_PROTO_HCI 1
#define SOL_HCI_ 0
#define HCI_FILTER_ 2
#define HCI_NO_DEVICE 0xffff
#define CHANNEL_RAW 0
#define CHANNEL_CONTROL 3

#define HCIDEVUP_ _IOW('H', 201, int)
#define HCIDEVDOWN_ _IOW('H', 202, int)
#define HCIGETDEVINFO_ _IOR('H', 211, int)
#define HCIGETCONNLIST_ _IOR('H', 212, int)

#define OP_READ_VERSION 0x1001

#define MGMT_START_DISCOVERY 0x0023
#define MGMT_STOP_DISCOVERY 0x0024
#define MGMT_EV_COMPLETE 0x0001
#define MGMT_EV_STATUS 0x0002
#define MGMT_EV_DEVICE_FOUND 0x0012
#define MGMT_EV_DISCOVERING 0x0013

struct hci_addr {
    uint16_t family, dev, channel;
};
struct hci_filter_ {
    uint32_t type_mask, event_mask[2];
    uint16_t opcode;
};
struct hci_info {
    uint16_t id;
    char name[8];
    uint8_t addr[6];
    uint32_t flags;
    uint8_t type, features[8];
    uint32_t pkt_type, link_policy, link_mode;
    uint16_t acl_mtu, acl_pkts, sco_mtu, sco_pkts;
    uint32_t err_rx, err_tx, cmd_tx, evt_rx, acl_tx, acl_rx, sco_tx, sco_rx, byte_rx, byte_tx;
};
struct hci_conns {
    uint16_t dev, num;
    struct {
        uint16_t handle;
        uint8_t addr[6], type, out;
        uint16_t state;
        uint32_t link_mode;
    } c[32];
};

static unsigned le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-bt-ctl info [<hciN>]\n"
                    "       ula-bt-ctl reset <hciN>                      restart a hung adapter\n"
                    "       ula-bt-ctl power <hciN> <on|off>\n"
                    "       ula-bt-ctl scan <hciN> [--timeout <1..15>]   named devices nearby\n");
}

static int adapter_ok(const char *s) { return strlen(s) == 4 && strncmp(s, "hci", 3) == 0 && s[3] >= '0' && s[3] <= '9'; }

/* ---- sysfs ----------------------------------------------------------------- */

/* Printable ASCII only: device names come from strangers. */
static void clean(const uint8_t *in, size_t n, char *out, size_t sz) {
    size_t k = 0;
    for (size_t i = 0; i < n && in[i] && k + 1 < sz; i++) out[k++] = in[i] < 32 || in[i] > 126 ? '?' : in[i] == '"' ? '\'' : (char)in[i];
    while (k && out[k - 1] == ' ') k--;
    out[k] = '\0';
}

static int get(const char *dir, const char *name, char *out, size_t sz) {
    char path[PATH_MAX], raw[256];
    out[0] = '\0';
    if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, raw, sizeof(raw));
    close(fd);
    if (n <= 0) return 0;
    const char *nl = memchr(raw, '\n', (size_t)n);
    clean((const uint8_t *)raw, nl ? (size_t)(nl - raw) : (size_t)n, out, sz);
    return out[0] != '\0';
}

/* Calls each() with the real path of every entry of a directory until it
 * returns non-zero. -1 = the directory cannot be read. */
static int for_each(const char *sub, int (*each)(const char *name, const char *real, void *arg), void *arg) {
    char path[PATH_MAX], real[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", sys_root, sub);
    DIR *d = opendir(path);
    if (!d) return -1;
    int rc = 0;
    for (struct dirent *e; !rc && (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s/%s", sys_root, sub, e->d_name) < sizeof(path) && realpath(path, real)) rc = each(e->d_name, real, arg);
    }
    closedir(d);
    return rc;
}

static int is_bt_input(const char *name, const char *real, void *arg) {
    (void)real, (void)arg;
    return strncmp(name, "0005:", 5) == 0;
}

/* A real keyboard (it has the letter A) that does not need Bluetooth. */
static int is_wired_keyboard(const char *name, const char *real, void *arg) {
    char bus[16], keys[256];
    (void)arg;
    if (strncmp(name, "input", 5) != 0 || strstr(real, "/devices/virtual/")) return 0;
    if (!get(real, "id/bustype", bus, sizeof(bus)) || strtol(bus, NULL, 16) == 0x0005 || !get(real, "capabilities/key", keys, sizeof(keys))) return 0;
    const char *low = strrchr(keys, ' ');
    return (strtoul(low ? low + 1 : keys, NULL, 16) >> 30 & 1) != 0; /* KEY_A */
}

/* NULL = the adapter may be switched off. for_good: it stays off. */
static const char *protected_as(int for_good) {
    int n = for_each("bus/hid/devices", is_bt_input, NULL);
    if (n > 0) return "a Bluetooth keyboard, mouse or controller is connected";
    if (n < 0 && errno != ENOENT) return "cannot list the input devices";
    if (for_good && for_each("class/input", is_wired_keyboard, NULL) != 1) return "no other keyboard found: a sleeping Bluetooth keyboard could not connect again";
    return NULL;
}

struct block {
    char own[PATH_MAX];
    int soft, hard;
};
static int add_block(const char *name, const char *real, void *arg) {
    struct block *b = arg;
    char s[16];
    (void)name;
    if (!get(real, "type", s, sizeof(s)) || strcmp(s, "bluetooth") != 0) return 0;
    size_t n = strlen(b->own);
    if (strstr(real, "/bluetooth/hci") && (strncmp(real, b->own, n) != 0 || real[n] != '/')) return 0; /* another adapter's */
    b->soft |= get(real, "soft", s, sizeof(s)) && s[0] == '1';
    b->hard |= get(real, "hard", s, sizeof(s)) && s[0] == '1';
    return 0;
}

/* The adapter's real directory and its USB port ("" = not USB). */
static int locate(const char *dev, char *dir, size_t sz, char *port, size_t psz) {
    char path[PATH_MAX], real[PATH_MAX];
    port[0] = '\0';
    snprintf(path, sizeof(path), "%s/class/bluetooth/%s", sys_root, dev);
    if (!realpath(path, real) || strlen(real) >= sz) return -1;
    strcpy(dir, real);
    char *end = strstr(real, "/bluetooth/");
    if (!end) return 0;
    *end = '\0';
    char *base = strrchr(real, '/'), *colon = base ? strchr(base, ':') : NULL;
    if (colon && base[1] != '0' && strchr(base, '-') && strchr(base, '-') < colon) {
        *colon = '\0';
        snprintf(port, psz, "%s", base + 1);
    }
    return 0;
}

/* ---- confinement ------------------------------------------------------------ */

#define LOAD_ARG(i) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[i]))
#define REFUSE BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define IS(v, t, f) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(v), t, f)

/* Only raw HCI sockets, only the filters they need, and ioctls that read, plus
 * the switching ones if this action switches. */
static int only_hci(int switching) {
    const struct sock_filter f[] = {
        IS(__NR_socket, 0, 6),
        LOAD_ARG(0), IS(AF_BLUETOOTH, 0, 20),
        LOAD_ARG(1), IS(SOCK_RAW | SOCK_CLOEXEC, 0, 18),
        LOAD_ARG(2), IS(BT_PROTO_HCI, 17, 16),
        IS(__NR_ioctl, 0, 6),
        LOAD_ARG(1),
        IS(HCIGETDEVINFO_, 14, 0), IS(HCIGETCONNLIST_, 13, 0),
        IS(switching ? HCIDEVUP_ : HCIGETDEVINFO_, 12, 0), IS(switching ? HCIDEVDOWN_ : HCIGETDEVINFO_, 11, 0),
        REFUSE,
        IS(__NR_setsockopt, 0, 9),
        LOAD_ARG(1), IS(SOL_HCI_, 0, 2),
        LOAD_ARG(2), IS(HCI_FILTER_, 5, 4),
        IS(SOL_SOCKET, 0, 3),
        LOAD_ARG(2), IS(SO_ATTACH_FILTER, 2, 0), IS(SO_LOCK_FILTER, 1, 0),
        REFUSE,
        ALLOW,
    };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

/* No other socket and no other filter from here on. */
static int no_more_sockets(void) {
    const struct sock_filter f[] = { IS(__NR_socket, 1, 0), IS(__NR_setsockopt, 0, 1), REFUSE, ALLOW };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

static int confine(int switching) {
    char p[5][PATH_MAX];
    static const char *const sub[5] = { "class/bluetooth", "class/rfkill", "class/input", "bus/hid", "devices" };
    struct ula_landlock_rule rules[5];
    for (int i = 0; i < 5; i++) {
        snprintf(p[i], sizeof(p[i]), "%s/%s", sys_root, sub[i]);
        rules[i] = (struct ula_landlock_rule){ p[i], ula_ll_ro_mask(), 1 };
    }
    if (ula_sandbox_apply_landlock(rules, 5) != 0 || ula_sandbox_files_read_only() != 0 || only_hci(switching) != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_ALLOW_BLUETOOTH | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the helper\n");
        return -1;
    }
    return 0;
}

/* ---- adapter ---------------------------------------------------------------- */

static int hci_socket(void) { return socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BT_PROTO_HCI); }

static long long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* The next message before the deadline; 0 = none. */
static ssize_t receive(int fd, uint8_t *buf, size_t sz, long long until) {
    for (;;) {
        long long left = until - now_ms();
        if (left <= 0) return 0;
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int n = poll(&p, 1, (int)left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        ssize_t got = recv(fd, buf, sz, MSG_DONTWAIT);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return got < 0 ? 0 : got;
    }
}

static int is_up(const struct hci_info *i) { return i->flags & 1; }

static int adapter_info(int fd, const char *dev, struct hci_info *i) {
    memset(i, 0, sizeof(*i));
    i->id = (uint16_t)(dev[3] - '0');
    return ioctl(fd, HCIGETDEVINFO_, i);
}

struct version {
    unsigned lmp, maker, rev, subver;
};

/* One command that changes nothing and that the kernel lets anybody send: does
 * the adapter answer? 0 = yes. */
static int ask_version(const char *dev, struct version *v) {
    static const uint8_t cmd[] = { 0x01, OP_READ_VERSION & 0xff, OP_READ_VERSION >> 8, 0 };
    /* HCI events only; of those, command complete and command status. */
    const struct hci_filter_ flt = { 1U << 4, { 1U << 0x0e | 1U << 0x0f, 0 }, OP_READ_VERSION };
    const struct hci_addr a = { AF_BLUETOOTH, (uint16_t)(dev[3] - '0'), CHANNEL_RAW };
    uint8_t b[264];
    int rc = -1, fd = hci_socket();
    if (fd < 0) return -1;
    if (setsockopt(fd, SOL_HCI_, HCI_FILTER_, &flt, sizeof(flt)) == 0 && bind(fd, (const struct sockaddr *)&a, sizeof(a)) == 0 &&
        write(fd, cmd, sizeof(cmd)) == (ssize_t)sizeof(cmd)) {
        long long until = now_ms() + 3000;
        for (ssize_t n; rc != 0 && (n = receive(fd, b, sizeof(b), until)) > 0;) {
            if (n < 15 || b[0] != 0x04 || b[1] != 0x0e || le16(b + 4) != OP_READ_VERSION || b[6] != 0) continue;
            *v = (struct version){ b[10], le16(b + 11), le16(b + 8), le16(b + 13) };
            rc = 0;
        }
    }
    close(fd);
    return rc;
}

static const char *lmp_name(unsigned v) {
    static const char *const names[] = { "1.0b", "1.1", "1.2", "2.0", "2.1", "3.0", "4.0", "4.1", "4.2", "5.0", "5.1", "5.2", "5.3", "5.4", "6.0", "6.1" };
    return v < sizeof(names) / sizeof(names[0]) ? names[v] : "newer";
}

static const char *maker_name(unsigned v) {
    switch (v) {
    case 2: return "Intel";
    case 10: return "CSR";
    case 13: return "Texas Instruments";
    case 15: return "Broadcom";
    case 29: return "Qualcomm";
    case 69: return "Qualcomm Atheros";
    case 70: return "MediaTek";
    case 93: return "Realtek";
    case 305: return "Cypress";
    default: return "other";
    }
}

static const char *bus_name(unsigned v) {
    static const char *const names[] = { "virtual", "USB", "PCCARD", "UART", "RS232", "PCI", "SDIO", "SPI", "I2C", "SMD", "virtio" };
    return v < sizeof(names) / sizeof(names[0]) ? names[v] : "other";
}

static int connections(int fd, uint16_t id) {
    struct hci_conns c = { .dev = id, .num = 32 };
    if (ioctl(fd, HCIGETCONNLIST_, &c) != 0) return 0;
    int n = 0;
    for (int i = 0; i < c.num && i < 32; i++) n += c.c[i].type == 0x01 || c.c[i].type == 0x80; /* not the audio links */
    return n;
}

/* 1 = there is a problem that the output explains */
static int show(int fd, const char *dev) {
    struct hci_info i;
    struct block b = { 0 };
    struct version v;
    char port[32];
    if (adapter_info(fd, dev, &i) != 0 || locate(dev, b.own, sizeof(b.own), port, sizeof(port)) != 0) {
        fprintf(stderr, "BT_ERROR dev=%s: %s\n", dev, errno ? strerror(errno) : "gone");
        return 1;
    }
    for_each("class/rfkill", add_block, &b);
    printf("BT_INFO dev=%s bus=%s%s%s addr=xx:xx:xx:xx:%02X:%02X up=%s blocked=%s", dev, bus_name(i.type & 15), port[0] ? " port=" : "", port, i.addr[1],
           i.addr[0], is_up(&i) ? "true" : "false", b.hard ? "hardware-switch" : b.soft ? "software" : "no");
    int bad = 0;
    if (is_up(&i)) {
        int answers = ask_version(dev, &v) == 0;
        printf(" answers=%s", answers ? "true" : "false");
        if (answers) printf(" bluetooth=%s maker=\"%s\" fw_rev=0x%04x fw_sub=0x%04x", lmp_name(v.lmp), maker_name(v.maker), v.rev, v.subver);
        printf(" connections=%d errors_rx=%u errors_tx=%u", connections(fd, i.id), i.err_rx, i.err_tx);
        bad = !answers;
    }
    if (protected_as(0)) printf(" protected=\"%s\"", protected_as(0));
    putchar('\n');
    if (bad) printf("NEXT: the adapter hangs: ula-bt-ctl reset %s\n", dev);
    else if (b.hard) printf("NEXT: the operator must switch Bluetooth on with the hardware switch, key or firmware setting\n");
    else if (b.soft) printf("NEXT: Bluetooth is blocked in software; the operator can run: rfkill unblock bluetooth\n");
    else if (!is_up(&i)) printf("NEXT: the adapter is off: ula-bt-ctl power %s on\n", dev);
    return bad;
}

static int do_info(const char *only) {
    int fd = hci_socket(), seen = 0, bad = 0;
    for (char dev[] = "hci0"; fd >= 0 && dev[3] <= '9'; dev[3]++) {
        struct hci_info i;
        if ((only && strcmp(only, dev) != 0) || adapter_info(fd, dev, &i) != 0) continue;
        seen++;
        bad |= show(fd, dev);
    }
    if (seen) return bad ? ULA_EXIT_ERR : ULA_EXIT_OK;
    fprintf(stderr, "UNAVAILABLE: no Bluetooth adapter%s%s\n", only ? " " : "", only ? only : "");
    return ULA_EXIT_UNAVAIL;
}

/* ---- power ------------------------------------------------------------------ */

static int switch_error(const char *dev, const char *action, int err, const char *port) {
    fprintf(stderr, "BT_ERROR %s dev=%s: %s", action, dev, err == ERFKILL ? "Bluetooth is blocked" : strerror(err));
    if (err == ERFKILL) fprintf(stderr, "; see ula-bt-ctl info %s", dev);
    else if (err == EBUSY) fprintf(stderr, "; another program controls the adapter");
    else if (port[0]) fprintf(stderr, ". Try: ula-usb-ctl reset %s", port);
    fputc('\n', stderr);
    return err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
}

static int switch_adapter(const char *dev, int off, int on) {
    struct hci_info i;
    struct version v;
    char dir[PATH_MAX], port[32];
    int was_up;
    const char *action = off && on ? "reset" : on ? "power on" : "power off";
    int fd = hci_socket();
    if (fd < 0 || adapter_info(fd, dev, &i) != 0 || locate(dev, dir, sizeof(dir), port, sizeof(port)) != 0) {
        fprintf(stderr, "UNAVAILABLE: no Bluetooth adapter %s\n", dev);
        return ULA_EXIT_UNAVAIL;
    }
    if (off && on && !is_up(&i)) {
        fprintf(stderr, "BT_ERROR reset dev=%s: the adapter is off; see ula-bt-ctl info %s\n", dev, dev);
        return ULA_EXIT_ERR;
    }
    was_up = is_up(&i);
    const char *why = off ? protected_as(!on) : NULL;
    if (why) {
        fprintf(stderr, "SECURITY_DENY: %s of %s refused: %s\n", action, dev, why);
        return ULA_EXIT_POLICY;
    }
    if (ula_sandbox_set_effective_caps(1ULL << CAP_NET_ADMIN) != 0) return ULA_EXIT_UNAVAIL;
    int err = 0;
    if (off && ioctl(fd, HCIDEVDOWN_, (unsigned long)i.id) != 0 && errno != EALREADY) err = errno;
    /* After a failed "off" too: the adapter must not stay half switched. */
    if (on && ioctl(fd, HCIDEVUP_, (unsigned long)i.id) != 0 && errno != EALREADY && !err) err = errno;
    if (ula_sandbox_keep_only_caps(0) != 0) return ULA_EXIT_UNAVAIL;
    if (err) return switch_error(dev, action, err, port);
    if (adapter_info(fd, dev, &i) != 0 || is_up(&i) != on) return switch_error(dev, action, EIO, port);
    if (on && ask_version(dev, &v) != 0) return switch_error(dev, action, ETIMEDOUT, port);
    printf("BT_OK action=\"%s\" dev=%s up=%s%s\n", action, dev, on ? "true" : "false", on ? " answers=true" : "");
    if (off && on) printf("NOTE: connected devices were disconnected; most connect again by themselves\n");
    else if (was_up == on) printf("NOTE: it was %s already\n", on ? "on" : "off");
    else printf("undo: ula-bt-ctl power %s %s\n", dev, on ? "off" : "on");
    return ULA_EXIT_OK;
}

/* In its own process and session: if the task is cancelled in between, the
 * adapter still comes back. */
static int do_switch(const char *dev, int off, int on) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return ULA_EXIT_ERR;
    if (pid == 0) {
        setsid();
        signal(SIGPIPE, SIG_IGN);
        int rc = switch_adapter(dev, off, on);
        fflush(NULL);
        _exit(rc);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return ULA_EXIT_ERR;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : ULA_EXIT_ERR;
}

/* ---- scan ------------------------------------------------------------------- */

#define MAX_FOUND 256
#define MAX_SHOWN 20

struct found {
    uint8_t addr[6], type;
    int rssi;
    const char *kind;
    char name[40];
};
static struct found found[MAX_FOUND];
static int nfound;

/* The kernel drops every message except these, and above all new pairing keys.
 * Loads are big-endian, the messages little-endian. */
static int only_scan_results(int fd) {
#define WIRE16(v) ((uint32_t)(((v) & 0xff) << 8 | (v) >> 8))
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 0),
        IS(WIRE16(MGMT_EV_DEVICE_FOUND), 6, 0), IS(WIRE16(MGMT_EV_DISCOVERING), 5, 0),
        IS(WIRE16(MGMT_EV_COMPLETE), 1, 0), IS(WIRE16(MGMT_EV_STATUS), 0, 4),
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 6),
        IS(WIRE16(MGMT_START_DISCOVERY), 1, 0), IS(WIRE16(MGMT_STOP_DISCOVERY), 0, 1),
        BPF_STMT(BPF_RET | BPF_K, 0xffffffffU),
        BPF_STMT(BPF_RET | BPF_K, 0),
    };
    const struct sock_fprog prog = { sizeof(f) / sizeof(f[0]), f };
    int one = 1;
    return setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof(prog)) == 0 && setsockopt(fd, SOL_SOCKET, SO_LOCK_FILTER, &one, sizeof(one)) == 0 ? 0 : -1;
}

static const char *kind_of_class(unsigned major) {
    static const char *const names[] = { "other", "computer", "phone", "network", "audio", "input", "imaging", "wearable", "toy", "health" };
    return major < sizeof(names) / sizeof(names[0]) ? names[major] : "other";
}
static const char *kind_of_appearance(unsigned category) {
    switch (category) {
    case 1: return "phone";
    case 2: return "computer";
    case 3: return "wearable";
    case 15: return "input";
    case 33: case 34: case 37: return "audio";
    default: return "other";
    }
}

/* b: the parameters of a "device found" message */
static void add_found(const uint8_t *b, size_t n) {
    if (n < 14) return;
    size_t eir = le16(b + 12);
    if (eir > n - 14) eir = n - 14;
    struct found *d = NULL;
    for (int i = 0; i < nfound && !d; i++) {
        if (memcmp(found[i].addr, b, 6) == 0 && found[i].type == b[6]) d = &found[i];
    }
    if (!d) {
        if (nfound == MAX_FOUND) return;
        d = &found[nfound++];
        memcpy(d->addr, b, 6);
        d->type = b[6];
        d->rssi = -127;
        d->kind = "other";
    }
    int rssi = (int8_t)b[7];
    if (rssi != 127 && rssi > d->rssi) d->rssi = rssi; /* 127 = unknown */
    const uint8_t *p = b + 14, *end = p + eir;
    while (p < end && p[0] && p[0] < end - p) { /* length, type, data */
        size_t len = p[0] - 1U;
        const uint8_t *data = p + 2;
        if (p[1] == 0x09 || (p[1] == 0x08 && !d->name[0])) clean(data, len, d->name, sizeof(d->name));
        else if (p[1] == 0x0d && len >= 3) d->kind = kind_of_class(data[1] & 0x1f);
        else if (p[1] == 0x19 && len >= 2) d->kind = kind_of_appearance(le16(data) >> 6);
        p += p[0] + 1U;
    }
}

static int stronger(const void *a, const void *b) {
    const struct found *x = a, *y = b;
    if (!x->name[0] != !y->name[0]) return x->name[0] ? -1 : 1;
    return y->rssi - x->rssi;
}

static int send_mgmt(int fd, unsigned op, unsigned dev, uint8_t type) {
    const uint8_t m[] = { (uint8_t)op, (uint8_t)(op >> 8), (uint8_t)dev, 0, 1, 0, type };
    return write(fd, m, sizeof(m)) >= 0 ? 0 : -1; /* 0 when the kernel refuses; the reason comes as a message */
}

/* Reads messages until the answer to op (returns its status), until the scan
 * has ended by itself (-2), or until the deadline (-1). */
static int listen_for(int fd, unsigned dev, unsigned op, long long until) {
    static uint8_t b[2048];
    for (ssize_t n; (n = receive(fd, b, sizeof(b), until)) > 0;) {
        if (n < 6 || le16(b + 2) != dev) continue;
        unsigned ev = le16(b);
        const uint8_t *p = b + 6;
        size_t len = (size_t)n - 6;
        if (ev == MGMT_EV_DEVICE_FOUND) add_found(p, len);
        else if (ev == MGMT_EV_DISCOVERING && !op && len >= 2 && p[1] == 0) return -2;
        else if ((ev == MGMT_EV_COMPLETE || ev == MGMT_EV_STATUS) && op && len >= 3 && le16(p) == op) return p[2];
    }
    return -1;
}

static int print_found(const char *dev) {
    qsort(found, (size_t)nfound, sizeof(found[0]), stronger);
    int named = 0;
    while (named < nfound && found[named].name[0]) named++;
    printf("BT_SCAN dev=%s named=%d unnamed=%d\n", dev, named, nfound - named);
    for (int i = 0; i < named && i < MAX_SHOWN; i++) {
        const struct found *d = &found[i];
        printf("BT_DEVICE name=\"%s\" kind=%s type=%s rssi=%d addr=xx:xx:xx:xx:%02X:%02X\n", d->name, d->kind, d->type == 0 ? "classic" : "le", d->rssi, d->addr[1], d->addr[0]);
    }
    if (named > MAX_SHOWN) printf("NOTE: only the %d strongest are shown\n", MAX_SHOWN);
    printf("NOTE: devices choose these names themselves. Most devices show up only in pairing mode, and not while they are connected\n");
    return ULA_EXIT_OK;
}

static int do_scan(const char *dev, int seconds) {
    static const uint8_t types[] = { 7, 1, 6 }; /* both radios, classic only, LE only */
    const struct hci_addr a = { AF_BLUETOOTH, HCI_NO_DEVICE, CHANNEL_CONTROL };
    unsigned id = (unsigned)(dev[3] - '0');
    struct hci_info i;
    int fd = hci_socket();
    if (fd < 0 || adapter_info(fd, dev, &i) != 0) {
        fprintf(stderr, "UNAVAILABLE: no Bluetooth adapter %s\n", dev);
        return ULA_EXIT_UNAVAIL;
    }
    if (!is_up(&i)) {
        fprintf(stderr, "BT_ERROR scan dev=%s: the adapter is off; see ula-bt-ctl info %s\n", dev, dev);
        return ULA_EXIT_ERR;
    }
    if (only_scan_results(fd) != 0 || no_more_sockets() != 0 || ula_sandbox_set_effective_caps(1ULL << CAP_NET_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot restrict the socket to scan results\n");
        return ULA_EXIT_UNAVAIL;
    }
    int rc = bind(fd, (const struct sockaddr *)&a, sizeof(a)), err = errno;
    if (ula_sandbox_keep_only_caps(0) != 0) return ULA_EXIT_UNAVAIL;
    if (rc != 0) {
        fprintf(stderr, "UNAVAILABLE: Bluetooth management interface: %s\n", strerror(err));
        return ULA_EXIT_UNAVAIL;
    }
    int st = -1;
    uint8_t type = 0;
    for (size_t k = 0; k < sizeof(types); k++) {
        type = types[k];
        if (send_mgmt(fd, MGMT_START_DISCOVERY, id, type) != 0) break;
        st = listen_for(fd, id, MGMT_START_DISCOVERY, now_ms() + 5000);
        if (st != 0x0b && st != 0x0c && st != 0x0d) break; /* rejected, not supported, invalid: try one radio */
    }
    if (st != 0) {
        const char *why = st == 0x0a ? "busy: another program is scanning or connecting; try again later"
                        : st == 0x0f ? "the adapter is off"
                        : st == 0x14 ? "not permitted (is the capability missing?)"
                        : st < 0 ? "no answer; see ula-bt-ctl info" : "refused by the adapter";
        fprintf(stderr, "BT_ERROR scan dev=%s: %s\n", dev, why);
        return st == 0x14 ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
    }
    if (listen_for(fd, id, 0, now_ms() + seconds * 1000LL) == -1) {
        /* Without this the kernel ends the scan after about 10 s. */
        if (send_mgmt(fd, MGMT_STOP_DISCOVERY, id, type) == 0) listen_for(fd, id, MGMT_STOP_DISCOVERY, now_ms() + 2000);
    }
    return print_found(dev);
}

int main(int argc, char **argv) {
    const char *action = argc > 1 ? argv[1] : "";
    int info = strcmp(action, "info") == 0, reset = strcmp(action, "reset") == 0, power = strcmp(action, "power") == 0, scan = strcmp(action, "scan") == 0;
    int seconds = 12, on = 1, ok = (info && argc <= 3) || (reset && argc == 3);
    if (power && argc == 4) {
        on = strcmp(argv[3], "on") == 0;
        ok = on || strcmp(argv[3], "off") == 0;
    } else if (scan && argc == 3) {
        ok = 1;
    } else if (scan && argc == 5 && strcmp(argv[3], "--timeout") == 0 && strlen(argv[4]) <= 2 && argv[4][0] && strspn(argv[4], "0123456789") == strlen(argv[4])) {
        seconds = atoi(argv[4]);
        ok = seconds >= 1 && seconds <= 15;
    }
    if (!ok || (argc > 2 && !adapter_ok(argv[2]))) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(info ? 0 : 1ULL << CAP_NET_ADMIN) != 0 || ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot restrict privileges\n");
        return ULA_EXIT_UNAVAIL;
    }
    /* Opening a Bluetooth socket would load the kernel's Bluetooth code. */
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/class/bluetooth", sys_root);
    if (access(path, F_OK) != 0) {
        fprintf(stderr, "UNAVAILABLE: no Bluetooth adapter (the kernel has no Bluetooth driver loaded)\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (confine(reset || power) != 0) return ULA_EXIT_UNAVAIL;
    if (info) return do_info(argc == 3 ? argv[2] : NULL);
    if (scan) return do_scan(argv[2], seconds);
    return do_switch(argv[2], reset || !on, reset || on);
}
