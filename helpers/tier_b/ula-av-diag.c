/* ula-av-diag: why is there no sound, why is the camera not found.
 *
 * It must never hear or see anything. Cards, streams and names come from public
 * files in /proc/asound and /sys. Jacks, mixer and camera formats need the
 * control and camera nodes: Landlock has a rule for each of those and for no
 * other device, so the nodes that carry sound cannot be opened. The capability
 * is effective only while they are opened. From then on the process can write to
 * stdout and stderr, exit, and send a short list of queries about settings;
 * reading, mapping or streaming kills it. Nothing is changed. */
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
#include <linux/videodev2.h>
#include <sound/asound.h>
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

#define MAX_CARDS 32
#define MAX_CAMS 64
#define MAX_ELEMS 512

static const char *proc_root = "/proc/asound"; /* tests/c/av_diag.c points these at made-up trees */
static const char *sys_root = "/sys";
static const char *dev_root = "/dev";

/* ---- output: one buffer, one write() ----------------------------------------- */

static char out[65536];
static size_t used;

__attribute__((format(printf, 1, 2))) static void put(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out + used, sizeof(out) - used, fmt, ap);
    va_end(ap);
    if (n > 0) used += (size_t)n < sizeof(out) - used ? (size_t)n : sizeof(out) - used - 1;
}

static int flush(void) {
    for (size_t done = 0; done < used;) {
        ssize_t n = write(STDOUT_FILENO, out + done, used - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return ULA_EXIT_ERR;
        done += (size_t)n;
    }
    used = 0;
    return ULA_EXIT_OK;
}

__attribute__((format(printf, 2, 3))) static int fail(int rc, const char *fmt, ...) {
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (n > 0 && write(STDERR_FILENO, b, (size_t)n < sizeof(b) ? (size_t)n : sizeof(b) - 1) < 0) return ULA_EXIT_ERR;
    return rc;
}

/* Devices choose their own names: printable ASCII only, no quotes. */
static void clean(const char *in, size_t max, char *to, size_t sz) {
    size_t k = 0;
    for (size_t i = 0; i < max && in[i] && in[i] != '\n' && k + 1 < sz; i++) {
        unsigned char c = (unsigned char)in[i];
        to[k++] = c < 32 || c > 126 ? '?' : c == '"' ? '\'' : (char)c;
    }
    while (k && to[k - 1] == ' ') k--;
    to[k] = '\0';
}
#define CLEAN(from, to) clean((const char *)(from), sizeof(from), to, sizeof(to))

/* ---- public files -------------------------------------------------------------- */

static ssize_t slurp(const char *path, char *b, size_t sz) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -1;
    size_t n = 0;
    for (ssize_t k; n < sz - 1 && (k = read(fd, b + n, sz - 1 - n)) > 0;) n += (size_t)k;
    close(fd);
    b[n] = '\0';
    return (ssize_t)n;
}

/* The value of "key: value" in a text */
static int field(const char *text, const char *key, char *to, size_t sz) {
    size_t n = strlen(key);
    for (const char *p = text; p; p = (p = strchr(p, '\n')) ? p + 1 : NULL) {
        if (strncmp(p, key, n) != 0 || p[n] != ':') continue;
        p += n + 1;
        while (*p == ' ') p++;
        clean(p, sz, to, sz);
        return 1;
    }
    to[0] = '\0';
    return 0;
}

static void driver_of(const char *class, const char *name, char *to, size_t sz) {
    char path[PATH_MAX], link[PATH_MAX];
    snprintf(path, sizeof(path), "%.3000s/class/%s/%.64s/device/driver", sys_root, class, name);
    ssize_t n = readlink(path, link, sizeof(link) - 1);
    if (n < 0) n = 0;
    link[n] = '\0';
    const char *base = strrchr(link, '/');
    clean(base ? base + 1 : "?", sz, to, sz);
}

