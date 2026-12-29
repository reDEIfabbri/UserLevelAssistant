/* ula-dmi-acpi: mainboard, BIOS and memory modules (SMBIOS), ACPI tables,
 * ACPI interrupt storms and UEFI boot entries. Read-only.
 *
 * Only the SMBIOS and ACPI tables are root-only (0400). For them the helper
 * raises CAP_DAC_READ_SEARCH after Landlock has left nothing but the two table
 * directories readable, copies the tables into memory, and gives the capability
 * up for good before it looks at a single byte. The other modes never have it.
 *
 * Serial numbers, UUIDs, asset tags and the Windows licence key (table MSDM)
 * are not printed. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define DMI_DIR "/sys/firmware/dmi/tables"
#define ACPI_DIR "/sys/firmware/acpi/tables"
#define GPE_DIR "/sys/firmware/acpi/interrupts"
#define EFI_DIR "/sys/firmware/efi/efivars"
#define EFI_GLOBAL "-8be4df61-93ca-11d2-aa0d-00e098032b8c"
#define REDACTED "[REDACTED_HW_ID]"
#define MAX_TABLE (4U << 20)
#define MAX_TABLES 128
#define STORM_PER_SEC 1000

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-dmi-acpi --dmi [--memory|--bios|--board] | --acpi-tables [--list | --summary <TABLE>] | "
                    "--gpe [--storms] | --efi-vars [--boot-order]\n");
}

static unsigned rd16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }

/* Firmware text ends up in the prompt: printable ASCII without quotes. */
static void clean(const void *in, size_t n, char *out, size_t sz) {
    const uint8_t *p = in;
    size_t k = 0;
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\0')) n--;
    for (size_t i = 0; i < n && k + 1 < sz; i++) {
        if (p[i] == ' ' && k == 0) continue;
        out[k++] = p[i] < 32 || p[i] > 126 ? '?' : strchr("\"`<>{}[]", p[i]) ? '_' : (char)p[i];
    }
    out[k] = '\0';
}

/* ---- SMBIOS --------------------------------------------------------------- */

struct dmi_rec {
    const uint8_t *p, *str, *end; /* formatted part; its strings; end of the table */
    unsigned type, len;
};

static char ids[64][72]; /* serial numbers and asset tags of this machine */
static int n_ids;

/* Advances *pos; returns 0 at the end or at the first malformed record. */
static int dmi_next(const uint8_t *t, size_t n, size_t *pos, struct dmi_rec *r) {
    if (*pos > n || n - *pos < 4) return 0;
    const uint8_t *p = t + *pos;
    if (p[1] < 4 || p[1] > n - *pos || p[0] == 127) return 0;
    *r = (struct dmi_rec){ p, p + p[1], t + n, p[0], p[1] };
    size_t i = *pos + p[1];
    while (i + 1 < n && (t[i] || t[i + 1])) i++;
    *pos = i + 2;
    return 1;
}

static void dmi_raw_string(const struct dmi_rec *r, unsigned off, char *out, size_t sz) {
    out[0] = '\0';
    unsigned idx = off < r->len ? r->p[off] : 0;
    const uint8_t *s = r->str;
    while (idx && s < r->end && *s) {
        size_t n = strnlen((const char *)s, (size_t)(r->end - s));
        if (--idx == 0) {
            clean(s, n, out, sz);
            return;
        }
        if (n == (size_t)(r->end - s)) return;
        s += n + 1;
    }
}

/* Some vendors repeat the serial number in another field. */
static const char *dmi_string(const struct dmi_rec *r, unsigned off, char out[72]) {
    dmi_raw_string(r, off, out, 72);
    for (int i = 0; i < n_ids; i++) {
        if (strcasestr(out, ids[i])) return REDACTED;
    }
    return out[0] ? out : "-";
}

