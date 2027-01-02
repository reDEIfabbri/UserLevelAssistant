/* ula-crash-irq-diag: records of earlier kernel crashes (pstore), memory error
 * counters (EDAC), and interrupt rates. Read-only.
 *
 * Only crash records are root-only. For them the helper raises
 * CAP_DAC_READ_SEARCH after Landlock has left the two pstore directories (and
 * the name of the pstore backend) readable, copies the records into memory, and
 * gives the capability up for good before it looks at them. --edac and --irq
 * never have it.
 *
 * A crash record is a kernel log. Register dumps, code bytes, kernel addresses
 * and the kernel command line are left out. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PSTORE_DIR "/sys/fs/pstore"
#define ARCHIVE_DIR "/var/lib/systemd/pstore"
#define PSTORE_PARAMS "/sys/module/pstore/parameters"
#define EDAC_DIR "/sys/devices/system/edac/mc"
#define MAX_RECORDS 40
#define MAX_RECORD (256 * 1024)
#define SAMPLE_MS 500
#define STORM_PER_SEC 10000

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-crash-irq-diag --pstore [--latest | --id <entry>] | --edac | --irq [<number> | --storms]\n");
}

static void clean(const char *in, size_t n, char *out, size_t sz) {
    size_t k = 0;
    while (n && isspace((unsigned char)in[n - 1])) n--;
    for (size_t i = 0; i < n && k + 1 < sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == ' ' && k == 0) continue;
        out[k++] = c == '\t' ? ' ' : c < 32 || c > 126 ? '?' : c == '"' ? '\'' : (char)c;
    }
    out[k] = '\0';
}

/* ---- crash records --------------------------------------------------------- */

struct record {
    char id[160]; /* path below its directory */
    char *text;
    size_t len;
    time_t saved;
    long long size;
    int archived;
};

/* Text of one line for the output; 0 = leave the line out. */
static int crash_line(const char *s, size_t n, char *out, size_t sz) {
    if (n >= 3 && s[0] == '<' && isdigit((unsigned char)s[1])) { /* <4> */
        const char *e = memchr(s, '>', n < 5 ? n : 5);
        if (e) {
            n -= (size_t)(e + 1 - s);
            s = e + 1;
        }
    }
    if (n && *s == '[') { /* [    8.871603], also [ T123] on some kernels */
        const char *e = memchr(s, ']', n < 24 ? n : 24);
        if (e && strspn(s + 1, " 0123456789.") == (size_t)(e - s - 1)) {
            n -= (size_t)(e + 1 - s);
            s = e + 1;
        }
    }
    char line[320];
    clean(s, n, line, sizeof(line));
    if (!line[0] || strcasestr(line, "command line:") || strncmp(line, "Kernel Offset:", 14) == 0 || strncmp(line, "Code:", 5) == 0 || strncmp(line, "ECC:", 4) == 0 ||
        strcmp(line, "<TASK>") == 0 || strcmp(line, "</TASK>") == 0 || strncmp(line, "? ", 2) == 0) {
        return 0; /* "? f+0x1/0x2" is a guess of the unwinder */
    }
    /* Addresses have 16 digits (8 on 32-bit); two in a line are registers. */
    size_t k = 0;
    int addresses = 0;
    for (size_t i = 0; line[i] && k + 9 < sz;) {
        size_t start = i, x = line[i] == '0' && line[i + 1] == 'x' ? 2 : 0;
        size_t run = strspn(line + i + x, "0123456789abcdefABCDEF");
        int word = i == 0 || !isalnum((unsigned char)line[i - 1]);
        int ends = !isalnum((unsigned char)line[i + x + run]) && line[i + x + run] != '_';
        if (word && ends && (run >= 12 || (run == 8 && strspn(line + i + x, "0123456789") < 8))) {
            /* Close to zero is no address, but the offset in a NULL pointer access. */
            unsigned long long v = run <= 16 ? strtoull(line + i + x, NULL, 16) : ~0ULL;
            k += (size_t)(v < 0x10000 ? snprintf(out + k, sz - k, "0x%llx", v) : snprintf(out + k, sz - k, "[addr]"));
            i += x + run;
            addresses++;
        } else {
            out[k++] = line[i++];
        }
        if (i == start) break;
    }
    out[k] = '\0';
    return addresses < 2;
}