static int node_number(const char *class, const char *name, unsigned *ma, unsigned *mi) {
    char path[PATH_MAX], b[32];
    snprintf(path, sizeof(path), "%s/class/%s/%s/dev", sys_root, class, name);
    return slurp(path, b, sizeof(b)) > 0 && sscanf(b, "%u:%u", ma, mi) == 2 ? 0 : -1;
}

/* <prefix><number>, without leading zeros; -1 = something else */
static int numbered(const char *name, const char *prefix, int max) {
    size_t n = strlen(prefix), d;
    if (strncmp(name, prefix, n) != 0) return -1;
    d = strspn(name + n, "0123456789");
    if (d < 1 || d > 2 || name[n + d] || (d == 2 && name[n] == '0')) return -1;
    int v = atoi(name + n);
    return v < max ? v : -1;
}

static int by_number(const struct dirent **a, const struct dirent **b) { return strverscmp((*a)->d_name, (*b)->d_name); }
static int is_pcm(const struct dirent *d) { return strncmp(d->d_name, "pcm", 3) == 0 && isdigit((unsigned char)d->d_name[3]); }
static int is_codec(const struct dirent *d) { return strncmp(d->d_name, "codec", 5) == 0; }

/* Sound card from the public files. 0 = there is none with this number. */
static int put_card(int card) {
    char path[PATH_MAX], text[4096], id[32], drv[32], name[80] = "", codecs[256] = "", pcm[512] = "", busy[256] = "";
    snprintf(path, sizeof(path), "%s/card%d/id", proc_root, card);
    if (slurp(path, text, sizeof(text)) < 0) return 0;
    clean(text, sizeof(text), id, sizeof(id));
    snprintf(path, sizeof(path), "%s/cards", proc_root);
    if (slurp(path, text, sizeof(text)) > 0) {
        for (char *p = text; p; p = (p = strchr(p, '\n')) ? p + 1 : NULL) {
            char *dash = strstr(p, " - "), *nl = strchr(p, '\n'), *end;
            if (strtol(p, &end, 10) == card && end > p && *end == ' ' && dash && (!nl || dash < nl)) clean(dash + 3, sizeof(name), name, sizeof(name));
        }
    }
    snprintf(path, sizeof(path), "card%d", card);
    driver_of("sound", path, drv, sizeof(drv));

    char dir[PATH_MAX];
    struct dirent **e;
    snprintf(dir, sizeof(dir), "%.200s/card%d", proc_root, card);
    int n = scandir(dir, &e, is_codec, by_number);
    for (int i = 0; i < n; i++) {
        char codec[64];
        size_t k = strlen(codecs);
        snprintf(path, sizeof(path), "%.300s/%s", dir, e[i]->d_name);
        if (slurp(path, text, 512) > 0 && field(text, "Codec", codec, sizeof(codec))) snprintf(codecs + k, sizeof(codecs) - k, "%s%s", k ? "," : "", codec);
        free(e[i]);
    }
    if (n >= 0) free(e);
    n = scandir(dir, &e, is_pcm, by_number);
    for (int i = 0; i < n; i++) {
        size_t k = strlen(pcm), m = strlen(busy);
        snprintf(pcm + k, sizeof(pcm) - k, "%s%.8s", k ? "," : "", e[i]->d_name + 3);
        snprintf(path, sizeof(path), "%.300s/%s/sub0/status", dir, e[i]->d_name);
        if (slurp(path, text, sizeof(text)) > 0 && strstr(text, "RUNNING")) snprintf(busy + m, sizeof(busy) - m, "%s%.8s", m ? "," : "", e[i]->d_name + 3);
        free(e[i]);
    }
    if (n >= 0) free(e);
    put("AV_SND card=%d id=%s drv=%s name=\"%s\" codec=\"%s\" pcm=[%s] running=[%s]", card, id, drv, name, codecs, pcm, busy);
    return 1;
}

/* ---- confinement ---------------------------------------------------------------- */

