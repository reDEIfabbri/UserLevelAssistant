/* ula-fs-diag without a device: device names, the reader's seccomp filter, and
 * decoding of synthetic, damaged and random headers.
 *   fs_diag                    self-test; exit 0 = as specified
 *   fs_diag --image FILE       report on the first MiB of an image file
 *   fs_diag --mutate N FILE    decode N damaged copies (run with sanitizers) */
#define main ula_fs_diag_main
#include "../../helpers/tier_b/ula-fs-diag.c"
#undef main

static int bad;

static void expect(const char *what, int ok) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}

static void put(uint8_t *p, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static int report(size_t n, int full) {
    /* An exact-size heap copy lets AddressSanitizer see any overread. */
    uint8_t *copy = malloc(n ? n : 1);
    if (!copy) exit(2);
    memcpy(copy, header, n);
    struct image im = { copy, n };
    struct ctx c = { "/dev/loop0", "loop0", full, 0 };
    int rc = report_device(&c, &im);
    free(copy);
    return rc;
}

static size_t load(const char *path) {
    memset(header, 0, sizeof(header));
    FILE *f = fopen(path, "r");
    if (!f) exit(2);
    size_t n = fread(header, 1, sizeof(header), f);
    fclose(f);
    return n;
}

/* Runs one action in a child behind the filter; returns the wait status. */
static int behind_filter(int action) {
    int zero = open("/dev/zero", O_RDWR), other = open("/dev/zero", O_RDONLY), pfd[2];
    if (zero < 0 || other < 0 || pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        if (install_reader_seccomp(zero, pfd[1]) != 0) _exit(9);
        volatile size_t big = (size_t)HEADER_MAX + 1, huge = (size_t)-1; /* meant to be too large */
        ssize_t n = 0;
        switch (action) {
            case 0: n = pread(zero, header, 65536, HEADER_MAX - 65536); (void)!write(pfd[1], header, 1); break;
            case 1: n = pread(zero, header, HEADER_MAX, 0); break;
            case 2: n = pread(zero, header, 1, HEADER_MAX); break;
            case 3: n = pread(zero, header, 65536, HEADER_MAX - 65535); break;
            case 4: n = pread(zero, header, 1, 4LL * HEADER_MAX); break;
            case 5: n = pread(zero, header, 1, 1LL << 32); break;
            case 6: n = pread(zero, header, big, 0); break;
            case 7: n = pread(zero, header, huge, 0); break;
            case 8: n = pread(zero, header, 1, -1); break;
            case 9: n = pread(other, header, 1, 0); break;
            case 10: n = read(zero, header, 1); break;
            case 11: n = lseek(zero, 0, SEEK_SET); break;
            case 12: n = write(zero, header, 1); break;
            case 13: n = pwrite(zero, header, 1, 0); break;
            case 14: n = open("/dev/zero", O_RDONLY); break;
            case 15: n = syscall(SYS_ioctl, zero, 0x1260, 0); break;
            case 16: n = execl("/bin/true", "true", (char *)NULL); break;
        }
        _exit(n >= 0 ? 0 : 1);
    }
    int st = -1;
    (void)waitpid(pid, &st, 0);
    close(zero); close(other); close(pfd[0]); close(pfd[1]);
    return st;
}

static void ext4_header(unsigned int state, unsigned int errors) {
    memset(header, 0, sizeof(header));
    uint8_t *s = header + 1024;
    put(s + 0x04, 1000, 4);
    put(s + 0x0C, 250, 4);
    put(s + 0x18, 2, 4);
    put(s + 0x38, 0xEF53, 2);
    put(s + 0x3A, state, 2);
    put(s + 0x60, 0x40, 4);
    put(s + 0x64, 0x400, 4);
    memcpy(s + 0x78, "a\nWARN b\x1b[1m", 12); /* must not start a line of its own */
    memcpy(s + 0x88, "/srv", 4);
    put(s + 0x194, errors, 4);
    put(s + 0x198, 1700000000, 4);
    put(s + 0x3FC, crc32c(~0U, s, 0x3FC), 4);
}

/* Formats that are easily taken for another one. */
static void bitlocker_to_go(void) {
    memset(header, 0, sizeof(header));
    memcpy(header + 3, "MSWIN4.1", 8);
    memcpy(header + 82, "FAT32   ", 8);
    put(header + 510, 0xAA55, 2);
    memcpy(header + 0x1A8, "\x3b\xd6\x67\x49\x29\x2e\xd8\x4a\x83\x99\xf6\xa3\x39\xe3\xd0\x01", 16);
}
static void zfs_label(void) {
    static const uint8_t list[] = {
        1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
        0, 0, 0, 36, 0, 0, 0, 36, 0, 0, 0, 4, 'n', 'a', 'm', 'e', 0, 0, 0, 9, 0, 0, 0, 1, 0, 0, 0, 4, 't', 'a', 'n', 'k', 0, 0, 0, 0,
    };
    memcpy(header + 16384, list, sizeof(list));
    put(header + 16384 + 15, 32, 1); /* size of the pair: 12 + 4 + 8 + 8 */
    put(header + 131072, 0x00BAB10C, 8);
}
static uint32_t one_magic(size_t off, const char *magic, size_t len) {
    memset(header, 0, sizeof(header));
    memcpy(header + off, magic, len);
    return ula_signatures(header, HEADER_MAX);
}

static void lvm_header(const char *text) {
    memset(header, 0, sizeof(header));
    uint8_t *l = header + 512;
    memcpy(l, "LABELONE", 8);
    put(l + 20, 32, 4);
    memcpy(l + 24, "LVM2 001", 8);
    memcpy(l + 32, "abcdefghijklmnopqrstuvwxyz012345", 32);
    put(l + 64, 64ULL << 20, 8);
    put(l + 72, HEADER_MAX, 8);          /* data area, then end of list */
    put(l + 104, 4096, 8);               /* metadata area, then end */
    put(l + 112, HEADER_MAX - 4096, 8);
    uint8_t *m = header + 4096;
    memcpy(m + 4, " LVM2 x[5A%r0N*>", 16);
    put(m + 32, HEADER_MAX - 4096, 8);
    put(m + 40, 512, 8);
    put(m + 48, strlen(text) + 1, 8);
    memcpy(m + 512, text, strlen(text) + 1);
}

static void test_names(void) {
    static const char *const good[] = {
        "/dev/sda", "/dev/sda2", "/dev/sdab15", "/dev/vda1", "/dev/hdc1", "/dev/nvme0n1", "/dev/nvme0n1p2",
        "/dev/mmcblk0p1", "/dev/loop0", "/dev/loop0p1", "/dev/md0", "/dev/md127p1", "/dev/dm-3",
        "/dev/mapper/vg-root", "/dev/mapper/luks-1a2b", "/dev/mapper/vg--a-lv_b.c",
    };
    static const char *const wrong[] = {
        "", "sda", "/dev/", "/dev/sd", "/dev/sdabc", "/dev/sda12345", "/dev/sda1x", "/dev/sda ", "/dev/nvme0", "/dev/nvme0n",
        "/dev/nvme0n1p", "/dev/mem", "/dev/kmem", "/dev/sg0", "/dev/input/event0", "/dev/tty1", "/dev/../dev/sda",
        "/dev/sda/../mem", "/dev/mapper/", "/dev/mapper/..", "/dev/mapper/../mem", "/dev/mapper/.x", "/dev/mapper/a/b",
        "/dev/mapper/a b", "/dev/dm-", "/dev/md", "/dev/disk/by-uuid/x", "/etc/shadow",
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) expect(good[i], valid_device(good[i]));
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) expect(wrong[i], !valid_device(wrong[i]));
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--image") == 0) return report(load(argv[2]), 1);
    if (argc == 4 && strcmp(argv[1], "--mutate") == 0) {
        size_t n = load(argv[3]);
        uint8_t *orig = malloc(sizeof(header));
        if (!orig) return 2;
        memcpy(orig, header, sizeof(header));
        srand(1);
        for (int r = 0; r < atoi(argv[2]); r++) {
            memcpy(header, orig, sizeof(header));
            /* Mostly where the headers are, some anywhere. */
            for (int k = rand() % 40; k >= 0; k--) {
                size_t span = rand() % 4 ? 8192 : sizeof(header);
                static const size_t from[] = { 0, 0, 16384, 32768, 65536, 131072 };
                size_t off = from[rand() % 6] + (size_t)rand() % span;
                if (off < sizeof(header)) header[off] = rand() % 3 ? (uint8_t)rand() : 0xFF;
            }
            (void)report(rand() % 4 ? n : (size_t)rand() % (n + 1), rand() % 2);
        }
        free(orig);
        return 0;
    }

    test_names();
    expect("crc32c", ~crc32c(~0U, (const uint8_t *)"123456789", 9) == 0xE3069283U);
    if (ula_sandbox_init_no_new_privs() != 0) return 2;
#ifndef __SANITIZE_ADDRESS__ /* its runtime makes system calls of its own */
    for (int i = 0; i <= 16; i++) {
        int st = behind_filter(i);
        char what[64];
        snprintf(what, sizeof(what), "reader filter, action %d (status %#x)", i, (unsigned int)st);
        if (i <= 1) expect(what, WIFEXITED(st) && WEXITSTATUS(st) == 0);
        else expect(what, WIFSIGNALED(st) && WTERMSIG(st) == SIGSYS);
    }
#else
    (void)behind_filter;
#endif

    printf("== clean ext4\n");
    ext4_header(1, 0);
    expect("clean ext4", report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== ext4 with errors\n");
    ext4_header(3, 7);
    expect("ext4 with errors", report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== damaged ext4\n");
    ext4_header(1, 0);
    header[1024 + 0x200] ^= 1;
    expect("damaged ext4", report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== zfs over ext4\n");
    ext4_header(1, 0);
    zfs_label();
    expect("zfs over ext4", ula_signatures(header, HEADER_MAX) == (ULA_SIG_ZFS | ULA_SIG_EXT) && report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== zfs\n");
    memset(header, 0, sizeof(header));
    zfs_label();
    expect("zfs", report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== bitlocker to go\n");
    bitlocker_to_go();
    expect("bitlocker to go", ula_signatures(header, HEADER_MAX) == ULA_SIG_BITLOCKER && report(HEADER_MAX, 1) == ULA_EXIT_OK);
    expect("udf", one_magic(32768 + 2048 + 1, "NSR03", 5) == ULA_SIG_UDF);
    expect("erofs", one_magic(1024, "\xe2\xe1\xf5\xe0", 4) == ULA_SIG_EROFS);
    expect("jfs", one_magic(32768, "JFS1", 4) == ULA_SIG_JFS);
    expect("nilfs2", one_magic(1024, "\2\0\0\0\0\0\x34\x34", 8) == ULA_SIG_NILFS2);
    expect("no signature in few bytes", ula_signatures(header, 0) == 0 && ula_signatures(header, 1031) == 0);
    printf("== lvm\n");
    lvm_header("vg0 {\nid = \"x{y\"\nseqno = 3\nphysical_volumes {\npv0 {\nid = \"q\"\nflags = [\"MISSING\"]\n}\n}\n"
               "logical_volumes {\nroot {\nid = \"r\"\nsegment1 {\ntype = \"striped\"\n}\n}\nhome {\nid = \"h\"\n}\n}\n}\n# end {\n");
    expect("lvm", report(HEADER_MAX, 1) == ULA_EXIT_OK);
    printf("== empty\n");
    memset(header, 0, sizeof(header));
    expect("empty", report(HEADER_MAX, 1) == ULA_EXIT_ERR);
    expect("no bytes", report(0, 1) == ULA_EXIT_ERR);
    printf("== random\n");
    srand(1);
    for (int r = 0; r < 20; r++) {
        for (size_t i = 0; i < sizeof(header); i++) header[i] = (uint8_t)rand();
        (void)report((size_t)rand() % (HEADER_MAX + 1), 1);
    }
    return bad;
}