static int is_cause(const char *line) {
    static const char *const start[] = {
        "Kernel panic", "BUG:", "Oops", "kernel BUG at", "general protection fault", "Unable to handle", "Internal error:",
        "watchdog: BUG", "NMI watchdog: BUG", "NMI watchdog: Watchdog detected", "Watchdog detected hard LOCKUP", "divide error", "invalid opcode", "stack segment", "double fault", "traps: PANIC",
        "mce: [Hardware Error]", "Machine check", NULL,
    };
    for (int i = 0; start[i]; i++) {
        if (strncmp(line, start[i], strlen(start[i])) == 0) {
            /* The first line of a record says "Oops#1 Part1". */
            return strncmp(line, "Oops#", 5) != 0;
        }
    }
    return 0;
}

static const char *next_line(const char *s, const char *end, size_t *n) {
    const char *e = memchr(s, '\n', (size_t)(end - s));
    *n = (size_t)((e ? e : end) - s);
    return e ? e + 1 : end;
}

/* The kernel writes the record when it crashes, so the crash is at the end; the
 * log before it can hold older trouble. From the last line that names a cause,
 * go back to the first one of the same crash ("BUG: ...", then "Kernel panic").
 * Returns its line number (from 0), or -1; *total counts the lines shown. */
#define SAME_CRASH 200
static int find_cause(const struct record *r, char *out, size_t sz, int *total) {
    char line[320];
    size_t n;
    int i = 0, first = -1, last = -1;
    out[0] = '\0';
    for (const char *s = r->text, *end = s + r->len, *next; s < end; s = next) {
        next = next_line(s, end, &n);
        if (!crash_line(s, n, line, sizeof(line))) continue;
        if (is_cause(line)) {
            if (last < 0 || i - last > SAME_CRASH) {
                first = i;
                snprintf(out, sz, "%s", line);
            }
            last = i;
        }
        i++;
    }
    *total = i;
    return first;
}

static void record_header(const struct record *r, const char *cause) {
    char when[32];
    struct tm tm;
    if (!gmtime_r(&r->saved, &tm) || !strftime(when, sizeof(when), "%Y-%m-%dT%H:%MZ", &tm)) snprintf(when, sizeof(when), "?");
    printf("CRASH id=%s saved=%s size=%lld cause=\"%.200s\"\n", r->id, when, r->size, cause[0] ? cause : "not recognized");
}

/* From shortly before the cause on; without a cause, or with tail, the end. */
static void report_record(const struct record *r, int tail) {
    char line[320];
    size_t n;
    int total, i = 0, cause = find_cause(r, line, sizeof(line), &total);
    int max = tail ? 150 : 60, from = tail || cause < 0 ? total - max : cause - 5;
    record_header(r, line);
    if (from > 0) printf("NOTE %d earlier lines not shown\n", from);
    for (const char *s = r->text, *end = s + r->len, *next; s < end; s = next) {
        next = next_line(s, end, &n);
        if (!crash_line(s, n, line, sizeof(line)) || i++ < from) continue;
        if (from > 0 ? i > from + max : i > max) {
            printf("NOTE %d later lines not shown; --id %s shows the end\n", total - i + 1, r->id);
            break;
        }
        printf("%s\n", line);
    }
}

static int is_log(const char *id) {
    const char *name = strrchr(id, '/');
    return strncmp(name ? name + 1 : id, "dmesg", 5) == 0;
}