#define REFUSE BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS)
#define ALLOW BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
#define IS(v, t, f) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(v), t, f)

/* With a device open: these queries, write() to 1 and 2, exit. Else death. */
static int queries_only(void) {
    const struct sock_filter f[] = {
        IS(__NR_exit_group, 0, 1),
        ALLOW,
        IS(__NR_write, 0, 5),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        IS(STDOUT_FILENO, 1, 0),
        IS(STDERR_FILENO, 0, 1),
        ALLOW,
        REFUSE,
        IS(__NR_ioctl, 1, 0),
        REFUSE,
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        IS(SNDRV_CTL_IOCTL_ELEM_LIST, 7, 0),
        IS(SNDRV_CTL_IOCTL_ELEM_INFO, 6, 0),
        IS(SNDRV_CTL_IOCTL_ELEM_READ, 5, 0),
        IS(VIDIOC_QUERYCAP, 4, 0),
        IS(VIDIOC_ENUM_FMT, 3, 0),
        IS(VIDIOC_ENUM_FRAMESIZES, 2, 0),
        IS(VIDIOC_ENUMINPUT, 1, 0),
        REFUSE,
        ALLOW,
    };
    return ula_sandbox_install_seccomp_prog(f, sizeof(f) / sizeof(f[0]));
}

struct node {
    int num, fd, err;
    unsigned major, minor;
    char path[512];
};
static struct node nodes[MAX_CAMS];
static int nnodes;

static int add_node(const char *class, const char *prefix, const char *dir, int num, unsigned want_major) {
    if (nnodes == MAX_CAMS) return -1;
    struct node *d = &nodes[nnodes];
    *d = (struct node){ .num = num, .fd = -1, .err = ENOENT };
    char name[32];
    snprintf(name, sizeof(name), "%.16s%d", prefix, num);
    if (snprintf(d->path, sizeof(d->path), "%s%s%s", dev_root, dir, name) >= (int)sizeof(d->path)) return -1;
    if (node_number(class, name, &d->major, &d->minor) != 0 || d->major != want_major) return -1;
    nnodes++;
    return 0;
}

static int confine(void) {
    static struct ula_landlock_rule rules[5 + MAX_CAMS];
    char p[4][PATH_MAX];
    size_t k = 0;
    snprintf(p[0], sizeof(p[0]), "%s", proc_root);
    snprintf(p[1], sizeof(p[1]), "%s/class/sound", sys_root);
    snprintf(p[2], sizeof(p[2]), "%s/class/video4linux", sys_root);
    snprintf(p[3], sizeof(p[3]), "%s/devices", sys_root);
    for (; k < 4; k++) rules[k] = (struct ula_landlock_rule){ p[k], ula_ll_ro_mask(), 1 };
    for (int i = 0; i < nnodes; i++) rules[k++] = (struct ula_landlock_rule){ nodes[i].path, ula_ll_ro_dev_mask(), 1 };
    if (ula_sandbox_apply_landlock(rules, k) != 0 || ula_sandbox_files_read_only() != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0)
        return fail(-1, "SANDBOX_DENY: cannot confine the helper\n");
    return 0;
}

/* Opens the nodes, gives up the capability and locks the process in. */
static int open_nodes(void) {
    if (ula_sandbox_set_effective_caps(1ULL << CAP_DAC_READ_SEARCH) != 0) return -1;
    for (int i = 0; i < nnodes; i++) {
        struct node *d = &nodes[i];
        struct stat st;
        d->fd = open(d->path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW | O_NOCTTY);
        d->err = d->fd < 0 ? errno : 0;
        if (d->fd >= 0 && (fstat(d->fd, &st) != 0 || !S_ISCHR(st.st_mode) || st.st_rdev != makedev(d->major, d->minor))) {
            close(d->fd);
            d->fd = -1;
            d->err = ENXIO;
        }
    }
    /* The caller has the same UID: it must not reach the open devices. */
    if (ula_sandbox_keep_only_caps(0) != 0 || prctl(PR_SET_DUMPABLE, 0) != 0 || queries_only() != 0) return fail(-1, "SANDBOX_DENY: cannot confine the helper\n");
    return 0;
}