static void collect_ids(const uint8_t *t, size_t n) {
    static const struct { uint8_t type, off; } where[] = {
        { 1, 0x07 }, { 2, 0x07 }, { 2, 0x08 }, { 3, 0x07 }, { 3, 0x08 }, { 4, 0x20 }, { 4, 0x21 }, { 17, 0x18 }, { 17, 0x19 },
    };
    struct dmi_rec r;
    n_ids = 0;
    for (size_t pos = 0; dmi_next(t, n, &pos, &r);) {
        for (size_t i = 0; i < sizeof(where) / sizeof(where[0]) && n_ids < 64; i++) {
            if (r.type != where[i].type) continue;
            dmi_raw_string(&r, where[i].off, ids[n_ids], sizeof(ids[0]));
            /* "Not Specified", "None" and the like identify nothing. */
            if (strlen(ids[n_ids]) >= 5 && strpbrk(ids[n_ids], "0123456789")) n_ids++;
        }
    }
}

static const char *memory_type(unsigned t) {
    static const char *const names[] = {
        [0x07] = "RAM", [0x0F] = "SDRAM", [0x12] = "DDR", [0x13] = "DDR2", [0x14] = "DDR2-FB-DIMM", [0x18] = "DDR3", [0x1A] = "DDR4",
        [0x1B] = "LPDDR", [0x1C] = "LPDDR2", [0x1D] = "LPDDR3", [0x1E] = "LPDDR4", [0x20] = "HBM", [0x21] = "HBM2",
        [0x22] = "DDR5", [0x23] = "LPDDR5",
    };
    return t < sizeof(names) / sizeof(names[0]) && names[t] ? names[t] : "unknown";
}

static void memory_module(const struct dmi_rec *r, int *slow) {
    char a[72], b[72], c[72], d[72], size[32], speed[64];
    unsigned s = r->len >= 0x0E ? rd16(r->p + 0x0C) : 0xFFFF;
    if (s == 0) {
        printf("DIMM slot=\"%s\" bank=\"%s\" empty\n", dmi_string(r, 0x10, a), dmi_string(r, 0x11, b));
        return;
    }
    uint64_t mb = s == 0x7FFF && r->len >= 0x20 ? (rd32(r->p + 0x1C) & 0x7FFFFFFF) : s & 0x8000 ? (s & 0x7FFF) / 1024 : s;
    if (s == 0xFFFF) snprintf(size, sizeof(size), "unknown");
    else if (mb >= 1024 && mb % 1024 == 0) snprintf(size, sizeof(size), "%lluGB", (unsigned long long)(mb / 1024));
    else snprintf(size, sizeof(size), "%lluMB", (unsigned long long)mb);
    unsigned rated = r->len >= 0x17 ? rd16(r->p + 0x15) : 0, runs = r->len >= 0x22 ? rd16(r->p + 0x20) : 0;
    if (rated == 0xFFFF) rated = 0;
    if (runs == 0xFFFF) runs = 0;
    snprintf(speed, sizeof(speed), rated ? "%uMT/s" : "unknown", rated);
    if (runs) snprintf(speed + strlen(speed), sizeof(speed) - strlen(speed), " runs_at=%uMT/s", runs);
    *slow |= runs && rated && runs < rated;
    printf("DIMM slot=\"%s\" bank=\"%s\" size=%s type=%s speed=%s vendor=\"%s\" part=\"%s\"\n", dmi_string(r, 0x10, a),
           dmi_string(r, 0x11, b), size, memory_type(r->len > 0x12 ? r->p[0x12] : 0), speed, dmi_string(r, 0x17, c),
           dmi_string(r, 0x1A, d));
}

enum { DMI_MEMORY = 1, DMI_BIOS = 2, DMI_BOARD = 4 };