/* Kernel logs before console and other records, then the newest first. */
static int by_time(const void *a, const void *b) {
    const struct record *x = a, *y = b;
    if (is_log(x->id) != is_log(y->id)) return is_log(x->id) ? -1 : 1;
    if (x->saved != y->saved) return x->saved < y->saved ? 1 : -1;
    return strverscmp(y->id, x->id); /* of one crash, the later record has more */
}

/* [A-Za-z0-9._-]+ in at most three parts. */
static int id_ok(const char *id) {
    int parts = 1;
    if (!*id || strlen(id) >= sizeof(((struct record *)0)->id) || ula_has_path_traversal(id)) return 0;
    for (const char *p = id; *p; p++) {
        if (*p == '/') {
            if (p == id || !p[1] || p[1] == '/' || ++parts > 3) return 0;
        } else if (!isalnum((unsigned char)*p) && !strchr("._-", *p)) {
            return 0;
        }
    }
    return id[0] != '.';
}

/* Adds the records below dir (takes over the descriptor). Returns an errno. */
static int collect(int dirfd_, const char *prefix, int archived, int depth, struct record *r, int *count, int *skipped) {
    DIR *d = dirfd_ < 0 ? NULL : fdopendir(dirfd_);
    if (!d) return errno;
    int err = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        char id[160];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        if ((size_t)snprintf(id, sizeof(id), "%s%s", prefix, e->d_name) >= sizeof(id) || !id_ok(id)) continue;
        int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0 || fstat(fd, &st) != 0) {
            err = errno;
            if (fd >= 0) close(fd);
            continue;
        }
        if (S_ISDIR(st.st_mode) && depth < 3) {
            char sub[161];
            snprintf(sub, sizeof(sub), "%s/", id);
            int sub_err = collect(fd, sub, archived, depth + 1, r, count, skipped);
            if (sub_err) err = sub_err;
            continue;
        }
        if (!S_ISREG(st.st_mode) || *count == MAX_RECORDS) {
            *skipped += S_ISREG(st.st_mode) != 0;
            close(fd);
            continue;
        }
        struct record *n = &r[*count];
        memset(n, 0, sizeof(*n));
        memcpy(n->id, id, sizeof(id));
        n->saved = st.st_mtime;
        n->size = (long long)st.st_size;
        n->archived = archived;
        n->text = malloc(MAX_RECORD);
        if (st.st_size > MAX_RECORD) (void)lseek(fd, st.st_size - MAX_RECORD, SEEK_SET); /* the crash is at the end */
        while (n->text && n->len < MAX_RECORD) {
            ssize_t got = read(fd, n->text + n->len, MAX_RECORD - n->len);
            if (got < 0) err = errno;
            if (got <= 0) break;
            n->len += (size_t)got;
        }
        close(fd);
        if (n->text) (*count)++;
    }
    closedir(d);
    return err;
}