/* ---- mixer ---------------------------------------------------------------------- */

static struct snd_ctl_elem_id ids[MAX_ELEMS];

static int list_controls(int fd) {
    struct snd_ctl_elem_list l;
    memset(&l, 0, sizeof(l));
    l.space = MAX_ELEMS;
    l.pids = ids;
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) != 0) return -1;
    return l.used < MAX_ELEMS ? (int)l.used : MAX_ELEMS;
}

static int info_of(int fd, const struct snd_ctl_elem_id *id, struct snd_ctl_elem_info *info) {
    memset(info, 0, sizeof(*info));
    info->id = *id;
    return ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, info);
}

static int value_of(int fd, const struct snd_ctl_elem_id *id, struct snd_ctl_elem_value *v) {
    memset(v, 0, sizeof(*v));
    v->id = *id;
    return ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, v);
}

/* Controls that make a computer silent when they are off */
static int matters(const char *name) {
    static const char *const words[] = { "Playback", "Capture", "Master", "PCM", "Speaker", "Headphone", NULL };
    for (int i = 0; words[i]; i++) {
        if (strstr(name, words[i])) return 1;
    }
    return 0;
}

static int ends_with(const char *s, const char *end) {
    size_t n = strlen(s), k = strlen(end);
    return n >= k && strcmp(s + n - k, end) == 0;
}

static void put_jacks(int fd) {
    static struct snd_ctl_elem_info info;
    static struct snd_ctl_elem_value v;
    int n = list_controls(fd), shown = 0;
    put(" jacks=[");
    for (int i = 0; i < n; i++) {
        char name[64];
        CLEAN(ids[i].name, name);
        if (ids[i].iface != SNDRV_CTL_ELEM_IFACE_CARD || !ends_with(name, " Jack") || info_of(fd, &ids[i], &info) != 0 || info.type != SNDRV_CTL_ELEM_TYPE_BOOLEAN ||
            value_of(fd, &ids[i], &v) != 0)
            continue;
        name[strlen(name) - 5] = '\0';
        if (ends_with(name, " Phantom")) continue; /* fixed parts without detection */
        put("%s%s:%s", shown++ ? "; " : "", name, v.value.integer.value[0] ? "plugged" : "unplugged");
    }
    put("]\n");
}

struct control {
    char name[64];
    unsigned index;
    char toggle[24], level[40], choice[72]; /* "" = it has none */
    int silent;
};
static struct control controls[MAX_ELEMS];
static int ncontrols;

static struct control *control_named(const char *name, unsigned index) {
    for (int i = 0; i < ncontrols; i++) {
        if (controls[i].index == index && strcmp(controls[i].name, name) == 0) return &controls[i];
    }
    if (ncontrols == MAX_ELEMS) return NULL;
    struct control *c = &controls[ncontrols++];
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->index = index;
    return c;
}

static int percent(long v, long min, long max) {
    if (v <= min || max <= min) return 0;
    return v >= max ? 100 : (int)(((long double)v - min) * 100 / ((long double)max - min) + 0.5L);
}

/* One value per channel; one alone if all are equal. */
static void per_channel(char *to, size_t sz, const struct snd_ctl_elem_info *info, const struct snd_ctl_elem_value *v, int *zero) {
    unsigned n = info->count < 8 ? info->count : 8, same = 1;
    *zero = 1;
    for (unsigned i = 0; i < n; i++) {
        same &= v->value.integer.value[i] == v->value.integer.value[0];
        *zero &= v->value.integer.value[i] <= info->value.integer.min;
    }
    to[0] = '\0';
    for (unsigned i = 0; i < (same ? 1 : n); i++) {
        size_t k = strlen(to);
        if (info->type == SNDRV_CTL_ELEM_TYPE_BOOLEAN) snprintf(to + k, sz - k, "%s%s", i ? "," : "", v->value.integer.value[i] ? "on" : "off");
        else snprintf(to + k, sz - k, "%s%d%%", i ? "," : "", percent(v->value.integer.value[i], info->value.integer.min, info->value.integer.max));
    }
}