static int report_dmi(const uint8_t *t, size_t n, unsigned what) {
    struct dmi_rec r;
    char a[72], b[72], c[72], d[72];
    int lines = 0, slow = 0, modules = 0;
    collect_ids(t, n);
    for (size_t pos = 0; dmi_next(t, n, &pos, &r) && lines < 100;) {
        if (r.type == 0 && (what & DMI_BIOS)) {
            printf("BIOS vendor=\"%s\" version=\"%s\" date=\"%s\"", dmi_string(&r, 4, a), dmi_string(&r, 5, b), dmi_string(&r, 8, c));
            if (r.len > 0x15 && r.p[0x14] != 0xFF) printf(" release=%u.%u", r.p[0x14], r.p[0x15]);
            if (r.len > 0x13) printf(" uefi=%s", r.p[0x13] & 8 ? "yes" : "no");
            putchar('\n');
        } else if (r.type == 1 && (what & DMI_BOARD)) {
            printf("SYSTEM vendor=\"%s\" product=\"%s\" version=\"%s\" family=\"%s\" serial=%s uuid=%s\n", dmi_string(&r, 4, a),
                   dmi_string(&r, 5, b), dmi_string(&r, 6, c), dmi_string(&r, 0x1A, d), REDACTED, REDACTED);
        } else if (r.type == 2 && (what & DMI_BOARD)) {
            printf("BOARD vendor=\"%s\" product=\"%s\" version=\"%s\" serial=%s\n", dmi_string(&r, 4, a), dmi_string(&r, 5, b),
                   dmi_string(&r, 6, c), REDACTED);
        } else if (r.type == 16 && (what & DMI_MEMORY) && r.len >= 0x0F && r.p[5] == 3 /* system memory */) {
            uint64_t kb = rd32(r.p + 7);
            if (kb == 0x80000000U) kb = r.len >= 0x17 ? rd64(r.p + 0x0F) / 1024 : 0;
            printf("MEMORY slots=%u max=%lluGB ecc=%s\n", rd16(r.p + 0x0D), (unsigned long long)(kb >> 20),
                   r.p[6] == 3 ? "none" : r.p[6] >= 4 && r.p[6] <= 7 ? "yes" : "unknown");
        } else if (r.type == 17 && (what & DMI_MEMORY)) {
            memory_module(&r, &slow);
            modules++;
        } else {
            continue;
        }
        lines++;
    }
    if (!lines) {
        printf("DMI none (the firmware does not describe this)\n");
        return ULA_EXIT_ERR;
    }
    if (slow) printf("NOTE memory runs below its rated speed: often the XMP/EXPO profile is off in the BIOS, or the CPU or board allows no more\n");
    if (modules) printf("NOTE slot data comes from the BIOS and can be wrong on old boards\n");
    return ULA_EXIT_OK;
}

/* ---- ACPI tables ---------------------------------------------------------- */

