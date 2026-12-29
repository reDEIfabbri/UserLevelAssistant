/* ula-input-diag: what keyboards, mice, touchpads and tablets can do, never
 * what somebody does with them.
 *
 * Tier B, setgid input (2750 root:input, ACL u:ula:rx).
 *
 *   ula-input-diag --list
 *   ula-input-diag --device /dev/input/eventN [--bits] [--props] [--abs]
 *
 * Names, IDs, properties and supported codes are world-readable in sysfs, so
 * the group is given up at once for them. Only the axis ranges (--abs) need
 * the device itself. For that, one process
 *   - is under Landlock with that single node before it opens it,
 *   - gives up the group for good as soon as it is open,
 *   - then may only ask for the device's ID and its axis ranges and write to
 *     stdout/stderr. There is no system call left that could return an event,
 *     a held key or a switch, on any file: it is killed if it tries.
 * The answer about an axis also holds its current position: it is erased and
 * never printed. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/filter.h>
#include <linux/input.h>
#include <linux/seccomp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define INPUT_MAJOR 13
#define LONG_BITS (8 * sizeof(unsigned long))
#define WORDS(max) ((max) / LONG_BITS + 1)

static const char *sys_class = "/sys/class/input";

struct bits {
    unsigned long w[WORDS(KEY_MAX)];
};
struct device {
    int num;
    unsigned major, minor;
    char name[128], phys[128], driver[64];
    unsigned bus, vendor, product, version;
    int inhibited;
    struct bits ev, key, rel, abs, sw, led, prop;
};

static char out[32768];
static size_t out_len;

__attribute__((format(printf, 1, 2))) static void put(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out + out_len, sizeof(out) - out_len, fmt, ap);
    va_end(ap);
    if (n > 0) out_len += (size_t)n < sizeof(out) - out_len ? (size_t)n : sizeof(out) - out_len - 1;
}
/* write() only: this also runs under the last filter. */
static int flush(void) {
    for (size_t done = 0; done < out_len;) {
        ssize_t n = write(STDOUT_FILENO, out + done, out_len - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return ULA_EXIT_ERR;
        done += (size_t)n;
    }
    return ULA_EXIT_OK;
}

static int has(const struct bits *b, unsigned code) {
    return code <= KEY_MAX && (b->w[code / LONG_BITS] >> (code % LONG_BITS) & 1);
}
static int count(const struct bits *b) {
    int n = 0;
    for (size_t i = 0; i < WORDS(KEY_MAX); i++) n += __builtin_popcountl(b->w[i]);
    return n;
}
static int any(const struct bits *b, unsigned from, unsigned to) {
    for (unsigned c = from; c <= to; c++)
        if (has(b, c)) return 1;
    return 0;
}

static int read_text(const char *dir, const char *name, char *buf, size_t size) {
    char path[PATH_MAX];
    buf[0] = '\0';
    if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, size - 1);
    close(fd);
    if (n < 0) return -1;
    while (n > 0 && buf[n - 1] == '\n') n--;
    buf[n] = '\0';
    return 0;
}
static unsigned read_hex(const char *dir, const char *name) {
    char t[32];
    return read_text(dir, name, t, sizeof(t)) == 0 ? (unsigned)strtoul(t, NULL, 16) : 0;
}
/* sysfs prints a bitmap as longs, the highest first, without leading zeros. */
static int parse_bits(const char *text, struct bits *b) {
    unsigned long w[WORDS(KEY_MAX)];
    size_t n = 0;
    memset(b, 0, sizeof(*b));
    for (const char *p = text; *p;) {
        if (*p == ' ') { p++; continue; }
        char *end;
        if (!isxdigit((unsigned char)*p) || n == WORDS(KEY_MAX)) return -1;
        w[n++] = strtoul(p, &end, 16);
        p = end;
    }
    for (size_t i = 0; i < n; i++) b->w[i] = w[n - 1 - i];
    return 0;
}
static void read_bits(const char *dir, const char *name, struct bits *b) {
    char t[1024];
    memset(b, 0, sizeof(*b));
    if (read_text(dir, name, t, sizeof(t)) == 0 && parse_bits(t, b) != 0) memset(b, 0, sizeof(*b));
}