static void read_control(int fd, const struct snd_ctl_elem_id *id) {
    static struct snd_ctl_elem_info info;
    static struct snd_ctl_elem_value v;
    char name[64];
    int zero;
    if (id->iface != SNDRV_CTL_ELEM_IFACE_MIXER || info_of(fd, id, &info) != 0) return;
    /* Volatile ones change by themselves, such as level meters, which follow
     * the sound in the room. */
    if (!(info.access & SNDRV_CTL_ELEM_ACCESS_READ) || info.access & (SNDRV_CTL_ELEM_ACCESS_INACTIVE | SNDRV_CTL_ELEM_ACCESS_VOLATILE) || info.count < 1) return;
    if (info.type != SNDRV_CTL_ELEM_TYPE_BOOLEAN && info.type != SNDRV_CTL_ELEM_TYPE_INTEGER && info.type != SNDRV_CTL_ELEM_TYPE_ENUMERATED) return;
    if (value_of(fd, id, &v) != 0) return;
    CLEAN(id->name, name);
    if (ends_with(name, " Switch") || ends_with(name, " Volume")) name[strlen(name) - 7] = '\0';
    struct control *c = control_named(name, id->index);
    if (!c) return;
    if (info.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
        unsigned item = v.value.enumerated.item[0];
        info.value.enumerated.item = item;
        if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) == 0 && info.value.enumerated.item == item) CLEAN(info.value.enumerated.name, c->choice);
        return;
    }
    int is_switch = info.type == SNDRV_CTL_ELEM_TYPE_BOOLEAN;
    per_channel(is_switch ? c->toggle : c->level, is_switch ? sizeof(c->toggle) : sizeof(c->level), &info, &v, &zero);
    c->silent |= zero && matters(name);
}

static int mixer(const struct node *d) {
    int n = list_controls(d->fd), silent = 0;
    if (n < 0) return fail(ULA_EXIT_ERR, "AV_ERROR card=%d: %s\n", d->num, strerror(errno));
    for (int i = 0; i < n; i++) read_control(d->fd, &ids[i]);
    for (int i = 0; i < ncontrols; i++) silent += controls[i].silent;
    put("AV_MIXER card=%d controls=%d off_or_zero=%d\n", d->num, ncontrols, silent);
    for (int first = 1; first >= 0; first--) { /* the silent ones first */
        for (int i = 0; i < ncontrols; i++) {
            const struct control *c = &controls[i];
            if (c->silent != first) continue;
            put("control=\"%s\"", c->name);
            if (c->index) put(" index=%u", c->index);
            if (c->toggle[0]) put(" switch=%s", c->toggle);
            if (c->level[0]) put(" volume=%s", c->level);
            if (c->choice[0]) put(" value=\"%s\"", c->choice);
            put("\n");
        }
    }
    put("NOTE: hardware mixer only; PipeWire or PulseAudio can mute in software too\n");
    return flush();
}

static int snd(const int *cards, int n) {
    /* The nodes are open and nothing else can be read: what the public files
     * say is in the buffer already, one line per card, without its end. */
    static char lines[sizeof(out)];
    memcpy(lines, out, used);
    lines[used] = '\0';
    used = 0;
    char *p = lines;
    for (int i = 0; i < n; i++) {
        char *end = strchr(p, '\n');
        if (!end) break;
        *end = '\0';
        put("%s", p);
        p = end + 1;
        const struct node *d = NULL;
        for (int k = 0; k < nnodes; k++) d = nodes[k].num == cards[i] ? &nodes[k] : d;
        if (d && d->fd >= 0) put_jacks(d->fd);
        else put(" jacks=unknown\n");
    }
    return flush();
}