/* As sysfs names them: the signature, and a number if there are several. */
static int table_name_ok(const char *s) {
    size_t n = strlen(s);
    if (n < 4 || n > 7) return 0;
    for (size_t i = 0; i < n; i++) {
        if (!(i < 4 ? (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' : s[i] >= '0' && s[i] <= '9')) return 0;
    }
    return 1;
}

/* Licence data: the Windows product key and its marker. */
static int table_secret(const char *s) {
    return strncmp(s, "MSDM", 4) == 0 || strncmp(s, "SLIC", 4) == 0;
}

static void table_header(const char *name, const uint8_t *t, size_t n, size_t size) {
    char oem[8], oemt[12];
    printf("ACPI_TABLE %s size=%zu", name, size);
    if (strncmp(name, "FACS", 4) != 0 && n >= 36) {
        clean(t + 10, 6, oem, sizeof(oem));
        clean(t + 16, 8, oemt, sizeof(oemt));
        printf(" revision=%u oem=\"%s\" oem_table=\"%s\" oem_revision=0x%x", t[8], oem, oemt, rd32(t + 24));
    }
}

static int report_table(const char *name, const uint8_t *t, size_t n) {
    table_header(name, t, n, n);
    if (strncmp(name, "FACS", 4) == 0) { /* no standard header, no checksum */
        putchar('\n');
        return ULA_EXIT_OK;
    }
    if (n < 36 || rd32(t + 4) != n) {
        printf(" checksum=unknown\nNOTE the table is shorter or longer than its header says\n");
        return ULA_EXIT_ERR;
    }
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++) sum = (uint8_t)(sum + t[i]);
    printf(" checksum=%s\n", sum ? "BAD" : "ok");
    if (strcmp(name, "FACP") == 0 && n >= 116) {
        static const char *const profile[] = { "unspecified", "desktop", "mobile", "workstation", "enterprise-server",
                                               "soho-server", "appliance-pc", "performance-server", "tablet" };
        uint32_t flags = rd32(t + 112);
        unsigned arch = rd16(t + 109);
        printf("FACP profile=%s sci_irq=%u hardware_reduced=%s low_power_s0=%s i8042=%s aspm=%s\n",
               t[45] < 9 ? profile[t[45]] : "unknown", rd16(t + 46), flags >> 20 & 1 ? "yes" : "no", flags >> 21 & 1 ? "yes" : "no",
               arch & 2 ? "yes" : "no", arch & 16 ? "forbidden-by-firmware" : "allowed");
    } else if (strcmp(name, "MCFG") == 0) {
        for (size_t i = 44; i + 16 <= n && i < 44 + 16 * 16; i += 16) {
            printf("MCFG segment=%u buses=%02x-%02x base=0x%llx\n", rd16(t + i + 8), t[i + 10], t[i + 11], (unsigned long long)rd64(t + i));
        }
    } else if (strcmp(name, "HPET") == 0 && n >= 56) {
        printf("HPET base=0x%llx min_tick=%u timers=%u\n", (unsigned long long)rd64(t + 44), rd16(t + 53), (rd32(t + 36) >> 8 & 31) + 1);
    } else if (strcmp(name, "APIC") == 0) {
        unsigned on = 0, off = 0, io = 0;
        for (size_t i = 44; i + 2 <= n && t[i + 1] >= 2 && t[i + 1] <= n - i; i += t[i + 1]) {
            if ((t[i] == 0 && t[i + 1] >= 8) || (t[i] == 9 && t[i + 1] >= 16)) {
                if (t[i + (t[i] ? 8 : 4)] & 1) on++;
                else off++;
            } else if (t[i] == 1) {
                io++;
            }
        }
        printf("APIC cpus_enabled=%u cpus_disabled=%u io_apics=%u\n", on, off, io);
    }
    return ULA_EXIT_OK;
}

/* ---- ACPI interrupts -------------------------------------------------------- */

struct gpe {
    char name[24], state[24];
    unsigned long long count, rate;
};

static int read_gpes(struct gpe *g, int max) {
    DIR *d = opendir(GPE_DIR);
    if (!d) return -1;
    int n = 0;
    for (struct dirent *e; n < max && (e = readdir(d)) != NULL;) {
        char buf[96];
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(g[0].name)) continue;
        int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_CLOEXEC);
        ssize_t r = fd < 0 ? -1 : read(fd, buf, sizeof(buf) - 1);
        if (fd >= 0) close(fd);
        if (r <= 0) continue;
        buf[r] = '\0';
        char *rest;
        clean(e->d_name, strlen(e->d_name), g[n].name, sizeof(g[n].name));
        g[n].count = strtoull(buf, &rest, 10);
        char *state = strstr(rest, "disabled") ? "disabled" : strstr(rest, "enabled") ? "enabled" : strstr(rest, "invalid") ? "invalid" : "-";
        snprintf(g[n].state, sizeof(g[n].state), "%s%s", state, strstr(rest, "unmasked") || !strstr(rest, "masked") ? "" : ",masked");
        n++;
    }
    closedir(d);
    return n;
}

static int by_rate(const void *a, const void *b) {
    const struct gpe *x = a, *y = b;
    if (x->rate != y->rate) return x->rate < y->rate ? 1 : -1;
    return x->count != y->count ? (x->count < y->count ? 1 : -1) : strcmp(x->name, y->name);
}

static int report_gpes(struct gpe *g, int n, int storms_only) {
    int shown = 0, storm = 0;
    qsort(g, (size_t)n, sizeof(*g), by_rate);
    for (int i = 0; i < n; i++) {
        /* Totals over other lines; a storm shows in the line itself. */
        if (strcmp(g[i].name, "gpe_all") == 0 || strcmp(g[i].name, "sci") == 0) continue;
        int is_storm = g[i].rate >= STORM_PER_SEC;
        if (!g[i].count || (storms_only && !is_storm) || shown >= 40) continue;
        printf("ACPI_GPE %s=%llu_irq rate=%llu/s state=%s%s\n", g[i].name, g[i].count, g[i].rate, g[i].state, is_storm ? " (STORM)" : "");
        shown++;
        storm |= is_storm;
    }
    if (!shown) printf("ACPI_GPE none%s\n", storms_only ? " (no interrupt storm in the last second)" : "");
    if (storm) printf("NOTE a storm keeps a CPU core busy (kworker/kacpid). A BIOS update can fix it; the kernel parameter acpi_mask_gpe=0xNN "
                      "silences one GPE, but then its events (lid, battery, hotkeys) are lost\n");
    return ULA_EXIT_OK;
}

