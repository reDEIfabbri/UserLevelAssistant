/* ula-dmi-acpi on made-up firmware tables: values are read correctly, serial
 * numbers never reach the output, damaged tables do no harm. Exit 0 = as
 * specified. */
#define main ula_dmi_acpi_main
#include "../../helpers/tier_b/ula-dmi-acpi.c"
#undef main

static int bad;
static char out[65536];

static void begin(FILE **saved) {
    fflush(stdout);
    *saved = stdout;
    stdout = tmpfile();
}
static void end(FILE *saved) {
    rewind(stdout);
    size_t n = fread(out, 1, sizeof(out) - 1, stdout);
    out[n] = '\0';
    fclose(stdout);
    stdout = saved;
}
static void want(const char *s, int present) {
    if ((strstr(out, s) != NULL) == present) return;
    fprintf(stderr, "FAIL: %s \"%s\" in:\n%s\n", present ? "missing" : "unexpected", s, out);
    bad = 1;
}

static size_t rec(uint8_t *t, size_t pos, unsigned type, const uint8_t *body, unsigned len, const char *strings, size_t slen) {
    t[pos] = (uint8_t)type;
    t[pos + 1] = (uint8_t)(len + 4);
    t[pos + 2] = t[pos + 3] = 0;
    memcpy(t + pos + 4, body, len);
    memcpy(t + pos + 4 + len, strings, slen); /* includes its final NUL */
    t[pos + 4 + len + slen] = 0;
    return pos + 4 + len + slen + 1;
}
#define STR(s) s, sizeof(s)