/* Names come from the device. Bluetooth addresses (own and of the adapter)
 * identify a person's devices and are not needed. */
static void clean(char *s) {
    for (char *p = s; *p; p++)
        if (!isprint((unsigned char)*p) || *p == '"' || *p == '\\') *p = '?';
    for (char *p = s; strlen(p) >= 17; p++) {
        int mac = 1;
        for (int i = 0; i < 17 && mac; i++)
            mac = i % 3 == 2 ? (p[i] == ':' || p[i] == '-' || p[i] == '_') : isxdigit((unsigned char)p[i]) != 0;
        if (mac) memcpy(p, "xx:xx:xx:xx:xx:xx", 17);
    }
}

static int load(int num, struct device *d) {
    char dir[PATH_MAX - 64], path[PATH_MAX], t[64], link[PATH_MAX];
    memset(d, 0, sizeof(*d));
    d->num = num;
    snprintf(dir, sizeof(dir), "%s/event%d", sys_class, num);
    if (read_text(dir, "dev", t, sizeof(t)) != 0 || sscanf(t, "%u:%u", &d->major, &d->minor) != 2) return -1;
    snprintf(dir, sizeof(dir), "%s/event%d/device", sys_class, num);
    if (read_text(dir, "name", d->name, sizeof(d->name)) != 0) return -1;
    (void)read_text(dir, "phys", d->phys, sizeof(d->phys));
    clean(d->name);
    clean(d->phys);
    d->bus = read_hex(dir, "id/bustype");
    d->vendor = read_hex(dir, "id/vendor");
    d->product = read_hex(dir, "id/product");
    d->version = read_hex(dir, "id/version");
    d->inhibited = read_text(dir, "inhibited", t, sizeof(t)) == 0 && t[0] == '1';
    read_bits(dir, "capabilities/ev", &d->ev);
    read_bits(dir, "capabilities/key", &d->key);
    read_bits(dir, "capabilities/rel", &d->rel);
    read_bits(dir, "capabilities/abs", &d->abs);
    read_bits(dir, "capabilities/sw", &d->sw);
    read_bits(dir, "capabilities/led", &d->led);
    read_bits(dir, "properties", &d->prop);
    snprintf(path, sizeof(path), "%s/device/driver", dir);
    ssize_t n = readlink(path, link, sizeof(link) - 1);
    if (n > 0) {
        link[n] = '\0';
        const char *base = strrchr(link, '/');
        snprintf(d->driver, sizeof(d->driver), "%.60s", base ? base + 1 : link);
        clean(d->driver);
    }
    return 0;
}

/* The same signs as udev's input_id. */
static const char *kind(const struct device *d) {
    int xy = (has(&d->abs, ABS_X) && has(&d->abs, ABS_Y)) || (has(&d->abs, ABS_MT_POSITION_X) && has(&d->abs, ABS_MT_POSITION_Y));
    int direct = has(&d->prop, INPUT_PROP_DIRECT);
    if (has(&d->prop, INPUT_PROP_ACCELEROMETER)) return "accelerometer";
    if (has(&d->prop, INPUT_PROP_POINTING_STICK)) return "trackpoint";
    if (xy && (has(&d->key, BTN_TOOL_PEN) || has(&d->key, BTN_STYLUS))) return "tablet";
    if (xy && has(&d->key, BTN_TOOL_FINGER) && !direct) return "touchpad";
    if (xy && (direct || has(&d->key, BTN_TOUCH))) return "touchscreen";
    if (any(&d->key, BTN_JOYSTICK, BTN_THUMBR)) return "gamepad";
    if (has(&d->key, BTN_LEFT) && (xy || (has(&d->rel, REL_X) && has(&d->rel, REL_Y)))) return "mouse";
    int letters = 0;
    for (unsigned c = KEY_ESC; c <= KEY_S; c++) letters += has(&d->key, c);
    if (letters == KEY_S - KEY_ESC + 1) return "keyboard";
    if (has(&d->ev, EV_SW)) return "switch";
    return has(&d->ev, EV_KEY) ? "buttons" : "other";
}