static int gpe_mode(int storms_only) {
    static struct gpe a[256], b[256];
    int n = read_gpes(a, 256);
    struct timespec t0, t1, second = { 1, 0 };
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (nanosleep(&second, &second) != 0 && errno == EINTR) {
    }
    int m = n < 0 ? -1 : read_gpes(b, 256);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (m <= 0) {
        fprintf(stderr, "UNAVAILABLE: no ACPI interrupt counters in " GPE_DIR "\n");
        return ULA_EXIT_UNAVAIL;
    }
    double sec = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    for (int i = 0; i < m; i++) {
        for (int j = 0; j < n; j++) {
            if (strcmp(a[j].name, b[i].name) == 0 && b[i].count > a[j].count && sec > 0) {
                b[i].rate = (unsigned long long)((double)(b[i].count - a[j].count) / sec);
            }
        }
    }
    return report_gpes(b, m, storms_only);
}

/* ---- UEFI boot entries ------------------------------------------------------- */

/* Boot entry names often contain a disk's serial number or a MAC address:
 * words of 8 or more characters with 4 or more digits, or 12 hex digits. */
static void redact_words(const char *in, char *out, size_t sz) {
    size_t k = 0;
    while (*in && k + sizeof(REDACTED) < sz) {
        size_t n = strcspn(in, " (),;/\\=");
        int digits = 0, hex = 0, longest = 0;
        for (size_t i = 0; i < n; i++) {
            digits += isdigit((unsigned char)in[i]) != 0;
            if (isxdigit((unsigned char)in[i])) hex++;
            else if (in[i] != ':' && in[i] != '-') hex = 0;
            if (hex > longest) longest = hex;
        }
        if ((n >= 8 && digits >= 4) || longest >= 12) {
            k += (size_t)snprintf(out + k, sz - k, REDACTED);
        } else {
            for (size_t i = 0; i < n && k + 1 < sz; i++) out[k++] = in[i];
        }
        in += n;
        if (*in && k + 1 < sz) out[k++] = *in++;
    }
    out[k] = '\0';
}

/* UTF-16LE up to a NUL or n bytes; returns the bytes used. */
static size_t utf16(const uint8_t *p, size_t n, char *out, size_t sz) {
    char text[160];
    size_t i = 0, k = 0;
    int ended = 0;
    for (; i + 2 <= n && !ended; i += 2) {
        unsigned c = rd16(p + i);
        ended = c == 0;
        if (c && k + 1 < sizeof(text)) text[k++] = c < 127 ? (char)c : '?';
    }
    char tidy[160];
    clean(text, k, tidy, sizeof(tidy));
    redact_words(tidy, out, sz);
    return i;
}

/* v: the variable without the 4 attribute bytes. */
static void boot_entry(const char *name, const uint8_t *v, size_t n) {
    char title[200], file[200] = "";
    const char *kind = "other";
    if (n < 8) {
        printf("EFI_BOOT %s malformed\n", name);
        return;
    }
    size_t i = 6 + utf16(v + 6, n - 6, title, sizeof(title)), end = i + rd16(v + 4);
    if (end > n) end = n;
    while (i + 4 <= end) {
        unsigned type = v[i], sub = v[i + 1], len = rd16(v + i + 2);
        if (type == 0x7F || len < 4 || len > end - i) break;
        if (type == 4 && sub == 4) utf16(v + i + 4, len - 4, file, sizeof(file));
        if (type == 4 && (sub == 1 || sub == 4)) kind = "disk";
        else if (type == 4 && sub == 2) kind = "cdrom";
        else if (type == 4 && (sub == 6 || sub == 7)) kind = "firmware-app";
        else if (type == 3 && (sub == 11 || sub == 12 || sub == 13)) kind = "network";
        else if (type == 3 && sub == 5) kind = "usb";
        else if (type == 5) kind = "legacy-bios";
        i += len;
    }
    printf("EFI_BOOT %s active=%s kind=%s title=\"%s\"", name, rd32(v) & 1 ? "yes" : "no", kind, title);
    if (file[0]) printf(" file=\"%s\"", file);
    putchar('\n');
}