static int pstore_mode(const char *id, int latest) {
    static struct record r[MAX_RECORDS];
    int count = 0, skipped = 0;
    (void)ula_sandbox_set_effective_caps(1ULL << CAP_DAC_READ_SEARCH);
    int live = collect(open(PSTORE_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC), "", 0, 1, r, &count, &skipped);
    int kept = collect(open(ARCHIVE_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC), "", 1, 1, r, &count, &skipped);
    if (ula_sandbox_keep_only_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (!count && live && (live != ENOENT || kept)) {
        fprintf(stderr, "UNAVAILABLE: cannot read crash records: %s\n", strerror(live));
        return ULA_EXIT_UNAVAIL;
    }
    if (live == ENOENT) live = 0;
    if (kept == ENOENT) kept = 0;
    qsort(r, (size_t)count, sizeof(r[0]), by_time);
    if (id) {
        for (int i = 0; i < count; i++) {
            if (strcmp(r[i].id, id) != 0) continue;
            report_record(&r[i], 1);
            return ULA_EXIT_OK;
        }
        fprintf(stderr, "ERROR: no crash record with this id; list them with --pstore\n");
        return ULA_EXIT_ERR;
    }
    if (!count) {
        char backend[64] = "";
        int fd = open(PSTORE_PARAMS "/backend", O_RDONLY | O_CLOEXEC);
        ssize_t n = fd < 0 ? 0 : read(fd, backend, sizeof(backend) - 1);
        if (fd >= 0) close(fd);
        printf("CRASH none\n");
        if (n > 0 && strncmp(backend, "(null)", 6) == 0) {
            printf("NOTE this kernel has no place to keep crash records (no pstore backend), so a crash would leave none\n");
        }
    } else if (latest) {
        report_record(&r[0], 0);
    } else {
        for (int i = 0; i < count; i++) {
            char cause[320];
            int total;
            (void)find_cause(&r[i], cause, sizeof(cause), &total);
            record_header(&r[i], cause);
        }
    }
    if (count) printf("NOTE saved= can be the boot after the crash, when systemd-pstore stored the record\n");
    if (skipped) printf("NOTE %d more records not read\n", skipped);
    if (live || kept) printf("NOTE some records could not be read: %s\n", strerror(live ? live : kept));
    return ULA_EXIT_OK;
}

/* ---- interrupts --------------------------------------------------------------- */

struct irq {
    char name[12], chip[64], drv[96];
    unsigned long long total, rate, top, unhandled;
    int cpu; /* the CPU with most of them */
    unsigned long long *per;
};

static struct irq *read_irqs(const char *path, int *count, int *cpus) {
    FILE *f = fopen(path, "re");
    char *line = NULL;
    size_t cap = 0;
    struct irq *list = NULL;
    *count = *cpus = 0;
    if (!f) return NULL;
    if (getline(&line, &cap, f) > 0) {
        for (char *p = line; (p = strstr(p, "CPU")) != NULL; p += 3) (*cpus)++;
    }
    while (*cpus && getline(&line, &cap, f) > 0) {
        char *p = strchr(line, ':'), *s = line;
        while (*s == ' ') s++;
        if (!p || p == s || (size_t)(p - s) >= sizeof(list[0].name)) continue;
        struct irq *bigger = realloc(list, (size_t)(*count + 1) * sizeof(*list));
        if (!bigger) break;
        list = bigger;
        struct irq *q = &list[*count];
        memset(q, 0, sizeof(*q));
        memcpy(q->name, s, (size_t)(p - s));
        q->per = calloc((size_t)*cpus, sizeof(*q->per));
        if (!q->per) break;
        (*count)++;
        p++;
        for (int c = 0; c < *cpus; c++) { /* ERR and MIS have one number only */
            char *e;
            while (*p == ' ') p++;
            if (!isdigit((unsigned char)*p)) break;
            q->per[c] = strtoull(p, &e, 10);
            q->total += q->per[c];
            p = e;
        }
        while (*p == ' ') p++;
        if (!isdigit((unsigned char)q->name[0])) {
            clean(p, strlen(p), q->drv, sizeof(q->drv));
            continue;
        }
        /* "IO-APIC  16-fasteoi   i801_smbus", "GICv3 27 Level  arch_timer" */
        size_t chip = strcspn(p, " \n");
        clean(p, chip, q->chip, sizeof(q->chip));
        p += chip;
        for (;;) {
            while (*p == ' ') p++;
            size_t w = strcspn(p, " \n");
            if (!w) break;
            char *rest = p + w;
            int type = (w >= 4 && strncasecmp(rest - 4, "edge", 4) == 0) || (w >= 5 && strncasecmp(rest - 5, "level", 5) == 0) ||
                       (w >= 7 && strncasecmp(rest - 7, "fasteoi", 7) == 0);
            if (!type && !isdigit((unsigned char)*p)) break;
            p = rest;
            if (type) break;
        }
        clean(p, strlen(p), q->drv, sizeof(q->drv));
    }
    free(line);
    fclose(f);
    return list;
}

/* Rates of b against the earlier a. The list can change in between. */
static void rate_irqs(const struct irq *a, int na, struct irq *b, int nb, int cpus, double sec) {
    for (int i = 0; i < nb; i++) {
        int j = i;
        if (j >= na || strcmp(a[j].name, b[i].name) != 0) {
            for (j = 0; j < na && strcmp(a[j].name, b[i].name) != 0; j++) {
            }
        }
        unsigned long long all = 0;
        for (int c = 0; c < cpus; c++) {
            unsigned long long d = j < na && b[i].per[c] > a[j].per[c] ? b[i].per[c] - a[j].per[c] : 0;
            all += d;
            if (d > b[i].top) {
                b[i].top = d;
                b[i].cpu = c;
            }
        }
        b[i].top = all ? b[i].top * 100 / all : 0;
        b[i].rate = sec > 0 ? (unsigned long long)((double)all / sec) : 0;
    }
}

/* Interrupts no driver claimed, since the kernel last checked (it does so every
 * 100,000 interrupts, and switches a line off at 99,900). */
static unsigned long long read_unhandled(const char *irq) {
    char path[64], line[64];
    unsigned long long v = 0;
    snprintf(path, sizeof(path), "/proc/irq/%s/spurious", irq);
    FILE *f = fopen(path, "re");
    while (f && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "unhandled %llu", &v) == 1) break;
    }
    if (f) fclose(f);
    return v;
}

