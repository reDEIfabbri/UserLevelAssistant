/* ula-av-diag on made-up trees: only control and camera nodes can be opened,
 * never one that carries sound; with a device open, anything that could fetch
 * sound or images kills the process; names are harmless.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_av_diag_main
#include "../../helpers/tier_b/ula-av-diag.c"
#undef main
#include <signal.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/wait.h>

static int bad;
static char root[PATH_MAX], proc_dir[PATH_MAX + 8], sys_dir[PATH_MAX + 8], dev_dir[PATH_MAX + 8];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static void file(const char *name, const char *text) {
    char path[2 * PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0700) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}
static const char *at(const char *name) {
    static char path[2 * PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    return path;
}

/* What happens to a process that does this after queries_only()? 0 = lives. */
static int fate(int what, unsigned long request) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        static char b[4096];
        struct iovec v = { b, 1 };
        int fd = open("/dev/zero", O_RDONLY);
        if (ula_sandbox_init_no_new_privs() != 0 || queries_only() != 0) _exit(9);
        switch (what) {
        case 0: ioctl(fd, request, b); break;
        case 1: syscall(__NR_read, fd, b, 1); break;
        case 2: syscall(__NR_mmap, NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0); break;
        case 3: syscall(__NR_openat, AT_FDCWD, "/dev/zero", O_RDONLY); break;
        case 4: syscall(__NR_readv, fd, &v, 1); break;
        case 5: syscall(__NR_write, fd, b, 1); break;
        case 6: syscall(__NR_pread64, fd, b, 1, 0); break;
        default: syscall(__NR_write, STDOUT_FILENO, b, 0);
        }
        syscall(__NR_exit_group, 0);
    }
    int st;
    waitpid(pid, &st, 0);
    return WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st);
}

int main(int argc, char **argv) {
    if (argc != 2 || !realpath(argv[1], root)) return 2;
    snprintf(proc_dir, sizeof(proc_dir), "%s/proc", root);
    snprintf(sys_dir, sizeof(sys_dir), "%s/sys", root);
    snprintf(dev_dir, sizeof(dev_dir), "%s/dev", root);
    proc_root = proc_dir, sys_root = sys_dir, dev_root = dev_dir;

    check(number("0", 32) == 0 && number("31", 32) == 31 && number("32", 32) < 0 && number("-1", 32) < 0 && number("", 32) < 0 && number("1a", 32) < 0 && number("001", 32) < 0, "numbers");
    check(numbered("controlC1", "controlC", 32) == 1 && numbered("controlC01", "controlC", 32) < 0 && numbered("pcmC0D0c", "controlC", 32) < 0 && numbered("video63", "video", 64) == 63 && numbered("video64", "video", 64) < 0, "node names");
    check(percent(0, 0, 87) == 0 && percent(87, 0, 87) == 100 && percent(64, 0, 87) == 74 && percent(5, 5, 5) == 0 && percent(LONG_MAX, LONG_MIN, LONG_MAX) == 100, "percent");

    static struct snd_ctl_elem_info info;
    static struct snd_ctl_elem_value v;
    char text[40];
    int zero;
    info.type = SNDRV_CTL_ELEM_TYPE_INTEGER;
    info.count = 128; /* more than there is room for */
    info.value.integer.max = 100;
    for (int i = 0; i < 128; i++) v.value.integer.value[i] = i * 7;
    per_channel(text, sizeof(text), &info, &v, &zero);
    check(strlen(text) < sizeof(text) && strncmp(text, "0%,7%,14%", 9) == 0 && !zero, "many channels");
    info.type = SNDRV_CTL_ELEM_TYPE_BOOLEAN;
    info.count = 2;
    v.value.integer.value[0] = v.value.integer.value[1] = 0;
    per_channel(text, sizeof(text), &info, &v, &zero);
    check(strcmp(text, "off") == 0 && zero, "equal channels are shown once");

    file("proc/cards", " 0 [Evil           ]: USB-Audio - Bad\x1b[31m \"name\"\n                      long name\n");
    file("proc/card0/id", "Evil\n");
    file("proc/card0/codec#0", "Codec: Realtek ALC257\nAddress: 0\n");
    file("proc/card0/pcm0c/sub0/status", "closed\n");
    file("proc/card0/pcm0p/sub0/status", "state: RUNNING\nowner_pid   : 1\n");
    check(put_card(0) == 1 && put_card(1) == 0, "cards");
    out[used] = '\0';
    check(strstr(out, "AV_SND card=0 id=Evil drv=? name=\"Bad?[31m 'name'\" codec=\"Realtek ALC257\" pcm=[0c,0p] running=[0p]") != NULL, out);
    used = 0;

    static const unsigned long good[] = { SNDRV_CTL_IOCTL_ELEM_LIST, SNDRV_CTL_IOCTL_ELEM_INFO, SNDRV_CTL_IOCTL_ELEM_READ, VIDIOC_QUERYCAP, VIDIOC_ENUM_FMT, VIDIOC_ENUM_FRAMESIZES, VIDIOC_ENUMINPUT };
    static const unsigned long evil[] = { SNDRV_CTL_IOCTL_ELEM_WRITE, SNDRV_CTL_IOCTL_ELEM_LOCK, SNDRV_CTL_IOCTL_TLV_WRITE, SNDRV_CTL_IOCTL_SUBSCRIBE_EVENTS, SNDRV_PCM_IOCTL_HW_PARAMS,
                                          SNDRV_PCM_IOCTL_READI_FRAMES, VIDIOC_REQBUFS, VIDIOC_STREAMON, VIDIOC_QBUF, VIDIOC_DQBUF, VIDIOC_EXPBUF, VIDIOC_CREATE_BUFS, VIDIOC_S_FMT, VIDIOC_S_CTRL };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) check(fate(0, good[i]) == 0, "a listed query is allowed");
    for (size_t i = 0; i < sizeof(evil) / sizeof(evil[0]); i++) check(fate(0, evil[i]) == SIGSYS, "recording, streaming and changing are deadly");
    for (int i = 1; i <= 6; i++) check(fate(i, 0) == SIGSYS, "reading, mapping, opening and writing to a device are deadly");
    check(fate(7, 0) == 0, "output is allowed");

    file("sys/class/sound/controlC0/dev", "116:4\n");
    file("sys/class/sound/controlC3/dev", "8:0\n"); /* a disk */
    file("sys/class/video4linux/video0/dev", "81:0\n");
    static const char *const names[] = { "dev/snd/controlC0", "dev/snd/controlC1", "dev/snd/pcmC0D0c", "dev/snd/hwC0D0", "dev/snd/timer", "dev/snd/seq", "dev/fb0", "dev/dri/card0", "dev/video0" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) file(names[i], "");
    check(add_node("sound", "controlC", "/snd/", 0, 116) == 0 && add_node("sound", "controlC", "/snd/", 3, 116) != 0 && add_node("sound", "controlC", "/snd/", 9, 116) != 0, "a node must have the right device number");
    if (ula_sandbox_init_no_new_privs() != 0 || confine() != 0) return 2;
    check(open(at(names[0]), O_RDONLY) >= 0, "the card's control node can be opened");
    for (size_t i = 1; i < sizeof(names) / sizeof(names[0]); i++) check(open(at(names[i]), O_RDONLY) < 0 && errno == EACCES, "no other device can");
    check(open("/etc/passwd", O_RDONLY) < 0, "nothing else either");
    check(open(at(names[0]), O_RDWR) < 0, "not for writing");
    fflush(NULL);
    _exit(bad);
}
