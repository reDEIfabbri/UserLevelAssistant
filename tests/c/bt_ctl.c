/* ula-bt-ctl without an adapter: the socket filter passes scan results only,
 * never pairing keys, and stays; names from strangers are harmless; Bluetooth
 * keyboards protect the adapter; only HCI sockets can be opened.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_bt_ctl_main
#include "../../helpers/tier_b/ula-bt-ctl.c"
#undef main

static int bad;
static char root[PATH_MAX];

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
static void file(const char *name, const char *text) {
    char path[2 * PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", root, name);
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

/* Does a management message with this event and command arrive? */
static int passes(const int s[2], unsigned event, unsigned op) {
    uint8_t m[32] = { (uint8_t)event, (uint8_t)(event >> 8), 0, 0, 3, 0, (uint8_t)op, (uint8_t)(op >> 8), 0 }, b[64];
    if (send(s[1], m, sizeof(m), 0) != (ssize_t)sizeof(m) && errno != EPERM) exit(2);
    return recv(s[0], b, sizeof(b), MSG_DONTWAIT) == (ssize_t)sizeof(m);
}

static size_t device_found(uint8_t *b, uint8_t last, int rssi, const uint8_t *eir, size_t n) {
    memset(b, 0, 14);
    b[0] = last;
    b[7] = (uint8_t)rssi;
    b[12] = (uint8_t)n;
    b[13] = (uint8_t)(n >> 8);
    memcpy(b + 14, eir, n);
    return 14 + n;
}