static int irq_by_rate(const void *a, const void *b) {
    const struct irq *x = a, *y = b;
    if (x->rate != y->rate) return x->rate < y->rate ? 1 : -1;
    return x->total != y->total ? (x->total < y->total ? 1 : -1) : strverscmp(x->name, y->name);
}

static int report_irqs(struct irq *q, int n, const char *only, int storms) {
    int shown = 0, storm = 0, found = 0;
    qsort(q, (size_t)n, sizeof(*q), irq_by_rate);
    for (int i = 0; i < n; i++) {
        int numbered = isdigit((unsigned char)q[i].name[0]) != 0;
        if (only ? strcmp(only, q[i].name) != 0 : !numbered || !q[i].total) continue;
        int is_storm = q[i].rate >= STORM_PER_SEC || q[i].unhandled >= 1000;
        found++;
        if ((storms && !is_storm) || shown >= 20) continue;
        printf("IRQ %s drv=\"%s\" chip=%s total=%llu rate=%llu/s", q[i].name, q[i].drv, q[i].chip, q[i].total, q[i].rate);
        if (q[i].rate) printf(" busiest_cpu=%d(%llu%%)", q[i].cpu, q[i].top);
        if (q[i].unhandled >= 100) printf(" unhandled=%llu", q[i].unhandled);
        puts(is_storm ? " (STORM)" : "");
        shown++;
        storm |= is_storm;
    }
    if (only) return found ? ULA_EXIT_OK : ULA_EXIT_ERR;
    for (int i = 0; i < n; i++) {
        if ((strcmp(q[i].name, "ERR") == 0 || strcmp(q[i].name, "MIS") == 0) && q[i].total) {
            printf("IRQ_%s total=%llu (interrupt controller errors)\n", q[i].name, q[i].total);
        }
    }
    if (!shown) printf("IRQ none%s\n", storms ? " (no interrupt storm during the measurement)" : "");
    else if (!storms && found > shown) printf("NOTE %d quieter interrupts not listed\n", found - shown);
    if (storm) printf("NOTE a busy network card or NVMe disk reaches such rates too; without load, or with unhandled interrupts, it is a driver or hardware fault\n");
    return ULA_EXIT_OK;
}

static void show_file(const char *irq, const char *name, const char *label) {
    char path[96], buf[128], text[128];
    snprintf(path, sizeof(path), "/proc/irq/%s/%s", irq, name);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? 0 : read(fd, buf, sizeof(buf));
    if (fd >= 0) close(fd);
    if (n <= 0) return;
    clean(buf, (size_t)n, text, sizeof(text));
    printf(" %s=%s", label, text);
}