struct name {
    unsigned code;
    const char *text;
};
#define N(c) {c, #c}
static const struct name keys[] = {
    N(BTN_LEFT), N(BTN_RIGHT), N(BTN_MIDDLE), N(BTN_SIDE), N(BTN_EXTRA), N(BTN_FORWARD), N(BTN_BACK), N(BTN_TASK),
    N(BTN_TOOL_PEN), N(BTN_TOOL_RUBBER), N(BTN_TOOL_FINGER), N(BTN_TOOL_MOUSE), N(BTN_TOOL_QUINTTAP), N(BTN_TOUCH),
    N(BTN_STYLUS), N(BTN_STYLUS2), N(BTN_TOOL_DOUBLETAP), N(BTN_TOOL_TRIPLETAP), N(BTN_TOOL_QUADTAP), N(BTN_WHEEL),
    N(BTN_SOUTH), N(BTN_EAST), N(BTN_NORTH), N(BTN_WEST), N(BTN_SELECT), N(BTN_START), N(BTN_MODE), {0, NULL}};
static const struct name rels[] = {
    N(REL_X), N(REL_Y), N(REL_Z), N(REL_HWHEEL), N(REL_DIAL), N(REL_WHEEL), N(REL_MISC),
    N(REL_WHEEL_HI_RES), N(REL_HWHEEL_HI_RES), {0, NULL}};
static const struct name axes[] = {
    N(ABS_X), N(ABS_Y), N(ABS_Z), N(ABS_RX), N(ABS_RY), N(ABS_RZ), N(ABS_THROTTLE), N(ABS_WHEEL), N(ABS_GAS), N(ABS_BRAKE),
    N(ABS_HAT0X), N(ABS_HAT0Y), N(ABS_PRESSURE), N(ABS_DISTANCE), N(ABS_TILT_X), N(ABS_TILT_Y), N(ABS_TOOL_WIDTH), N(ABS_MISC),
    N(ABS_MT_SLOT), N(ABS_MT_TOUCH_MAJOR), N(ABS_MT_TOUCH_MINOR), N(ABS_MT_WIDTH_MAJOR), N(ABS_MT_WIDTH_MINOR), N(ABS_MT_ORIENTATION),
    N(ABS_MT_POSITION_X), N(ABS_MT_POSITION_Y), N(ABS_MT_TOOL_TYPE), N(ABS_MT_TRACKING_ID), N(ABS_MT_PRESSURE), N(ABS_MT_DISTANCE), {0, NULL}};
static const struct name switches[] = {
    N(SW_LID), N(SW_TABLET_MODE), N(SW_HEADPHONE_INSERT), N(SW_RFKILL_ALL), N(SW_MICROPHONE_INSERT), N(SW_DOCK), N(SW_LINEOUT_INSERT),
    N(SW_CAMERA_LENS_COVER), N(SW_KEYPAD_SLIDE), N(SW_MUTE_DEVICE), {0, NULL}};
static const struct name leds[] = {
    N(LED_NUML), N(LED_CAPSL), N(LED_SCROLLL), N(LED_COMPOSE), N(LED_KANA), N(LED_MUTE), {0, NULL}};
static const struct name props[] = {
    {INPUT_PROP_POINTER, "POINTER"}, {INPUT_PROP_DIRECT, "DIRECT"}, {INPUT_PROP_BUTTONPAD, "BUTTONPAD"}, {INPUT_PROP_SEMI_MT, "SEMI_MT"},
    {INPUT_PROP_TOPBUTTONPAD, "TOPBUTTONPAD"}, {INPUT_PROP_POINTING_STICK, "POINTING_STICK"}, {INPUT_PROP_ACCELEROMETER, "ACCELEROMETER"}, {0, NULL}};

