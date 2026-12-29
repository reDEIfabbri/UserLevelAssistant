/* ula-gpu-diag on made-up files: clocks of several drivers, damaged EDIDs,
 * stuck rings, what the display state may show, and that the files next to the
 * allowed ones cannot be opened. Argument: an empty scratch directory.
 * Exit 0 = as specified. */
#define main ula_gpu_diag_main
#include "../../helpers/tier_b/ula-gpu-diag.c"
#undef main
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static int bad;
static char root[PATH_MAX - 200], sys_dir[PATH_MAX - 100], dbg_dir[PATH_MAX - 100], out[65536];

static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n%s\n", what, out);
    bad = 1;
}
static void file(const char *name, const void *data, size_t n) {
    char path[PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (char *p = path + strlen(root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0700) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
    FILE *f = fopen(path, "w");
    if (!f || fwrite(data, 1, n, f) != n || fclose(f) != 0) exit(2);
}
static void put(const char *name, const char *data) {
    file(name, data, strlen(data));
}
/* Run with stdout in out[]. */
#define CAPTURE(call)                                                      \
    do {                                                                   \
        fflush(stdout);                                                    \
        FILE *tmp = tmpfile();                                             \
        int keep = dup(STDOUT_FILENO);                                     \
        if (!tmp || dup2(fileno(tmp), STDOUT_FILENO) < 0) exit(2);         \
        call;                                                              \
        fflush(stdout);                                                    \
        dup2(keep, STDOUT_FILENO);                                         \
        close(keep);                                                       \
        rewind(tmp);                                                       \
        out[fread(out, 1, sizeof(out) - 1, tmp)] = '\0';                   \
        fclose(tmp);                                                       \
    } while (0)
#define HAS(s) (strstr(out, s) != NULL)

static void make_edid(unsigned char *e) {
    static const unsigned char head[] = {0, 255, 255, 255, 255, 255, 255, 0, 0x10, 0xAC, 0x34, 0x12, 0x78, 0x56, 0x34, 0x12, 5, 31, 1, 4, 0xA5, 60, 34};
    static const unsigned char timing[] = {0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x45, 0, 0, 0, 0, 0, 0, 0};
    memset(e, 0, 128);
    memcpy(e, head, sizeof(head));
    memcpy(e + 54, timing, sizeof(timing));
    memcpy(e + 72, "\0\0\0\xFF\0SERIALMARK77\n", 18);
    memcpy(e + 90, "\0\0\0\xFC\0DELL \"X\"\x1b\n   ", 18);
    unsigned sum = 0;
    for (int i = 0; i < 127; i++) sum += e[i];
    e[127] = (unsigned char)(256 - sum % 256);
}

int main(int argc, char **argv) {
    static unsigned char edid[256];
    static char t[8192];
    static struct ring a[128], b[128];
    if (argc != 2 || !realpath(argv[1], t) || strlen(t) >= sizeof(root)) return 2;
    strcpy(root, t);
    snprintf(sys_dir, sizeof(sys_dir), "%s/drm", root);
    snprintf(dbg_dir, sizeof(dbg_dir), "%s/dri", root);
    sys_class = sys_dir;
    debug_dri = dbg_dir;

    /* card0: i915, card1: amdgpu, card2: xe */
    for (int c = 0; c < 3; c++) {
        char n[64];
        snprintf(n, sizeof(n), "drm/card%d/dev", c);
        put(n, "226:0\n");
        snprintf(n, sizeof(n), "drm/card%d/device/vendor", c);
        put(n, "0x1002\n");
        snprintf(n, sizeof(n), "drm/card%d/device/device", c);
        put(n, "0x73bf\n");
    }
    put("drm/card1/device/uevent", "DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n");
    put("drm/card0-HDMI-A-1/status", "connected\n");
    put("drm/card0-HDMI-A-1/modes", "1920x1080\n1280x720\n");
    put("drm/card0-HDMI-A-1/edid", "");
    put("drm/card0-DP-1/status", "disconnected\n");
    put("drm/card0-DP-1/edid", "");
    put("drm/card0/gt/gt0/rps_act_freq_mhz", "300\n");
    put("drm/card0/gt/gt0/rps_cur_freq_mhz", "350\n");
    put("drm/card0/gt/gt0/rps_min_freq_mhz", "100\n");
    put("drm/card0/gt/gt0/rps_max_freq_mhz", "1250\n");
    put("drm/card0/gt/gt0/rps_RP0_freq_mhz", "1250\n");
    put("drm/card0/gt/gt0/throttle_reason_pl1", "1\n");
    put("drm/card0/gt/gt0/throttle_reason_thermal", "1\n");
    put("drm/card1/device/pp_dpm_sclk", "0: 500Mhz \n1: 800Mhz *\n2: 2575Mhz \n");
    put("drm/card1/device/pp_dpm_mclk", "0: 96Mhz *\n1: 1000Mhz \n");
    put("drm/card1/device/gpu_busy_percent", "7\n");
    put("drm/card2/device/tile0/gt0/freq0/act_freq", "0\n");
    put("drm/card2/device/tile0/gt0/freq0/cur_freq", "800\n");
    CAPTURE(report_card(1, 0));
    check(HAS("GPU card=1 drv=- pci=0000:03:00.0 id=1002:73bf connectors=[]"), "a card");
    CAPTURE(report_card(0, 0));
    check(HAS("connectors=[DP-1:disconnected,HDMI-A-1:connected(1920x1080)]"), "connectors in order");
    CAPTURE(report_card(0, 1));
    check(HAS("CONNECTOR name=HDMI-A-1 status=connected") && HAS("modes=2 first=1920x1080"), "connector details");
    CAPTURE(check(intel_clocks(0) == 1, "i915 clocks"));
    check(HAS("CLOCK name=gt0 now_mhz=300 requested_mhz=350") && HAS("throttled=pl1,thermal\n"), "i915 clocks and throttling");
    CAPTURE(check(intel_clocks(1) == 0 && amd_clocks(1) == 1 && amd_clocks(0) == 0, "whose clocks"));
    check(HAS("CLOCK name=core now_mhz=800 min_mhz=500 max_mhz=2575") && HAS("CLOCK name=memory now_mhz=96") && HAS("gpu_percent=7"), "amdgpu clocks");
    CAPTURE(check(intel_clocks(2) == 1, "xe clocks"));
    check(HAS("requested_mhz=800") && HAS("throttled=unknown"), "xe clocks");

    CAPTURE(edid_mode(0));
    check(HAS("EDID connector=HDMI-A-1 bytes=0 status=missing") && !HAS("DP-1 "), "connected without an EDID");
    make_edid(edid);
    CAPTURE(report_edid("DP-1", edid, 128));
    check(HAS("status=ok") && HAS("vendor=DEL product=0x1234 year=2021 model=\"DELL ?X??\" input=digital size_cm=60x34 preferred=1920x1080@60.0Hz"), "a good EDID");
    check(!HAS("SERIAL") && !HAS("12345678") && !HAS("305419896"), "no serial number, in either form");
    edid[60] ^= 1;
    CAPTURE(report_edid("DP-1", edid, 128));
    check(HAS("status=damaged header=ok bad_checksums=1"), "a wrong checksum");
    edid[60] ^= 1;
    edid[126] = 1, edid[127]--;
    CAPTURE(report_edid("DP-1", edid, 128));
    check(HAS("status=damaged") && HAS("length does not match"), "a missing extension block");
    edid[0] = 7;
    CAPTURE(report_edid("DP-1", edid, 128));
    check(HAS("header=bad") && !HAS("vendor="), "not an EDID");
    CAPTURE(report_edid("DP-1", edid, 40));
    check(HAS("too_short"), "a short EDID");
    srand(1);
    CAPTURE(for (int i = 0; i < 3000; i++) {
        make_edid(edid);
        for (int k = 0; k < 6; k++) edid[8 + rand() % 248] = (unsigned char)rand();
        edid[75] = 0xFF;
        report_edid("X", edid, (size_t)(rand() % 257));
    });
    for (char *p = out; *p; p++)
        if (!isprint((unsigned char)*p) && *p != '\n') { check(0, "control codes from a damaged EDID"); break; }

    strcpy(t, "--- ring 0 (gfx_0.0.0) ---\nLast signaled fence          0x00000010\nLast emitted                 0x00000012\nLast signaled trailing fence 0x00000001\nLast emitted                 0x00000001\n"
              "--- ring 1 (sdma0) ---\nLast signaled fence          0x00000005\nLast emitted                 0x00000005\n");
    check(parse_rings(t, a, 128) == 2 && strcmp(a[0].name, "gfx_0.0.0") == 0 && a[0].done == 16 && a[0].sent == 18 && a[1].done == 5, "amdgpu rings");
    memcpy(b, a, sizeof(b));
    CAPTURE(report_rings(a, 2, b, 2));
    check(HAS("RING name=gfx_0.0.0 state=stuck done=16 sent=18") && HAS("RING name=sdma0 state=idle") && HAS("RINGS count=2 stuck=1"), "a stuck ring");
    b[0].done = 17;
    CAPTURE(report_rings(a, 2, b, 2));
    check(HAS("state=busy") && HAS("stuck=0"), "a busy ring");
    CAPTURE(report_rings(a, 0, a, 2));
    check(HAS("stuck=0"), "one look is not enough for stuck");
    strcpy(t, "--- ring 3 ---\nLast signaled fence 0x00000000000000ff\nLast emitted        0x00000000000000ff\nLast sync to ring 0 0x0000000000000001\n");
    check(parse_rings(t, a, 128) == 1 && strcmp(a[0].name, "ring3") == 0 && a[0].done == 255 && a[0].sent == 255, "radeon rings");
    strcpy(t, "fence 41 42\n");
    check(parse_rings(t, a, 128) == 1 && a[0].done == 41 && a[0].sent == 42, "virtio fence");
    strcpy(t, "--- ring 0 (a) ---\n--- ring 1 (b) ---\n--- ring 2 (c) ---\n");
    check(parse_rings(t, a, 2) == 2 && strcmp(ring_state(&a[0], &a[0]), "unknown") == 0, "more rings than room, and no numbers");

    strcpy(t, "plane[32]: plane-0\n\tcrtc=crtc-0\n\tfb=40\n\t\tallocated by = SECRETPROG\n\t\tformat=XR24 little-endian (0x34325258)\n\t\tsize=1280x800\n\t\tlayers:\n\t\t\tsize[0]=1280x800\n\t\t\t\tvaddr=000000008c043b08\n"
              "\tcrtc-pos=1280x800+0+0\nplane[33]: cursor \"x\"\n\tcrtc=(null)\n\tfb=0\ncrtc[36]: crtc-0\n\tenable=1\n\tactive=1\n\tplanes_changed=1\n\tmode: \"1280x800\": 75 107300 1280 1600\n"
              "connector[37]: Virtual-1\n\tcrtc=crtc-0\nprivate: SECRETPROG\n\tcrtc=zz\n");
    CAPTURE(report_state(t));
    check(HAS("PLANE name=plane-0 crtc=crtc-0 format=XR24 size=1280x800 crtc_pos=1280x800+0+0\n") && HAS("CRTC name=crtc-0 enable=1 active=1 mode=1280x800@75Hz\n") &&
          HAS("CONNECTOR name=Virtual-1 crtc=crtc-0\n") && HAS("PLANES count=2 unused=1"), "display state");
    check(!HAS("SECRETPROG") && !HAS("8c043b08") && !HAS("zz"), "no program names or addresses");

    /* The privileged step, without the privilege: scratch files we may read. */
    put("dri/1/amdgpu_vram", "PIXELS");
    put("dri/1/amdgpu_gpu_recover", "0");
    put("dri/1/amdgpu_fence_info", "--- ring 0 (gfx) ---\n");
    put("dri/2/pstate", "07: core 324 MHz memory 648 MHz\n0f: core 1006 MHz\tmemory 6008 MHz AC DC *\nptr 0xffff888112345678\n");
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        if (ula_sandbox_init_no_new_privs() != 0) _exit(9);
        int err, fd = confine(1, ring_files, &err), r = 0;
        char p[PATH_MAX];
        if (fd < 0 || strcmp(file_name(fd), "amdgpu_fence_info") != 0 || from_start(fd, t, sizeof(t)) != 21 || from_start(fd, t, sizeof(t)) != 21) r = 10;
        snprintf(p, sizeof(p), "%s/1/amdgpu_vram", debug_dri);
        if (open(p, O_RDONLY) >= 0) r = 11;
        snprintf(p, sizeof(p), "%s/1/amdgpu_gpu_recover", debug_dri);
        if (open(p, O_RDONLY) >= 0) r = 12;
        snprintf(p, sizeof(p), "%s/1/amdgpu_fence_info", debug_dri);
        if (open(p, O_WRONLY) >= 0 || open(p, O_RDWR) >= 0) r = 13;
        snprintf(p, sizeof(p), "%s/1", debug_dri);
        if (open(p, O_RDONLY | O_DIRECTORY) >= 0) r = 14;
        syscall(SYS_exit_group, r);
    }
    int st;
    check(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0, "only the one file, only for reading");
    if (WIFEXITED(st) && WEXITSTATUS(st)) fprintf(stderr, "  case %d\n", WEXITSTATUS(st));
    for (const char *const *f = clock_files; *f; f++) check(!strstr(*f, "recover") && !strstr(*f, "wedged"), "clock files");
    for (const char *const *f = ring_files; *f; f++) check(!strstr(*f, "recover") && !strstr(*f, "wedged") && !strstr(*f, "error"), "ring files");

    strcpy(t, "07: core 324 MHz memory 648 MHz\n0f: core 1006 MHz\tmemory 6008 MHz AC DC *\nptr 0xffff888112345678 \x1b[2J\n");
    CAPTURE(report_table("pstate", t));
    check(HAS("| 0f: core 1006 MHz memory 6008 MHz AC DC *\n") && HAS("[kptr]") && !HAS("888112345678") && !HAS("\x1b"), "a driver's own table");
    t[0] = '\0';
    for (int i = 0; i < 40; i++) strcat(t, "line\n");
    CAPTURE(report_table("x", t));
    check(HAS("TABLE_CUT lines=16\n"), "a long table is cut");
    return bad;
}
