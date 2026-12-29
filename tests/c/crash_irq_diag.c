/* ula-crash-irq-diag on made-up data: the crash is found in a kernel log
 * (lines as real records from Debian 13 have them), addresses and the command
 * line stay out, interrupt rates and memory error counters are read correctly.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define main ula_crash_irq_diag_main
#include "../../helpers/tier_b/ula-crash-irq-diag.c"
#undef main

static int bad;
static char out[65536];

static FILE *begin(void) {
    fflush(stdout);
    FILE *saved = stdout;
    stdout = tmpfile();
    return saved;
}
static void end(FILE *saved) {
    rewind(stdout);
    out[fread(out, 1, sizeof(out) - 1, stdout)] = '\0';
    fclose(stdout);
    stdout = saved;
}
static void want(const char *s, int present) {
    if ((strstr(out, s) != NULL) == present) return;
    fprintf(stderr, "FAIL: %s \"%s\" in:\n%s\n", present ? "missing" : "unexpected", s, out);
    bad = 1;
}
static void put(const char *dir, const char *name, const char *text) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}

static const char crash[] =
    "Panic#2 Part1\n"
    "<6>[    0.000000] Command line: root=/dev/vda1 secret_option=hunter2\n"
    "<5>[    0.000000] Kernel command line: root=/dev/vda1 secret_option=hunter2\n"
    "<6>[    0.100000] NMI watchdog: Perf NMI watchdog permanently disabled\n"
    "%s"
    "<4>[  192.200000] ula_oops: loading out-of-tree module taints kernel.\n"
    "<1>[  192.289076] BUG: kernel NULL pointer dereference, address: 0000000000000008\n"
    "<4>[  192.291615] Oops: Oops: 0000 [#1] PREEMPT SMP NOPTI\n"
    "<4>[  192.294000] RIP: 0010:ula_test_fault.constprop.0+0x5/0xff0 [ula_oops]\n"
    "<4>[  192.295000] Code: 48 89 fa 4c 89 df e8 58 <5b> c3\n"
    "<4>[  192.296250] RSP: 0018:ffffd07401553ca8 EFLAGS: 00010246\n"
    "<4>[  192.297000] RAX: ffffffffffffffda RBX: 00007fcc25166740 RCX: 00007fcc251f8247\n"
    "<4>[  192.298000]  <TASK>\n"
    "<4>[  192.299000]  ? guessed_frame+0x1/0x2\n"
    "<4>[  192.299500]  do_one_initcall+0x58/0x310\n"
    "<0>[  192.319350] Kernel panic - not syncing: Fatal exception\n"
    "<0>[  192.320000] Kernel Offset: 0x39600000 from 0xffffffff81000000 (relocation range: 0xffffffff80000000-0xffffffffbfffffff)\n";

int main(int argc, char **argv) {
    static char text[MAX_RECORD];
    static char filler[40000];
    if (argc != 2) return 2;
    for (int i = 0; i < 400; i++) sprintf(filler + strlen(filler), "<6>[    1.%06d] usb 1-1: message %d\n%s", i, i, i == 2 ? "<4>[    1.5] BUG: older trouble\n" : "");
    struct record r = { .id = "dmesg-ramoops-1", .text = text, .size = 1 };
    r.len = (size_t)snprintf(text, sizeof(text), crash, filler);
    for (int tail = 0; tail < 2; tail++) {
        FILE *saved = begin();
        report_record(&r, tail);
        end(saved);
        want("saved=1970-01-01T00:00Z size=1 cause=\"BUG: kernel NULL pointer dereference, address: 0x8\"\n", 1);
        want("\nRIP: 0010:ula_test_fault.constprop.0+0x5/0xff0 [ula_oops]\n", 1);
        want("\ndo_one_initcall+0x58/0x310\nKernel panic - not syncing: Fatal exception\n", 1);
        want("ula_oops: loading", 1);
        want("message 100\n", 0);
        static const char *const gone[] = { "hunter2", "guessed_frame", "Code:", "RAX", "ffffd074", "ffffffff8", "Offset", "TASK" };
        for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); i++) want(gone[i], 0);
    }
    struct record two[] = { { .id = "console-ramoops-0", .saved = 9 }, { .id = "dmesg-ramoops-0", .saved = 5 },
                            { .id = "dmesg-ramoops-1", .saved = 5 }, { .id = "170000/dmesg.txt", .saved = 7 } };
    qsort(two, 4, sizeof(two[0]), by_time);
    if (strcmp(two[0].id, "170000/dmesg.txt") || strcmp(two[1].id, "dmesg-ramoops-1") || strcmp(two[3].id, "console-ramoops-0")) {
        fprintf(stderr, "FAIL: order of records\n");
        bad = 1;
    }
    static const char *const no[] = { "", "/x", "a/", "a//b", "../x", "a/../b", "a/b/c/d", "a b", ".hidden", "a;b" };
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) if (id_ok(no[i])) { fprintf(stderr, "FAIL: id \"%s\" accepted\n", no[i]); bad = 1; }
    if (!id_ok("dmesg-ramoops-0") || !id_ok("1712345678/001/dmesg.txt")) bad = 1;

    char path[512];
    put(argv[1], "a", "           CPU0       CPU1\n  1:          9          0   IO-APIC   1-edge      i8042\n 19:       1000       2000   IO-APIC  19-fasteoi   ehci_hcd:usb1, uhci\n"
                      " 27:          5          5     GICv3  27 Level     arch_timer\nLOC:        100        100   Local timer interrupts\nERR:          0\n");
    put(argv[1], "b", "           CPU0       CPU1\n  1:         10          0   IO-APIC   1-edge      i8042\n 19:       1000      32000   IO-APIC  19-fasteoi   ehci_hcd:usb1, uhci\n"
                      " 27:          5          5     GICv3  27 Level     arch_timer\nMCE:          1          2   Machine check exceptions\nLOC:     900100        100   Local timer interrupts\nERR:          3\n");
    int na, nb, ca, cb;
    snprintf(path, sizeof(path), "%s/a", argv[1]);
    struct irq *a = read_irqs(path, &na, &ca);
    snprintf(path, sizeof(path), "%s/b", argv[1]);
    struct irq *b = read_irqs(path, &nb, &cb);
    if (!a || !b || na != 5 || nb != 6 || cb != 2) return 2;
    rate_irqs(a, na, b, nb, cb, 0.5);
    FILE *saved = begin();
    (void)report_irqs(b, nb, NULL, 0);
    end(saved);
    want("IRQ 19 drv=\"ehci_hcd:usb1, uhci\" chip=IO-APIC total=33000 rate=60000/s busiest_cpu=1(100%) (STORM)\nIRQ 1 drv=\"i8042\"", 1);
    want("IRQ 27 drv=\"arch_timer\" chip=GICv3 total=10 rate=0/s\n", 1);
    want("IRQ_ERR total=3", 1);
    want("LOC", 0);
    saved = begin();
    (void)report_irqs(b, nb, NULL, 1);
    end(saved);
    want("IRQ 19", 1);
    want("IRQ 1 ", 0);

    static const char *const files[][2] = {
        { "mc_name", "ie31200\n" }, { "size_mb", "16384\n" }, { "ce_count", "12\n" }, { "ue_count", "1\n" }, { "seconds_since_reset", "60\n" },
        { "dimm3/dimm_label", "DIMM_B2\n" }, { "dimm3/dimm_location", "channel 1 slot 1 \n" }, { "dimm3/dimm_mem_type", "Unbuffered-DDR4\n" },
        { "dimm3/dimm_edac_mode", "SECDED\n" }, { "dimm3/size", "8192\n" }, { "dimm3/dimm_ce_count", "12\n" }, { "dimm3/dimm_ue_count", "1\n" },
    };
    snprintf(path, sizeof(path), "%s/mc0", argv[1]);
    if (mkdir(path, 0700) != 0) return 2;
    char sub[520];
    snprintf(sub, sizeof(sub), "%s/dimm3", path);
    if (mkdir(sub, 0700) != 0) return 2;
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) put(path, files[i][0], files[i][1]);
    snprintf(path, sizeof(path), "%s/b", argv[1]);
    saved = begin();
    int rc = report_edac(argv[1], path);
    end(saved);
    bad |= rc != ULA_EXIT_OK;
    want("MCE exceptions=3", 1);
    want("EDAC_mc0 controller=\"ie31200\" size_mb=16384 ce=12 ue=1 counted_for=60s\n", 1);
    want("EDAC_DIMM mc0/dimm3 label=\"DIMM_B2\" location=\"channel 1 slot 1\" size_mb=8192 type=Unbuffered-DDR4 ecc=\"SECDED\" ce=12 ue=1\n", 1);
    want("Replace the module", 1);

    /* Damaged logs, each in a buffer of its exact size (for ASan). */
    srand(1);
    size_t full = r.len;
    saved = begin();
    for (int i = 0; i < 3000; i++) {
        size_t from = full - (size_t)rand() % 1500 - 1, cut = (size_t)rand() % (full - from + 1);
        char *c = malloc(cut ? cut : 1);
        memcpy(c, text + from, cut);
        for (int k = rand() % 8; cut && k > 0; k--) c[(size_t)rand() % cut] = (char)rand();
        struct record d = { .id = "x", .text = c, .len = cut };
        report_record(&d, i & 1);
        free(c);
        if (i % 200 == 0) rewind(stdout);
    }
    end(saved);

    /* The shared filter: reading works, writing and deleting do not. */
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_files_read_only() != 0) return 2;
    int fd = open(path, O_RDONLY);
    if (fd < 0 || open(path, O_WRONLY) >= 0 || open(path, O_RDWR | O_CREAT, 0600) >= 0 || unlink(path) == 0 ||
        rename(path, sub) == 0 || truncate(path, 0) == 0) {
        fprintf(stderr, "FAIL: ula_sandbox_files_read_only\n");
        bad = 1;
    }
    return bad;
}