static const char *name_of(const struct name *t, unsigned code) {
    for (; t->text; t++)
        if (t->code == code) return t->text;
    return NULL;
}
/* Names where there is one, and ranges of numbers: 1-83,BTN_LEFT */
static void put_codes(const struct bits *b, const struct name *names) {
    const char *sep = "";
    for (unsigned c = 0; c <= KEY_MAX; c++) {
        if (!has(b, c)) continue;
        const char *n = name_of(names, c);
        if (n) {
            put("%s%s", sep, n);
        } else {
            unsigned last = c;
            while (last < KEY_MAX && has(b, last + 1) && !name_of(names, last + 1)) last++;
            put(last > c ? "%s%u-%u" : "%s%u", sep, c, last);
            c = last;
        }
        sep = ",";
    }
}
static void put_type(const char *type, const struct bits *b, const struct name *names) {
    int n = count(b);
    if (n == 0) return;
    put("BITS type=%s count=%d codes=", type, n);
    put_codes(b, names);
    put("\n");
}
static void put_device(const struct device *d, int with_props) {
    put("INPUT dev=/dev/input/event%d kind=%s name=\"%s\" bus=0x%02x id=%04x:%04x ver=%04x driver=%s phys=\"%s\"", d->num, kind(d), d->name,
        d->bus, d->vendor, d->product, d->version, d->driver[0] ? d->driver : "-", d->phys);
    if (with_props) {
        put(" props=[");
        put_codes(&d->prop, props);
        put("]");
    }
    put("%s\n", d->inhibited ? " inhibited=yes" : "");
}

static int drop_group(void) {
    gid_t g = getgid();
    if (setresgid(g, g, g) != 0) return -1;
    gid_t r, e, s;
    return getresgid(&r, &e, &s) == 0 && r == g && e == g && s == g ? 0 : -1;
}

/* What is left once the device is open. */
static int ranges_only_filter(void) {
    const struct sock_filter prog[] = {
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_write, 0, 5),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, STDOUT_FILENO, 1, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, STDERR_FILENO, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ioctl, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, EVIOCGID, 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, EVIOCGABS(0), 0, 2),
        BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, EVIOCGABS(ABS_MAX), 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    };
    return ula_sandbox_install_seccomp_prog(prog, sizeof(prog) / sizeof(prog[0]));
}

/* Only system calls the filter allows from here on: no stdio, no malloc. */
static int put_ranges(int fd, const struct device *d) {
    struct input_id id;
    if (ioctl(fd, EVIOCGID, &id) != 0 || id.bustype != d->bus || id.vendor != d->vendor || id.product != d->product) {
        put("INPUT_ERR: the device changed meanwhile, try again\n");
        return ULA_EXIT_ERR;
    }
    for (unsigned a = 0; a <= ABS_MAX; a++) {
        if (!has(&d->abs, a)) continue;
        struct input_absinfo r;
        const char *n = name_of(axes, a);
        int ok = ioctl(fd, EVIOCGABS(a), &r) == 0;
        r.value = 0;
        __asm__ volatile("" : : "r"(&r) : "memory"); /* really erase it */
        if (n) put("ABS axis=%s", n);
        else put("ABS axis=%u", a);
        if (!ok) {
            put(" range=unknown\n");
            continue;
        }
        put(" min=%d max=%d fuzz=%d flat=%d res=%d", r.minimum, r.maximum, r.fuzz, r.flat, r.resolution);
        if (r.resolution > 0 && (a == ABS_X || a == ABS_Y || a == ABS_MT_POSITION_X || a == ABS_MT_POSITION_Y))
            put(" size_mm=%lld", ((long long)r.maximum - r.minimum) / r.resolution);
        put("\n");
    }
    return ULA_EXIT_OK;
}

static int by_number(const void *a, const void *b) {
    return *(const int *)a - *(const int *)b;
}
/* eventN, or -1. */
static int event_number(const char *s) {
    if (strncmp(s, "event", 5) != 0) return -1;
    s += 5;
    size_t n = strlen(s);
    if (n < 1 || n > 3 || strspn(s, "0123456789") != n || (n > 1 && s[0] == '0')) return -1;
    return atoi(s);
}
static int list(void) {
    int nums[1000], n = 0;
    DIR *dir = opendir(sys_class);
    if (dir) {
        for (struct dirent *e; (e = readdir(dir)) && n < 1000;) {
            int num = event_number(e->d_name);
            if (num >= 0) nums[n++] = num;
        }
        closedir(dir);
    }
    qsort(nums, (size_t)n, sizeof(nums[0]), by_number);
    int shown = 0;
    static struct device d;
    for (int i = 0; i < n; i++) {
        if (load(nums[i], &d) != 0) continue;
        put_device(&d, 0);
        shown++;
    }
    if (shown == 0) {
        fprintf(stderr, "INPUT_UNAVAIL: there are no input devices\n");
        return ULA_EXIT_UNAVAIL;
    }
    put("INPUTS count=%d\n", shown);
    return flush();
}