int main(void) {
    FILE *saved;
    uint8_t t[2048] = { 0 };
    size_t n = 0;
    uint8_t bios[20] = { 1, 2, 0, 0, 3 };
    bios[0x13 - 4] = 8;
    bios[0x14 - 4] = 2;
    bios[0x15 - 4] = 10;
    n = rec(t, n, 0, bios, 20, STR("ACME\0F7 \"x\"\0" "08/13/2013"));
    uint8_t sys[23] = { 1, 2, 3, 4 };
    sys[0x1A - 4] = 5;
    n = rec(t, n, 1, sys, 23, STR("ACME\0Box 3\0v1 PF1234XY\0PF1234XY\0None"));
    uint8_t board[5] = { 1, 2, 3, 4, 5 };
    n = rec(t, n, 2, board, 5, STR("ACME\0P8Z77-V\0Rev 1\0BSN-99887\0TAG-5512"));
    uint8_t arr[11] = { 3, 3, 3, 0, 0, 0, 2, 0xFE, 0xFF, 4, 0 }; /* 32 GB */
    n = rec(t, n, 16, arr, 11, STR(""));
    uint8_t dimm[36] = { 0 };
    dimm[0x0D - 4] = 0x20; /* 8192 MB */
    dimm[0x10 - 4] = 1;
    dimm[0x11 - 4] = 2;
    dimm[0x12 - 4] = 0x1A;
    dimm[0x15 - 4] = 3200 & 255;
    dimm[0x16 - 4] = 3200 >> 8;
    dimm[0x17 - 4] = 3;
    dimm[0x18 - 4] = 4;
    dimm[0x1A - 4] = 5;
    dimm[0x20 - 4] = 2133 & 255;
    dimm[0x21 - 4] = 2133 >> 8;
    n = rec(t, n, 17, dimm, 36, STR("DIMM_A1\0BANK 0\0Kingston\0" "7A3B11C2\0KHX3200"));
    dimm[0x0C - 4] = 0xFF;
    dimm[0x0D - 4] = 0x7F;
    dimm[0x1D - 4] = 0x80; /* extended size 32768 MB */
    n = rec(t, n, 17, dimm, 36, STR("DIMM_A2\0BANK 1\0Kingston\0" "7A3B11C3\0KHX3200"));
    dimm[0x0C - 4] = dimm[0x0D - 4] = 0;
    n = rec(t, n, 17, dimm, 36, STR("DIMM_B1\0BANK 2\0-\0-\0-"));
    size_t len = rec(t, n, 127, bios, 0, STR(""));

    begin(&saved);
    int rc = report_dmi(t, len, DMI_MEMORY | DMI_BIOS | DMI_BOARD);
    end(saved);
    bad |= rc != ULA_EXIT_OK;
    want("BIOS vendor=\"ACME\" version=\"F7 _x_\" date=\"08/13/2013\" release=2.10 uefi=yes", 1);
    want("product=\"Box 3\" version=\"" REDACTED "\"", 1); /* the serial number repeated in another field */
    want("BOARD vendor=\"ACME\" product=\"P8Z77-V\" version=\"Rev 1\"", 1);
    want("MEMORY slots=4 max=32GB ecc=none", 1);
    want("slot=\"DIMM_A1\" bank=\"BANK 0\" size=8GB type=DDR4 speed=3200MT/s runs_at=2133MT/s vendor=\"Kingston\" part=\"KHX3200\"", 1);
    want("slot=\"DIMM_A2\" bank=\"BANK 1\" size=32GB", 1);
    want("slot=\"DIMM_B1\" bank=\"BANK 2\" empty", 1);
    want("below its rated speed", 1);
    static const char *const secret[] = { "PF1234XY", "BSN-99887", "TAG-5512", "7A3B11C2", "7A3B11C3" };
    for (size_t i = 0; i < 5; i++) want(secret[i], 0);

    /* ACPI: checksum, and FACP fields at their offsets. */
    uint8_t f[244] = "FACP";
    f[4] = 244;
    f[8] = 5;
    memcpy(f + 10, "ACMEINBOARD_01", 14);
    f[45] = 2;
    f[46] = 9;
    f[109] = 0x12;
    f[114] = 0x20;
    for (int i = 0; i < 244; i++) if (i != 9) f[9] = (uint8_t)(f[9] - f[i]);
    begin(&saved);
    rc = report_table("FACP", f, 244);
    end(saved);
    bad |= rc != ULA_EXIT_OK;
    want("checksum=ok", 1);
    want("FACP profile=mobile sci_irq=9 hardware_reduced=no low_power_s0=yes i8042=yes aspm=forbidden-by-firmware", 1);
    f[100] ^= 1;
    begin(&saved);
    (void)report_table("FACP", f, 244);
    end(saved);
    want("checksum=BAD", 1);

    struct gpe g[] = { { "gpe_all", "-", 999999, 50000 }, { "gpe03", "enabled", 12, 0 }, { "gpe17", "enabled", 984210, 48000 }, { "gpe01", "invalid", 0, 0 } };
    begin(&saved);
    (void)report_gpes(g, 4, 0);
    end(saved);
    want("ACPI_GPE gpe17=984210_irq rate=48000/s state=enabled (STORM)\nACPI_GPE gpe03=12_irq", 1);
    want("gpe_all", 0);
    want("gpe01", 0);

    static const struct { const char *in, *out; } words[] = {
        { "Windows Boot Manager", "Windows Boot Manager" }, { "ubuntu 24.04", "ubuntu 24.04" },
        { "UEFI: Samsung SSD 980, S649NX0R123456", "UEFI: Samsung SSD 980, " REDACTED },
        { "PXE IPv4 (MAC:001122334455)", "PXE IPv4 (" REDACTED ")" }, { "Net AA:BB:CC:DD:EE:FF", "Net " REDACTED },
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        char r[200];
        redact_words(words[i].in, r, sizeof(r));
        if (strcmp(r, words[i].out) == 0) continue;
        fprintf(stderr, "FAIL: \"%s\" became \"%s\"\n", words[i].in, r);
        bad = 1;
    }
    static const uint8_t entry[] = { 1, 0, 0, 0, 24, 0, 'd', 0, 'e', 0, 'b', 0, 0, 0, 4, 1, 4, 0, 4, 4, 16, 0,
                                     '\\', 0, 'E', 0, '\\', 0, 'g', 0, 0, 0, 0, 0, 0x7F, 0xFF, 4, 0, 's', 'e', 'c', 'r', 'e', 't' };
    begin(&saved);
    boot_entry("Boot0001", entry, sizeof(entry));
    end(saved);
    want("EFI_BOOT Boot0001 active=yes kind=disk title=\"deb\" file=\"\\E\\g\"\n", 1);
    if (!table_name_ok("SSDT12") || !table_name_ok("FACP") || table_name_ok("facp") || table_name_ok("FAC") || table_name_ok("SSDTX") ||
        !table_secret("MSDM") || !table_secret("SLIC1") || table_secret("FACP")) bad = 1;

    /* Damaged copies, each in a buffer of its exact size (for ASan). */
    srand(1);
    begin(&saved);
    for (int i = 0; i < 20000; i++) {
        const uint8_t *src = i % 3 == 0 ? t : i % 3 == 1 ? f : entry;
        size_t full = i % 3 == 0 ? len : i % 3 == 1 ? 244 : sizeof(entry), cut = (size_t)rand() % (full + 1);
        uint8_t *c = malloc(cut ? cut : 1);
        memcpy(c, src, cut);
        for (int k = rand() % 8; cut && k > 0; k--) c[(size_t)rand() % cut] = (uint8_t)rand();
        static const char *const names[] = { "FACP", "APIC", "MCFG", "HPET" };
        if (i % 3 == 0) (void)report_dmi(c, cut, 7);
        else if (i % 3 == 1) (void)report_table(names[rand() % 4], c, cut);
        else boot_entry("Boot0001", c, cut);
        free(c);
        if (i % 500 == 0) rewind(stdout);
    }
    end(saved);
    return bad;
}