int main(int argc, char **argv) {
    if (argc != 2 || !realpath(argv[1], root)) return 2;
    sys_root = root;
    check(adapter_ok("hci0") && !adapter_ok("hci10") && !adapter_ok("hci") && !adapter_ok("../0") && !adapter_ok(""), "adapter names");

    int s[2], off = 0;
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, s) != 0) return 2;
    check(passes(s, 0x0009, 0), "without the filter a key event arrives");
    check(only_scan_results(s[0]) == 0, "attach the filter");
    check(passes(s, MGMT_EV_DEVICE_FOUND, 0) && passes(s, MGMT_EV_DISCOVERING, 0) && passes(s, MGMT_EV_COMPLETE, MGMT_START_DISCOVERY) && passes(s, MGMT_EV_STATUS, MGMT_STOP_DISCOVERY), "scan results pass");
    int others = 0;
    for (unsigned ev = 0; ev < 0x10000; ev++) others += ev != 1 && ev != 2 && ev != 0x12 && ev != 0x13 && passes(s, ev, MGMT_START_DISCOVERY);
    for (unsigned op = 0; op < 0x400; op++) others += op != 0x23 && op != 0x24 && (passes(s, 1, op) || passes(s, 2, op));
    check(others == 0, "nothing else passes, such as new link keys");
    check(setsockopt(s[0], SOL_SOCKET, SO_DETACH_FILTER, &off, sizeof(off)) != 0 && errno == EPERM, "the filter cannot be removed");

    uint8_t b[2048];
    const uint8_t headset[] = { 4, 0x0d, 0x04, 0x04, 0x24, 9, 0x09, 'A', '"', 'b', '\n', 0x1b, 0xc3, 0xb6, ' ' };
    const uint8_t cut[] = { 200, 0x09, 'x', 'y' }, shorter[] = { 3, 0x08, 'n', 'o' }, mouse[] = { 3, 0x19, 0xc2, 0x03, 2, 0x08, 'M' };
    add_found(b, device_found(b, 1, -60, headset, sizeof(headset)));
    add_found(b, device_found(b, 1, -50, shorter, sizeof(shorter)));
    add_found(b, device_found(b, 2, -40, cut, sizeof(cut)));
    add_found(b, device_found(b, 3, 127, mouse, sizeof(mouse)));
    b[13] = 0xff; /* says that it is longer than it is */
    add_found(b, 14);
    add_found(b, 5);
    check(nfound == 3 && strcmp(found[0].name, "A'b????") == 0 && strcmp(found[0].kind, "audio") == 0 && found[0].rssi == -50, "name, kind and best signal");
    check(!found[1].name[0] && strcmp(found[2].kind, "input") == 0 && found[2].rssi == -127, "a cut name is none; unknown signal");
    srand(1);
    for (int i = 0; i < 200000; i++) {
        size_t n = (size_t)rand() % 80;
        for (size_t k = 0; k < n; k++) b[k] = (uint8_t)(rand() % 4 ? rand() : rand() % 12);
        uint8_t *exact = malloc(n + 1); /* so that the memory checker sees a read past the end */
        memcpy(exact, b, n);
        add_found(exact, n);
        free(exact);
    }
    int ok = nfound <= MAX_FOUND;
    for (int i = 0; i < nfound; i++) {
        for (const char *p = found[i].name; *p; p++) ok &= *p >= 32 && *p < 127 && *p != '"';
    }
    check(ok, "random messages");

    file("devices/usb1/1-10/1-10:1.0/bluetooth/hci0/rfkill2/type", "bluetooth\n");
    file("devices/usb1/1-10/1-10:1.0/bluetooth/hci0/rfkill2/soft", "1\n");
    file("devices/usb1/1-10/1-10:1.0/bluetooth/hci0/rfkill2/hard", "0\n");
    ln("devices/usb1/1-10/1-10:1.0/bluetooth/hci0", "class/bluetooth/hci0");
    ln("devices/usb1/1-10/1-10:1.0/bluetooth/hci0/rfkill2", "class/rfkill/rfkill2");
    file("devices/serial/bluetooth/hci1/rfkill3/type", "bluetooth\n");
    ln("devices/serial/bluetooth/hci1", "class/bluetooth/hci1");
    char port[32];
    struct block k = { 0 }, k1 = { 0 };
    check(locate("hci0", k.own, sizeof(k.own), port, sizeof(port)) == 0 && strcmp(port, "1-10") == 0, "the USB port");
    for_each("class/rfkill", add_block, &k);
    check(k.soft && !k.hard, "blocked in software");
    check(locate("hci1", k1.own, sizeof(k1.own), port, sizeof(port)) == 0 && !port[0], "not USB");
    for_each("class/rfkill", add_block, &k1);
    check(!k1.soft && !k1.hard, "only its own block counts");
    check(locate("hci2", k1.own, sizeof(k1.own), port, sizeof(port)) != 0, "no such adapter");

    check(!protected_as(0) && protected_as(1), "no keyboard known: may restart, but not stay off");
    file("devices/virtual/input/input7/id/bustype", "0003\n");
    file("devices/virtual/input/input7/capabilities/key", "ffff 0 fffffffffffffffe\n");
    ln("devices/virtual/input/input7", "class/input/input7");
    file("devices/usb1/input8/id/bustype", "0003\n");
    file("devices/usb1/input8/capabilities/key", "70000 0 0\n");
    ln("devices/usb1/input8", "class/input/input8");
    file("devices/usb2/input9/id/bustype", "0005\n");
    file("devices/usb2/input9/capabilities/key", "ffff 0 fffffffffffffffe\n");
    ln("devices/usb2/input9", "class/input/input9");
    check(protected_as(1) != NULL, "virtual and Bluetooth keyboards and mice are no replacement");
    file("devices/serio0/input3/id/bustype", "0011\n");
    file("devices/serio0/input3/capabilities/key", "402000000 3803078f800d001 feffffdfffefffff fffffffffffffffe\n");
    ln("devices/serio0/input3", "class/input/input3");
    check(!protected_as(1), "a built-in keyboard is");
    file("devices/uhid/0005:046D:B342.0002/x", "");
    ln("devices/uhid/0005:046D:B342.0002", "bus/hid/devices/0005:046D:B342.0002");
    check(protected_as(0) && protected_as(1), "a connected Bluetooth keyboard protects the adapter");

    if (ula_sandbox_init_no_new_privs() != 0 || confine(0) != 0) return 2;
    check(open("/etc/passwd", O_RDONLY) < 0, "nothing outside sysfs is readable");
    static const int no[][3] = { { AF_INET, SOCK_DGRAM, 0 }, { AF_UNIX, SOCK_STREAM, 0 }, { AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_CLOEXEC, 0 }, { AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, 0 }, { AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, 3 } };
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) check(socket(no[i][0], no[i][1], no[i][2]) < 0 && errno == EPERM, "only HCI sockets");
    int fd = hci_socket();
    check(fd >= 0 || errno != EPERM, "HCI sockets pass the filter"); /* the kernel may have no Bluetooth */
    check(ioctl(s[0], HCIGETDEVINFO_, b) != 0 && errno != EPERM, "reading the state passes the filter");
    check(ioctl(s[0], HCIDEVDOWN_, 9) != 0 && errno == EPERM && ioctl(s[0], HCIDEVUP_, 9) != 0 && errno == EPERM, "only reset and power may switch");
    check(ioctl(s[0], _IOW('H', 203, int), 9) != 0 && errno == EPERM, "no other ioctl");
    check(setsockopt(s[1], SOL_SOCKET, SO_RCVBUF, &off, sizeof(off)) != 0 && errno == EPERM, "no other socket option");
    check(no_more_sockets() == 0 && hci_socket() < 0 && errno == EPERM && only_scan_results(s[1]) != 0 && errno == EPERM, "no socket and no filter later");
    return bad;
}