static int usage(void) {
    fprintf(stderr, "Usage: ula-input-diag --list\n"
                    "       ula-input-diag --device /dev/input/eventN [--bits] [--props] [--abs]\n");
    return ULA_EXIT_USAGE;
}
static int deny(const char *why) {
    fprintf(stderr, "SECURITY_DENY: %s\n", why);
    return ULA_EXIT_POLICY;
}

int main(int argc, char **argv) {
    const char *node = NULL;
    int want_list = 0, want_bits = 0, want_props = 0, want_abs = 0, num = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--list") == 0) want_list = 1;
        else if (strcmp(argv[i], "--bits") == 0) want_bits = 1;
        else if (strcmp(argv[i], "--props") == 0) want_props = 1;
        else if (strcmp(argv[i], "--abs") == 0) want_abs = 1;
        else if (strcmp(argv[i], "--device") == 0 && !node && i + 1 < argc) node = argv[++i];
        else return usage();
    }
    if (want_list ? node || want_bits || want_props || want_abs : !node) return usage();
    if (node && (strncmp(node, "/dev/input/", 11) != 0 || (num = event_number(node + 11)) < 0)) return usage();

    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;
    /* The group sleeps while sysfs is read, and is gone for good without --abs. */
    gid_t group = getegid();
    if ((want_abs ? setegid(getgid()) : drop_group()) != 0) return deny("cannot give up the group");
    const struct ula_landlock_rule rules[] = {
        {"/sys/class/input", ula_ll_ro_mask(), 1},
        {"/sys/devices", ula_ll_ro_mask(), 1},
        {want_abs ? node : NULL, ula_ll_ro_dev_mask(), 1},
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        fprintf(stderr, "INPUT_UNAVAIL: Landlock is not available\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE) != 0 ||
        ula_sandbox_files_read_only() != 0)
        return deny("cannot confine the process");
    if (want_list) return list();

    static struct device d;
    if (load(num, &d) != 0) {
        fprintf(stderr, "INPUT_ERR: there is no %s\n", node);
        return ULA_EXIT_ERR;
    }
    put_device(&d, want_props);
    if (want_bits) {
        put_type("key", &d.key, keys);
        put_type("rel", &d.rel, rels);
        put_type("abs", &d.abs, axes);
        put_type("sw", &d.sw, switches);
        put_type("led", &d.led, leds);
    }
    if (!want_abs) return flush();
    if (count(&d.abs) == 0) {
        put("ABS none (this device has no absolute axes)\n");
        return flush();
    }

    if (setegid(group) != 0) return deny("cannot use the group");
    int fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY), err = errno;
    /* The caller has the same UID: it must not reach the open device. */
    if (drop_group() != 0 || prctl(PR_SET_DUMPABLE, 0) != 0) return deny("cannot give up the group");
    if (fd < 0) {
        fprintf(stderr, err == EACCES || err == EPERM ? "INPUT_UNAVAIL: %s: %s (this helper must be setgid input)\n" : "INPUT_ERR: %s: %s\n", node, strerror(err));
        return err == EACCES || err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISCHR(st.st_mode) || major(st.st_rdev) != INPUT_MAJOR || major(st.st_rdev) != d.major || minor(st.st_rdev) != d.minor)
        return deny("not an input event device");
    if (ranges_only_filter() != 0) return deny("cannot confine the process");
    int rc = put_ranges(fd, &d), frc = flush();
    _exit(rc != ULA_EXIT_OK ? rc : frc);
}
