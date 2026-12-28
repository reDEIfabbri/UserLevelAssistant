/* ula-smart-diag without a disk: decoding of synthetic answers (healthy,
 * failing and random ones) and the command child's seccomp filter.
 * Prints the reports for the shell test to check. Exit 0 = as specified. */
#define main ula_smart_diag_main
#include "../../helpers/tier_b/ula-smart-diag.c"
#undef main

static struct answers s;
static int bad;

static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}

static void put(uint8_t *p, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void seal(uint8_t *sector) {
    uint8_t sum = 0;
    for (int i = 0; i < 511; i++) sum = (uint8_t)(sum + sector[i]);
    sector[511] = (uint8_t)-sum;
}

static void attr(int slot, int id, int flags, int value, uint64_t raw, int threshold) {
    uint8_t *v = s.a[Q_VALUES].data + 2 + 12 * slot, *t = s.a[Q_THRESHOLDS].data + 2 + 12 * slot;
    v[0] = t[0] = (uint8_t)id;
    v[1] = (uint8_t)flags;
    v[3] = v[4] = (uint8_t)value;
    put(v + 5, raw, 6);
    t[1] = (uint8_t)threshold;
}

static void sata_disk(int verdict_mid, int verdict_high, int realloc_value) {
    memset(&s, 0, sizeof(s));
    for (int i = 0; i < Q_COUNT; i++) s.have[i] = 1;
    uint8_t *id = s.a[Q_IDENTIFY].data;
    const char serial[] = "ESIRLAES-CERTE1T    ", model[] = "gIonero;eA LL\n1 2 3 4 5 6 7 8 9 0 1 2 3 ";
    memcpy(id + 20, serial, 20);
    memcpy(id + 54, model, 40);
    put(id + 164, 1, 2);
    put(id + 170, 1, 2);
    uint8_t *se = s.a[Q_STATUS].sense;
    s.a[Q_STATUS].status = 2;
    se[0] = 0x72; se[7] = 14; se[8] = 0x09; se[9] = 0x0C;
    se[17] = (uint8_t)verdict_mid;
    se[19] = (uint8_t)verdict_high;
    attr(0, 5, 0x33, realloc_value, 24, 36);
    attr(1, 197, 0x12, 100, 8, 0);
    attr(2, 194, 0x22, 62, 0x002D00100026, 0);
    attr(3, 9, 0x32, 80, 0xABCD00003782, 0);
    seal(s.a[Q_VALUES].data);
    seal(s.a[Q_THRESHOLDS].data);
    uint8_t *log = s.a[Q_ERRORS].data;
    log[1] = 1;
    put(log + 452, 3, 2);
    uint8_t *e = log + 2 + 60;
    e[1] = 0x40; e[3] = 0x10; e[4] = 0x20; e[5] = 0x30; e[6] = 0xE1; e[7] = 0x51;
    put(e + 28, 14000, 2);
    seal(log);
}

/* Runs one action in a child behind the filter; returns the wait status. */
static int behind_filter(int action) {
    int zero = open("/dev/zero", O_RDONLY), pfd[2];
    if (zero < 0 || pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        static char b[8];
        if (install_child_seccomp(zero, pfd[1], SG_IO) != 0) _exit(9);
        switch (action) {
            case 0: (void)ioctl(zero, SG_IO, NULL); (void)!write(pfd[1], b, 1); break;
            case 1: (void)!read(zero, b, 1); break;
            case 2: (void)!pread(zero, b, 1, 0); break;
            case 3: (void)ioctl(zero, NVME_IOCTL_ADMIN_CMD, NULL); break;
            case 4: (void)!write(zero, b, 1); break;
            case 5: (void)open("/dev/zero", O_RDONLY); break;
            case 6: (void)ioctl(pfd[1], SG_IO, NULL); break;
            case 7: (void)execl("/bin/true", "true", (char *)NULL); break;
        }
        _exit(0);
    }
    int st = -1;
    (void)waitpid(pid, &st, 0);
    close(zero); close(pfd[0]); close(pfd[1]);
    return st;
}

int main(int argc, char **argv) {
    const struct wants all = { 1, 1, 1 };
    int nvme;
    static const char *const good[] = { "/dev/sda", "/dev/sdab", "/dev/hdc", "/dev/nvme0", "/dev/nvme10n1" };
    static const char *const wrong[] = {
        "sda", "/dev/sd", "/dev/sda1", "/dev/sdabc", "/dev/hdaa", "/dev/nvme", "/dev/nvme0n", "/dev/nvme0n1p2",
        "/dev/nvme0n1/../sda", "/dev/../dev/sda", "/dev/sda ", "/dev/vda", "/dev/mem", "/dev/sg0", "/dev/dm-0", "",
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) expect(good[i], disk_name(good[i], &nvme) != NULL);
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) expect(wrong[i], disk_name(wrong[i], &nvme) == NULL);

    if (ula_sandbox_init_no_new_privs() != 0) return 2;
#ifndef __SANITIZE_ADDRESS__ /* its runtime makes system calls of its own */
    int st = behind_filter(0);
    expect("filter: SG_IO and pipe write allowed", WIFEXITED(st) && WEXITSTATUS(st) == 0);
    for (int i = 1; i <= 7; i++) {
        st = behind_filter(i);
        expect("filter: forbidden call not killed", WIFSIGNALED(st) && WTERMSIG(st) == SIGSYS);
    }
#else
    (void)behind_filter;
#endif

    printf("== healthy sata\n");
    sata_disk(0x4F, 0xC2, 100);
    expect("healthy sata", report_ata("/dev/sda", &all, &s) == ULA_EXIT_OK);
    printf("== failing sata (verdict)\n");
    sata_disk(0xF4, 0x2C, 100);
    expect("failing sata", report_ata("/dev/sda", &all, &s) == ULA_EXIT_ERR);
    printf("== failing sata (threshold, no verdict)\n");
    sata_disk(0, 0, 20);
    expect("threshold", report_ata("/dev/sda", &all, &s) == ULA_EXIT_ERR);
    printf("== corrupt sata\n");
    sata_disk(0, 0, 100);
    s.a[Q_VALUES].data[511] ^= 1;
    expect("corrupt is not a pass", report_ata("/dev/sda", &all, &s) == ULA_EXIT_ERR);
    printf("== nvme\n");
    memset(&s, 0, sizeof(s));
    s.have[Q_IDENTIFY] = s.have[Q_VALUES] = s.have[Q_ERRORS] = 1;
    memcpy(s.a[Q_IDENTIFY].data + 4, "SECRET-SERIAL1      ", 20);
    memcpy(s.a[Q_IDENTIFY].data + 24, "Disk 2000                               ", 40);
    uint8_t *d = s.a[Q_VALUES].data;
    d[0] = 0x05; d[3] = 3; d[4] = 10; d[5] = 104;
    put(d + 1, 318, 2);
    put(d + 160, 7, 8);
    put(d + 48, 1, 16 / 2);
    d[48 + 8] = 1; /* above 64 bit: saturates */
    uint8_t *e = s.a[Q_ERRORS].data;
    put(e, 9, 8); put(e + 12, 0x0281 << 1, 2); put(e + 16, 123456, 8); put(e + 24, 1, 4);
    expect("failing nvme", report_nvme("/dev/nvme0", &all, &s) == ULA_EXIT_ERR);

    /* Random answers: no crash (run with sanitizers), printable output only. */
    printf("== random\n");
    srand(1);
    int rounds = argc > 1 ? atoi(argv[1]) : 200;
    for (int r = 0; r < rounds; r++) {
        uint8_t *p = (uint8_t *)&s;
        for (size_t i = 0; i < sizeof(s); i++) p[i] = (uint8_t)rand();
        for (int q = 0; q < Q_COUNT; q++) {
            s.have[q] = rand() % 8 != 0;
            s.a[q].err = rand() % 8 == 0 ? EIO : 0;
            s.a[q].status = rand() % 8 == 0;
        }
        s.a[Q_IDENTIFY].data[164] |= 1;
        s.a[Q_IDENTIFY].data[170] |= 1;
        seal(s.a[Q_VALUES].data); seal(s.a[Q_THRESHOLDS].data); seal(s.a[Q_ERRORS].data);
        (void)report_ata("/dev/sda", &all, &s);
        (void)report_nvme("/dev/nvme0", &all, &s);
    }
    return bad;
}