/* ---- camera --------------------------------------------------------------------- */

static void fourcc(uint32_t f, char *to) {
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)(f >> (8 * i) & 0x7f);
        to[i] = isalnum(c) ? (char)c : c == ' ' ? '_' : '?';
    }
    to[4] = '\0';
}

static void put_formats(int fd, uint32_t type) {
    static struct v4l2_fmtdesc f;
    static struct v4l2_frmsizeenum s;
    put(" formats=[");
    for (unsigned i = 0; i < 16; i++) {
        char name[5];
        memset(&f, 0, sizeof(f));
        f.index = i;
        f.type = type;
        if (ioctl(fd, VIDIOC_ENUM_FMT, &f) != 0) break;
        fourcc(f.pixelformat, name);
        uint32_t w = 0, h = 0;
        for (unsigned k = 0; k < 64; k++) {
            memset(&s, 0, sizeof(s));
            s.index = k;
            s.pixel_format = f.pixelformat;
            if (ioctl(fd, VIDIOC_ENUM_FRAMESIZES, &s) != 0) break;
            uint32_t sw = s.type == V4L2_FRMSIZE_TYPE_DISCRETE ? s.discrete.width : s.stepwise.max_width;
            uint32_t sh = s.type == V4L2_FRMSIZE_TYPE_DISCRETE ? s.discrete.height : s.stepwise.max_height;
            if ((uint64_t)sw * sh > (uint64_t)w * h) w = sw, h = sh;
            if (s.type != V4L2_FRMSIZE_TYPE_DISCRETE) break;
        }
        put("%s%s", i ? "," : "", name);
        if (w) put(":%ux%u", w, h);
    }
    put("]");
}

static int cam(void) {
    int bad = 0;
    for (int i = 0; i < nnodes; i++) {
        static struct v4l2_capability c;
        static struct v4l2_input in;
        const struct node *d = &nodes[i];
        char drv[24], card[40], bus[40];
        memset(&c, 0, sizeof(c));
        if (d->fd < 0 || ioctl(d->fd, VIDIOC_QUERYCAP, &c) != 0) {
            int err = d->fd < 0 ? d->err : errno;
            put("AV_CAM dev=%d error=\"%s\"\n", d->num, strerror(err));
            bad = bad == ULA_EXIT_UNAVAIL || err == EACCES || err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
            continue;
        }
        CLEAN(c.driver, drv);
        CLEAN(c.card, card);
        CLEAN(c.bus_info, bus);
        uint32_t caps = c.capabilities & V4L2_CAP_DEVICE_CAPS ? c.device_caps : c.capabilities;
        int capture = (caps & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE)) != 0;
        put("AV_CAM dev=%d driver=%s card=\"%s\" bus=%s kind=%s", d->num, drv, card, bus,
            capture ? "camera" : caps & V4L2_CAP_META_CAPTURE ? "metadata" : caps & (V4L2_CAP_VIDEO_M2M | V4L2_CAP_VIDEO_M2M_MPLANE) ? "codec" : "other");
        if (capture) {
            put(" streaming=%s", caps & V4L2_CAP_STREAMING ? "yes" : "no");
            memset(&in, 0, sizeof(in));
            if (ioctl(d->fd, VIDIOC_ENUMINPUT, &in) == 0 && in.status & (V4L2_IN_ST_NO_POWER | V4L2_IN_ST_NO_SIGNAL))
                put(" input=%s", in.status & V4L2_IN_ST_NO_POWER ? "no-power" : "no-signal");
            put_formats(d->fd, caps & V4L2_CAP_VIDEO_CAPTURE ? V4L2_BUF_TYPE_VIDEO_CAPTURE : V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE);
        }
        put("\n");
    }
    int rc = flush();
    return rc != ULA_EXIT_OK ? rc : bad;
}