static ssize_t read_efi(const char *name, uint8_t *buf, size_t sz) {
    char path[160];
    snprintf(path, sizeof(path), EFI_DIR "/%s" EFI_GLOBAL, name);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sz); /* efivarfs returns a variable in one piece */
    close(fd);
    return n < 4 ? -1 : n - 4;
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

static int efi_mode(int order_only) {
    static uint8_t buf[65536];
    ssize_t n = read_efi("BootCurrent", buf, sizeof(buf));
    int any = n >= 2;
    if (any) printf("EFI_BOOT_CURRENT Boot%04X\n", rd16(buf + 4));
    n = read_efi("BootOrder", buf, sizeof(buf));
    if (n >= 2) {
        any = 1;
        printf("EFI_BOOT_ORDER");
        for (ssize_t i = 0; i + 2 <= n && i < 128; i += 2) printf("%sBoot%04X", i ? "," : " ", rd16(buf + 4 + i));
        putchar('\n');
    }
    if (!order_only) {
        static char names[128][12];
        int count = 0;
        DIR *d = opendir(EFI_DIR);
        for (struct dirent *e; d && count < 128 && (e = readdir(d)) != NULL;) {
            const char *s = e->d_name;
            if (strncmp(s, "Boot", 4) != 0 || strspn(s + 4, "0123456789ABCDEFabcdef") != 4 || strcmp(s + 8, EFI_GLOBAL) != 0) continue;
            snprintf(names[count++], sizeof(names[0]), "%.8s", s);
        }
        if (d) closedir(d);
        qsort(names, (size_t)count, sizeof(names[0]), by_name);
        for (int i = 0; i < count; i++) {
            n = read_efi(names[i], buf, sizeof(buf));
            if (n >= 0) boot_entry(names[i], buf + 4, (size_t)n);
            any |= n >= 0;
        }
    }
    if (any) return ULA_EXIT_OK;
    fprintf(stderr, "UNAVAILABLE: no UEFI boot variables (started in legacy BIOS mode, or efivarfs is not mounted)\n");
    return ULA_EXIT_UNAVAIL;
}

/* ---- confinement ---------------------------------------------------------- */

#define DENY(nr) \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), \
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)

/* From here on: files only through openat(), and only for reading. */
static int confine(int with_capability) {
    struct sock_filter read_only[] = {
#ifdef __NR_open
        DENY(__NR_open),
#endif
#ifdef __NR_creat
        DENY(__NR_creat),
#endif
        DENY(__NR_openat2),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_openat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2])),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, O_WRONLY | O_RDWR | O_CREAT | O_TRUNC, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct ula_landlock_rule rules[] = {
        { DMI_DIR, ula_ll_ro_mask(), 1 }, { ACPI_DIR, ula_ll_ro_mask(), 1 },
        { GPE_DIR, ula_ll_ro_mask(), 1 }, { EFI_DIR, ula_ll_ro_mask(), 1 },
    };
    /* With the capability: the two table directories only. */
    size_t n = with_capability ? 2 : 4;
    if (ula_sandbox_apply_landlock(rules, n) != 0 ||
        ula_sandbox_install_seccomp_prog(read_only, sizeof(read_only) / sizeof(read_only[0])) != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the helper\n");
        return -1;
    }
    return 0;
}

struct table {
    char name[8];
    uint8_t *data;
    size_t len, size;
};

/* Up to `max` bytes; returns 0 or an errno. */
static int read_table(int dir, const char *name, size_t max, struct table *t) {
    struct stat st;
    int fd = openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return errno;
    int err = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? 0 : EINVAL;
    t->size = err ? 0 : (size_t)st.st_size;
    t->len = 0;
    t->data = err ? NULL : malloc(max);
    while (t->data && t->len < max) {
        ssize_t n = read(fd, t->data + t->len, max - t->len);
        if (n < 0) err = errno;
        if (n <= 0) break;
        t->len += (size_t)n;
    }
    close(fd);
    return err ? err : t->data ? 0 : ENOMEM;
}

static int by_table(const void *a, const void *b) {
    return strverscmp(((const struct table *)a)->name, ((const struct table *)b)->name);
}

/* DMI table (dmi) or ACPI tables; `only` = one ACPI table in full. The
 * capability exists from the first to the last line of this function. */