static int irq_mode(const char *only, int storms) {
    int na, nb, ca, cb;
    struct timespec t0, t1, nap = { 0, SAMPLE_MS * 1000000L };
    struct irq *a = read_irqs("/proc/interrupts", &na, &ca);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (nanosleep(&nap, &nap) != 0 && errno == EINTR) {
    }
    struct irq *b = read_irqs("/proc/interrupts", &nb, &cb);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (!a || !b) {
        fprintf(stderr, "UNAVAILABLE: cannot read /proc/interrupts\n");
        return ULA_EXIT_UNAVAIL;
    }
    /* A CPU went on- or offline in between: totals only. */
    double sec = ca == cb ? (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9 : 0;
    rate_irqs(a, na, b, nb, ca == cb ? cb : 0, sec);
    for (int i = 0; i < nb; i++) {
        if (isdigit((unsigned char)b[i].name[0])) b[i].unhandled = read_unhandled(b[i].name);
    }
    int rc = report_irqs(b, nb, only, storms);
    if (only && rc == ULA_EXIT_OK) {
        printf("IRQ_AFFINITY %s", only);
        show_file(only, "smp_affinity_list", "allowed_cpus");
        show_file(only, "effective_affinity_list", "used_cpus");
        putchar('\n');
    } else if (only) {
        fprintf(stderr, "ERROR: no interrupt %s\n", only);
    }
    return rc;
}

/* ---- memory errors --------------------------------------------------------- */

static int read_value(int dir, const char *sub, const char *name, char *out, size_t sz) {
    char path[128], buf[128];
    snprintf(path, sizeof(path), "%s%s%s", sub, *sub ? "/" : "", name);
    int fd = openat(dir, path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, buf, sizeof(buf));
    if (fd >= 0) close(fd);
    clean(buf, n > 0 ? (size_t)n : 0, out, sz);
    if (!out[0]) snprintf(out, sz, "?");
    return n > 0;
}

static int numbered(const char *s, const char *prefix) {
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0 && s[n] && strlen(s) < n + 6 && strspn(s + n, "0123456789") == strlen(s + n);
}

static int only_controllers(const struct dirent *e) { return numbered(e->d_name, "mc"); }
static int only_modules(const struct dirent *e) { return numbered(e->d_name, "dimm") || numbered(e->d_name, "rank"); }

static int report_edac(const char *base, const char *interrupts) {
    struct dirent **mc = NULL, **mod = NULL;
    int n, cpus, controllers = scandir(base, &mc, only_controllers, versionsort), corrected = 0, fatal = 0;
    struct irq *q = read_irqs(interrupts, &n, &cpus);
    for (int i = 0; q && i < n; i++) {
        if (strcmp(q[i].name, "MCE") == 0) printf("MCE exceptions=%llu (machine checks since boot)\n", q[i].total);
    }
    for (int i = 0; i < controllers; i++) {
        char path[320], name[64], size[24], ce[24], ue[24], since[24];
        snprintf(path, sizeof(path), "%s/%.16s", base, mc[i]->d_name);
        int d = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (d < 0) continue;
        read_value(d, "", "mc_name", name, sizeof(name));
        read_value(d, "", "size_mb", size, sizeof(size));
        read_value(d, "", "ce_count", ce, sizeof(ce));
        read_value(d, "", "ue_count", ue, sizeof(ue));
        read_value(d, "", "seconds_since_reset", since, sizeof(since));
        corrected |= strtoull(ce, NULL, 10) > 0;
        fatal |= strtoull(ue, NULL, 10) > 0;
        printf("EDAC_%.16s controller=\"%s\" size_mb=%s ce=%s ue=%s counted_for=%ss\n", mc[i]->d_name, name, size, ce, ue, since);
        int modules = scandir(path, &mod, only_modules, versionsort);
        for (int k = 0; k < modules && k < 32; k++) {
            char label[96], where[64], type[48], mode[48];
            const char *m = mod[k]->d_name;
            read_value(d, m, "dimm_label", label, sizeof(label));
            read_value(d, m, "dimm_location", where, sizeof(where));
            read_value(d, m, "dimm_mem_type", type, sizeof(type));
            read_value(d, m, "dimm_edac_mode", mode, sizeof(mode));
            read_value(d, m, "size", size, sizeof(size));
            read_value(d, m, "dimm_ce_count", ce, sizeof(ce));
            read_value(d, m, "dimm_ue_count", ue, sizeof(ue));
            printf("EDAC_DIMM %.16s/%.16s label=\"%s\" location=\"%s\" size_mb=%s type=%s ecc=\"%s\" ce=%s ue=%s\n", mc[i]->d_name, m,
                   label, where, size, type, mode, ce, ue);
        }
        close(d);
    }
    if (fatal) printf("NOTE ue: uncorrectable memory errors, data was lost. Replace the module\n");
    if (corrected) printf("NOTE ce: errors that ECC corrected. A few are harmless; a rising number means a failing module or a bad contact\n");
    if (controllers > 0) return ULA_EXIT_OK;
    fprintf(stderr, "UNAVAILABLE: no memory error counters (no ECC memory, or no EDAC driver for this chipset)\n");
    return ULA_EXIT_UNAVAIL;
}

/* ---- main ------------------------------------------------------------------ */

static int confine(int with_capability) {
    struct ula_landlock_rule records[] = {
        { PSTORE_DIR, ula_ll_ro_mask(), 1 }, { ARCHIVE_DIR, ula_ll_ro_mask(), 1 }, { PSTORE_PARAMS, ula_ll_ro_mask(), 1 },
    };
    struct ula_landlock_rule counters[] = {
        { EDAC_DIR, ula_ll_ro_mask(), 1 }, { "/proc/interrupts", ula_ll_ro_mask(), 1 }, { "/proc/irq", ula_ll_ro_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(with_capability ? records : counters, 3) != 0 || ula_sandbox_files_read_only() != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the helper\n");
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "", *sub = argc > 2 ? argv[2] : "", *id = NULL, *number = NULL;
    int pstore = strcmp(mode, "--pstore") == 0, edac = strcmp(mode, "--edac") == 0, irq = strcmp(mode, "--irq") == 0;
    int latest = 0, storms = 0, ok = argc == 2 && (pstore || edac || irq);

    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(pstore ? 1ULL << CAP_DAC_READ_SEARCH : 0) != 0 ||
        ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (pstore && argc == 3) {
        ok = latest = strcmp(sub, "--latest") == 0;
    } else if (pstore && argc == 4 && strcmp(sub, "--id") == 0) {
        id = argv[3];
        ok = 1;
    } else if (irq && argc == 3) {
        storms = strcmp(sub, "--storms") == 0;
        number = storms ? NULL : sub;
        ok = storms || (*sub && strlen(sub) <= 6 && strspn(sub, "0123456789") == strlen(sub));
    }
    if (!ok) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    if (id && !id_ok(id)) {
        fprintf(stderr, "SECURITY_DENY: not the id of a crash record; list them with --pstore\n");
        return ULA_EXIT_POLICY;
    }
    /* A Landlock rule belongs to the inode. For a file in /proc the kernel makes
     * a new one when it dropped the old entry to free memory, and then the rule
     * no longer matches. Open handles (never read from) keep the entries. */
    if (!pstore) {
        (void)open("/proc/interrupts", O_PATH | O_CLOEXEC);
        (void)open("/proc/irq", O_PATH | O_CLOEXEC);
    }
    if (confine(pstore) != 0) return ULA_EXIT_UNAVAIL;
    int rc = pstore ? pstore_mode(id, latest) : edac ? report_edac(EDAC_DIR, "/proc/interrupts") : irq_mode(number, storms);
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