/* ---- main ----------------------------------------------------------------------- */

static int usage(void) {
    return fail(ULA_EXIT_USAGE, "Usage: ula-av-diag snd [--card <0..31>]     sound cards, streams and jacks\n"
                                "       ula-av-diag mixer --card <0..31>     switches and volumes\n"
                                "       ula-av-diag cam [--dev <0..63>]      cameras and their formats\n");
}

static int number(const char *s, int max) { return s[0] && strlen(s) <= 2 && strspn(s, "0123456789") == strlen(s) && atoi(s) < max ? atoi(s) : -1; }

static int run(const char *what, int only) {
    static int cards[MAX_CARDS];
    int n = 0, is_cam = strcmp(what, "cam") == 0, is_snd = strcmp(what, "snd") == 0;
    /* Names first: Landlock needs one rule per node. */
    char path[PATH_MAX];
    struct dirent **e;
    snprintf(path, sizeof(path), "%s/class/%s", sys_root, is_cam ? "video4linux" : "sound");
    int k = scandir(path, &e, NULL, by_number);
    for (int i = 0; i < k; i++) {
        int num = is_cam ? numbered(e[i]->d_name, "video", MAX_CAMS) : numbered(e[i]->d_name, "controlC", MAX_CARDS);
        if (num >= 0 && (only < 0 || only == num)) {
            if (is_cam) add_node("video4linux", "video", "/", num, 81);
            else add_node("sound", "controlC", "/snd/", num, 116);
        }
        free(e[i]);
    }
    if (k >= 0) free(e);
    if (confine() != 0) return ULA_EXIT_UNAVAIL;

    if (!is_cam) {
        for (int c = 0; c < MAX_CARDS; c++) {
            size_t before = used;
            if ((only >= 0 && only != c) || !put_card(c)) continue;
            cards[n++] = c;
            if (is_snd) put("\n");
            else used = before;
        }
    }
    if (is_cam ? nnodes == 0 : n == 0) {
        if (only >= 0) return fail(ULA_EXIT_ERR, "AV_ERROR: there is no %s %d\n", is_cam ? "camera" : "sound card", only);
        return fail(ULA_EXIT_UNAVAIL, is_cam ? "UNAVAILABLE: the kernel knows no camera. A USB one: see ula-usb-ctl list for its driver; else ula-dmesg\n"
                                             : "UNAVAILABLE: the kernel knows no sound card. See ula-dmesg for missing firmware, and ula-pci-diag for the device\n");
    }
    if (open_nodes() != 0) return ULA_EXIT_UNAVAIL;
    if (is_cam) return cam();
    if (is_snd) return snd(cards, n);
    if (nnodes == 0 || nodes[0].fd < 0) {
        int err = nnodes ? nodes[0].err : ENOENT;
        return fail(err == EACCES || err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR, "AV_ERROR card=%d: cannot open its mixer: %s\n", only, strerror(err));
    }
    return mixer(&nodes[0]);
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "";
    int is_cam = strcmp(what, "cam") == 0, is_snd = strcmp(what, "snd") == 0, is_mixer = strcmp(what, "mixer") == 0, only = -1;
    if (!is_cam && !is_snd && !is_mixer) return usage();
    if (argc == 4 && strcmp(argv[2], is_cam ? "--dev" : "--card") == 0) {
        only = number(argv[3], is_cam ? MAX_CAMS : MAX_CARDS);
        if (only < 0) return usage();
    } else if (argc != 2 || is_mixer) {
        return usage();
    }
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(1ULL << CAP_DAC_READ_SEARCH) != 0 || ula_sandbox_set_effective_caps(0) != 0)
        return fail(ULA_EXIT_UNAVAIL, "SANDBOX_DENY: cannot restrict privileges\n");
    _exit(run(what, only)); /* exit() may make calls that the filter kills */
}