static int load(int dmi, const char *only, struct table *t, int *count) {
    const char *dirname = dmi ? DMI_DIR : ACPI_DIR;
    int err = 0;
    *count = 0;
    (void)ula_sandbox_set_effective_caps(1ULL << CAP_DAC_READ_SEARCH);
    DIR *d = opendir(dirname);
    if (!d) {
        err = errno;
    } else if (dmi || only) {
        err = read_table(dirfd(d), dmi ? "DMI" : only, MAX_TABLE, &t[0]);
        if (!err) *count = 1;
    } else {
        for (struct dirent *e; *count < MAX_TABLES && (e = readdir(d)) != NULL;) {
            if (!table_name_ok(e->d_name)) continue;
            int one = read_table(dirfd(d), e->d_name, 36, &t[*count]); /* the header only */
            if (one) err = one;
            else snprintf(t[(*count)++].name, sizeof(t[0].name), "%.7s", e->d_name);
        }
    }
    if (d) closedir(d);
    if (ula_sandbox_keep_only_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot drop capabilities\n");
        exit(ULA_EXIT_UNAVAIL);
    }
    if (*count) return ULA_EXIT_OK;
    if (only && err == ENOENT && access(ACPI_DIR, F_OK) == 0) {
        fprintf(stderr, "ERROR: this system has no ACPI table %s\n", only);
        return ULA_EXIT_ERR;
    }
    fprintf(stderr, "UNAVAILABLE: %s: %s\n", dirname, strerror(err ? err : ENOENT));
    return ULA_EXIT_UNAVAIL;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "", *sub = argc > 2 ? argv[2] : "", *table = NULL;
    int dmi = strcmp(mode, "--dmi") == 0, acpi = strcmp(mode, "--acpi-tables") == 0;
    int gpe = strcmp(mode, "--gpe") == 0, efi = strcmp(mode, "--efi-vars") == 0, ok = 0;
    unsigned what = DMI_MEMORY | DMI_BIOS | DMI_BOARD;

    if (ula_sandbox_init_no_new_privs() != 0 ||
        ula_sandbox_keep_only_caps(dmi || acpi ? 1ULL << CAP_DAC_READ_SEARCH : 0) != 0 || ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (dmi && argc == 3) {
        what = strcmp(sub, "--memory") == 0 ? DMI_MEMORY : strcmp(sub, "--bios") == 0 ? DMI_BIOS : strcmp(sub, "--board") == 0 ? DMI_BOARD : 0;
        ok = what != 0;
    } else if (acpi && argc == 4 && strcmp(sub, "--summary") == 0) {
        table = argv[3];
        ok = 1;
    } else if (argc == 3) {
        ok = (acpi && strcmp(sub, "--list") == 0) || (gpe && strcmp(sub, "--storms") == 0) || (efi && strcmp(sub, "--boot-order") == 0);
    } else if (argc == 2) {
        ok = dmi || acpi || gpe || efi;
    }
    if (!ok) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (table && (strchr(table, '/') || ula_has_path_traversal(table))) {
        fprintf(stderr, "SECURITY_DENY: a table name, not a path\n");
        return ULA_EXIT_POLICY;
    }
    if (table && !table_name_ok(table)) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (table && table_secret(table)) {
        fprintf(stderr, "SECURITY_DENY: %s holds the Windows licence data of this machine\n", table);
        return ULA_EXIT_POLICY;
    }
    if (confine(dmi || acpi) != 0) return ULA_EXIT_UNAVAIL;

    int rc, n = 0;
    if (gpe) {
        rc = gpe_mode(argc == 3);
    } else if (efi) {
        rc = efi_mode(argc == 3);
    } else {
        static struct table t[MAX_TABLES];
        rc = load(dmi, table, t, &n);
        if (rc != ULA_EXIT_OK) return rc;
        if (dmi) {
            rc = report_dmi(t[0].data, t[0].len, what);
        } else if (table) {
            rc = report_table(table, t[0].data, t[0].len);
        } else {
            qsort(t, (size_t)n, sizeof(t[0]), by_table);
            for (int i = 0; i < n; i++) {
                table_header(t[i].name, t[i].data, table_secret(t[i].name) ? 0 : t[i].len, t[i].size);
                puts(table_secret(t[i].name) ? " (licence data, not shown)" : "");
            }
        }
    }
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
