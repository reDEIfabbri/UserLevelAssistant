/* ula-power-thermal: temperatures, CPU throttling, power limits and battery;
 * and three runtime settings: CPU governor, turbo, PCIe ASPM policy.
 *
 * Everything it reads is world-readable in sysfs, so --thermal and --battery
 * run without any capability. A setting raises CAP_DAC_OVERRIDE only while it
 * opens the files of that one setting; Landlock leaves nothing else writable.
 * There is no access to CPU registers (/dev/cpu/N/msr) at all.
 *
 * Settings last until the next boot. If one CPU refuses, the others get their
 * old value back. */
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
#include <time.h>
#include <unistd.h>

#define MAX_POLICIES 1024
#define MAX_ENTRIES 64
#define SAMPLE_MS 500
#define HOT_MARGIN 5 /* degrees below the critical temperature */

static const char *sys_root = "/sys"; /* tests/c/power_thermal.c points it at a made-up tree */

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-power-thermal --thermal | --battery\n"
                    "       ula-power-thermal --governor <performance|schedutil|powersave|ondemand|conservative>\n"
                    "       ula-power-thermal --turbo <0|1>\n"
                    "       ula-power-thermal --aspm <default|performance|powersave|powersupersave>\n");
}

/* ---- sysfs ----------------------------------------------------------------- */

/* First line of <root>/<dir>/<name>, printable ASCII only; 0 = not there. */
static int get(const char *dir, const char *name, char *out, size_t sz) {
    char path[512], raw[1024];
    out[0] = '\0';
    if ((size_t)snprintf(path, sizeof(path), "%s/%s/%s", sys_root, dir, name) >= sizeof(path)) return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, raw, sizeof(raw) - 1);
    close(fd);
    if (n <= 0) return 0;
    size_t k = 0;
    for (ssize_t i = 0; i < n && raw[i] != '\n' && k + 1 < sz; i++) {
        unsigned char c = (unsigned char)raw[i];
        out[k++] = c < 32 || c > 126 ? '?' : c == '"' ? '\'' : (char)c;
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = '\0';
    return k > 0;
}

static int get_num(const char *dir, const char *name, long long *v) {
    char s[64], *end;
    if (!get(dir, name, s, sizeof(s))) return 0;
    errno = 0;
    *v = strtoll(s, &end, 10);
    return errno == 0 && end != s && *end == '\0';
}

static int by_number(const struct dirent **a, const struct dirent **b) { return strverscmp((*a)->d_name, (*b)->d_name); }
static int visible(const struct dirent *d) { return d->d_name[0] != '.'; }

static int list(const char *dir, struct dirent ***names) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", sys_root, dir);
    int n = scandir(path, names, visible, by_number);
    if (n < 0) {
        *names = NULL;
        return 0;
    }
    return n;
}
static void list_free(struct dirent **names, int n) {
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
}

/* "policy12" or "cpu12" */
static int is_numbered(const char *name, const char *prefix) {
    size_t n = strlen(prefix), len = strlen(name);
    return len > n && len < n + 6 && strncmp(name, prefix, n) == 0 && strspn(name + n, "0123456789") == len - n;
}

/* ---- --thermal ------------------------------------------------------------- */

#define CPUFREQ "devices/system/cpu/cpufreq"

struct throttle {
    int known;
    long long count, ms; /* the worst CPU */
};

static struct throttle read_throttle(void) {
    static const char *const names[][2] = {
        { "core_throttle_count", "core_throttle_total_time_ms" }, { "package_throttle_count", "package_throttle_total_time_ms" },
    };
    struct throttle t = { 0, 0, 0 };
    struct dirent **cpus;
    int n = list("devices/system/cpu", &cpus);
    for (int i = 0; i < n; i++) {
        if (!is_numbered(cpus[i]->d_name, "cpu")) continue;
        char dir[128];
        snprintf(dir, sizeof(dir), "devices/system/cpu/%.16s/thermal_throttle", cpus[i]->d_name);
        for (int k = 0; k < 2; k++) {
            long long v;
            if (get_num(dir, names[k][0], &v)) {
                t.known = 1;
                if (v > t.count) t.count = v;
            }
            if (get_num(dir, names[k][1], &v) && v > t.ms) t.ms = v;
        }
    }
    list_free(cpus, n);
    return t;
}

static int is_cpu_chip(const char *chip) {
    return strcmp(chip, "coretemp") == 0 || strcmp(chip, "k10temp") == 0 || strcmp(chip, "zenpower") == 0 || strncmp(chip, "cpu", 3) == 0;
}

/* Prints one line per sensor chip. Returns the number of chips; *cpu is the CPU's
 * temperature in degrees, or stays as it is. */
static int report_chips(long long *cpu, int *hot) {
    struct dirent **chips;
    int n = list("class/hwmon", &chips), shown = 0;
    for (int i = 0; i < n && shown < MAX_ENTRIES; i++) {
        char dir[300], chip[48], label[48] = "", where[48] = "";
        snprintf(dir, sizeof(dir), "class/hwmon/%.200s", chips[i]->d_name);
        if (!get(dir, "name", chip, sizeof(chip))) continue;
        struct dirent **files;
        int m = list(dir, &files), sensors = 0;
        long long top = 0, top_crit = 0, v;
        for (int k = 0; k < m; k++) {
            int id, end = 0;
            char name[64];
            if (sscanf(files[k]->d_name, "temp%4d_input%n", &id, &end) == 1 && end && !files[k]->d_name[end]) {
                /* Drivers report impossible values for sensors that are not connected. */
                if (!get_num(dir, files[k]->d_name, &v) || v <= -50000 || v >= 200000) continue;
                long long crit = 0;
                snprintf(name, sizeof(name), "temp%d_crit", id);
                if (!get_num(dir, name, &crit) || crit <= 0 || crit >= 200000) crit = 0;
                snprintf(name, sizeof(name), "temp%d_label", id);
                if (!get(dir, name, label, sizeof(label))) snprintf(label, sizeof(label), "temp%d", id);
                if (!sensors++ || v > top) {
                    top = v;
                    top_crit = crit;
                    memcpy(where, label, sizeof(where));
                }
            }
        }
        if (sensors) {
            printf("TEMP chip=\"%s\" hottest=%lldC at=\"%s\" sensors=%d", chip, top / 1000, where, sensors);
            if (top_crit) printf(" crit=%lldC", top_crit / 1000);
            putchar('\n');
            if (is_cpu_chip(chip) && (*cpu == -1 || top / 1000 > *cpu)) *cpu = top / 1000;
            if (top_crit && top >= top_crit - HOT_MARGIN * 1000) *hot = 1;
            shown++;
        }
        for (int k = 0; k < m; k++) {
            int id, end = 0;
            if (sscanf(files[k]->d_name, "fan%4d_input%n", &id, &end) == 1 && end && !files[k]->d_name[end] && get_num(dir, files[k]->d_name, &v)) {
                printf("FAN chip=\"%s\" fan%d=%lldrpm\n", chip, id, v);
                shown++;
            }
        }
        list_free(files, m);
    }
    list_free(chips, n);
    return shown;
}

static int report_zones(long long *cpu, int *hot) {
    struct dirent **zones;
    int n = list("class/thermal", &zones), shown = 0;
    for (int i = 0; i < n && shown < MAX_ENTRIES; i++) {
        if (!is_numbered(zones[i]->d_name, "thermal_zone")) continue;
        char dir[64], type[48], name[40], trip[24];
        long long v, crit = 0, t;
        snprintf(dir, sizeof(dir), "class/thermal/%.24s", zones[i]->d_name);
        if (!get(dir, "type", type, sizeof(type)) || !get_num(dir, "temp", &v) || v <= -50000 || v >= 200000) continue;
        for (int k = 0; k < 16; k++) {
            snprintf(name, sizeof(name), "trip_point_%d_type", k);
            if (!get(dir, name, trip, sizeof(trip))) break;
            snprintf(name, sizeof(name), "trip_point_%d_temp", k);
            if (strcmp(trip, "critical") == 0 && get_num(dir, name, &t) && t > 0 && t < 200000) crit = t;
        }
        printf("ZONE type=\"%s\" temp=%lldC", type, v / 1000);
        if (crit) printf(" critical=%lldC", crit / 1000);
        putchar('\n');
        if (crit && v >= crit - HOT_MARGIN * 1000) *hot = 1;
        if (*cpu == -1 && (strcmp(type, "x86_pkg_temp") == 0 || strncasecmp(type, "cpu", 3) == 0)) *cpu = v / 1000;
        shown++;
    }
    list_free(zones, n);
    return shown;
}

static void report_limits(void) {
    struct dirent **zones;
    int n = list("class/powercap", &zones);
    for (int i = 0; i < n; i++) {
        char dir[300], name[40], label[24], key[48];
        /* "intel-rapl:0" is a package; "intel-rapl:0:1" a part of it. */
        const char *colon = strchr(zones[i]->d_name, ':');
        if (!colon || strchr(colon + 1, ':')) continue;
        snprintf(dir, sizeof(dir), "class/powercap/%.200s", zones[i]->d_name);
        if (!get(dir, "name", name, sizeof(name))) continue;
        printf("POWER_LIMIT %.40s name=\"%s\"", zones[i]->d_name, name);
        for (int k = 0; k < 4; k++) {
            long long uw;
            snprintf(key, sizeof(key), "constraint_%d_name", k);
            if (!get(dir, key, label, sizeof(label))) break;
            snprintf(key, sizeof(key), "constraint_%d_power_limit_uw", k);
            if (get_num(dir, key, &uw)) printf(" %s=%.1fW", label, (double)uw / 1e6);
        }
        putchar('\n');
    }
    list_free(zones, n);
}

/* "on", "off" or "unknown" */
static const char *turbo_state(void) {
    long long v;
    if (get_num("devices/system/cpu/intel_pstate", "no_turbo", &v)) return v ? "off" : "on";
    if (get_num(CPUFREQ, "boost", &v)) return v ? "on" : "off";
    return "unknown";
}

/* The policy in brackets in "[default] performance powersave". */
static int aspm_state(char *out, size_t sz) {
    char all[160];
    if (!get("module/pcie_aspm/parameters", "policy", all, sizeof(all))) return 0;
    char *a = strchr(all, '['), *b = a ? strchr(a, ']') : NULL;
    if (!b || (size_t)(b - a) > sz) return 0;
    *b = '\0';
    snprintf(out, sz, "%s", a + 1);
    return 1;
}

/* Value of `name` over all CPUs; "mixed" if they differ. */
static void over_policies(const char *name, char *out, size_t sz) {
    struct dirent **p;
    int n = list(CPUFREQ, &p);
    char v[64], dir[128];
    snprintf(out, sz, "unknown");
    int seen = 0;
    for (int i = 0; i < n; i++) {
        if (!is_numbered(p[i]->d_name, "policy")) continue;
        snprintf(dir, sizeof(dir), CPUFREQ "/%.16s", p[i]->d_name);
        if (!get(dir, name, v, sizeof(v))) continue;
        if (!seen++) snprintf(out, sz, "%s", v);
        else if (strcmp(out, v) != 0) snprintf(out, sz, "mixed");
    }
    list_free(p, n);
}

static int report_freq(void) {
    struct dirent **p;
    int n = list(CPUFREQ, &p), cpus = 0, limited = 0;
    long long lo = 0, hi = 0, cap = 0, top = 0, v, hw;
    for (int i = 0; i < n; i++) {
        char dir[128];
        if (!is_numbered(p[i]->d_name, "policy")) continue;
        snprintf(dir, sizeof(dir), CPUFREQ "/%.16s", p[i]->d_name);
        if (get_num(dir, "scaling_cur_freq", &v)) {
            if (!cpus || v < lo) lo = v;
            if (!cpus || v > hi) hi = v;
            cpus++;
        }
        if (get_num(dir, "scaling_max_freq", &v) && get_num(dir, "cpuinfo_max_freq", &hw)) {
            if (v > cap) cap = v;
            if (hw > top) top = hw;
            if (v < hw / 100 * 95) limited = 1;
        }
    }
    list_free(p, n);
    if (cpus) printf("CPU_FREQ now=%lld-%lldMHz allowed_max=%lldMHz hardware_max=%lldMHz\n", lo / 1000, hi / 1000, cap / 1000, top / 1000);
    return limited;
}

static int thermal(void) {
    char gov[64], driver[64], epp[64], aspm[32], profile[48];
    struct throttle before = read_throttle();
    struct timespec wait = { SAMPLE_MS / 1000, SAMPLE_MS % 1000 * 1000000L };
    if (before.known) nanosleep(&wait, NULL);
    struct throttle now = read_throttle();
    int active = now.count > before.count || now.ms > before.ms;

    /* The summary comes first, but needs the CPU temperature from below. */
    char *body = NULL;
    size_t len = 0;
    FILE *out = stdout, *mem = open_memstream(&body, &len);
    if (!mem) return ULA_EXIT_ERR;
    long long cpu = -1;
    int hot = 0;
    stdout = mem;
    int sensors = report_chips(&cpu, &hot);
    sensors += report_zones(&cpu, &hot);
    int limited = report_freq();
    report_limits();
    stdout = out;
    fclose(mem);

    over_policies("scaling_governor", gov, sizeof(gov));
    over_policies("scaling_driver", driver, sizeof(driver));
    over_policies("energy_performance_preference", epp, sizeof(epp));
    if (!aspm_state(aspm, sizeof(aspm))) snprintf(aspm, sizeof(aspm), "unknown");
    if (!sensors && !now.known && strcmp(gov, "unknown") == 0) {
        free(body);
        fprintf(stderr, "UNAVAILABLE: no temperature sensors and no CPU frequency control here (usual in a virtual machine); aspm=%s\n", aspm);
        return ULA_EXIT_UNAVAIL;
    }
    printf("PWR_THERMAL");
    if (cpu >= 0) printf(" pkg_temp=%lldC", cpu);
    else printf(" pkg_temp=unknown");
    if (now.known) printf(" throttling=%s throttled_cnt=%lld throttled_ms=%lld", active ? "yes" : "no", now.count, now.ms);
    else printf(" throttling=unknown");
    printf(" gov=%s driver=%s", gov, driver);
    if (strcmp(epp, "unknown") != 0) printf(" epp=%s", epp);
    printf(" turbo=%s aspm=%s", turbo_state(), aspm);
    if (get("firmware/acpi", "platform_profile", profile, sizeof(profile))) printf(" platform_profile=%s", profile);
    putchar('\n');
    fwrite(body, 1, len, stdout);
    free(body);
    if (active) printf("WARN throttling: the CPU is slowing itself down now because of heat or a power limit. Check fans, dust and load\n");
    else if (now.count > 0) printf("NOTE throttled: the CPU slowed itself down %lld times since boot, not now\n", now.count);
    if (hot) printf("WARN hot: a sensor is within %d degrees of its critical temperature, where the machine switches off\n", HOT_MARGIN);
    if (limited) printf("NOTE limited: allowed_max is below hardware_max; a power tool or the firmware limits the CPU\n");
    return ULA_EXIT_OK;
}

/* ---- --battery ------------------------------------------------------------- */

static int battery(void) {
    struct dirent **s;
    int n = list("class/power_supply", &s), found = 0;
    for (int i = 0; i < n && found < 16; i++) {
        char dir[300], type[32], status[32], scope[16];
        snprintf(dir, sizeof(dir), "class/power_supply/%.200s", s[i]->d_name);
        if (!get(dir, "type", type, sizeof(type))) continue;
        long long v, online;
        if (strcmp(type, "Battery") != 0) {
            if (get_num(dir, "online", &online)) printf("POWER_SOURCE type=%s online=%s\n", type, online ? "yes" : "no");
            continue;
        }
        found++;
        /* The battery of a mouse or headset has scope "Device". */
        int device = get(dir, "scope", scope, sizeof(scope)) && strcmp(scope, "Device") == 0;
        if (!get(dir, "status", status, sizeof(status))) snprintf(status, sizeof(status), "unknown");
        printf("BATTERY %d%s status=\"%s\"", found, device ? " of=peripheral" : "", status);
        if (get_num(dir, "capacity", &v)) printf(" charge=%lld%%", v);
        long long full = 0, design = 0, left = 0, rate = 0, volt = 0;
        int energy = get_num(dir, "energy_full", &full);
        if (!energy) get_num(dir, "charge_full", &full);
        get_num(dir, energy ? "energy_full_design" : "charge_full_design", &design);
        get_num(dir, energy ? "energy_now" : "charge_now", &left);
        get_num(dir, energy ? "power_now" : "current_now", &rate);
        if (rate < 0) rate = -rate; /* some drivers: negative while discharging */
        get_num(dir, "voltage_now", &volt);
        int health = full > 0 && design > 0 ? (int)((double)full * 100 / (double)design + 0.5) : -1;
        if (health >= 0) printf(" health=%d%%", health);
        if (get_num(dir, "cycle_count", &v) && v > 0) printf(" cycles=%lld", v);
        double watts = energy ? (double)rate / 1e6 : (double)rate / 1e6 * (double)volt / 1e6;
        if (watts > 0.05) printf(" power=%.1fW", watts);
        if (rate > 0 && left > 0 && strcmp(status, "Discharging") == 0) printf(" time_left=%.1fh", (double)left / (double)rate);
        if (get_num(dir, "charge_control_end_threshold", &v) && v > 0 && v < 100) printf(" charge_limit=%lld%%", v);
        putchar('\n');
        if (health >= 0 && health < 60) printf("WARN worn: battery %d holds %d%% of its original charge\n", found, health);
    }
    list_free(s, n);
    if (found) return ULA_EXIT_OK;
    fprintf(stderr, "UNAVAILABLE: no battery\n");
    return ULA_EXIT_UNAVAIL;
}

/* ---- settings -------------------------------------------------------------- */

struct target {
    char dir[96];
    const char *name;
    char old[64];
    int fd;
};

static int put(int fd, const char *value) {
    size_t n = strlen(value);
    return pwrite(fd, value, n, 0) == (ssize_t)n ? 0 : -1;
}

/* Fills in the files of the setting. Returns how many, 0 = this machine has none. */
static int find_targets(const char *mode, struct target **out) {
    struct target *t = calloc(MAX_POLICIES, sizeof(*t));
    int count = 0;
    if (!t) return 0;
    if (strcmp(mode, "--governor") == 0) {
        struct dirent **p;
        int n = list(CPUFREQ, &p);
        for (int i = 0; i < n && count < MAX_POLICIES; i++) {
            if (!is_numbered(p[i]->d_name, "policy")) continue;
            snprintf(t[count].dir, sizeof(t[count].dir), CPUFREQ "/%.16s", p[i]->d_name);
            t[count].name = "scaling_governor";
            if (get(t[count].dir, t[count].name, t[count].old, sizeof(t[count].old))) count++;
        }
        list_free(p, n);
    } else if (strcmp(mode, "--turbo") == 0) {
        /* no_turbo means the opposite of boost. */
        static const char *const where[][2] = { { "devices/system/cpu/intel_pstate", "no_turbo" }, { CPUFREQ, "boost" } };
        for (int i = 0; i < 2 && !count; i++) {
            snprintf(t[0].dir, sizeof(t[0].dir), "%s", where[i][0]);
            t[0].name = where[i][1];
            count = get(t[0].dir, t[0].name, t[0].old, sizeof(t[0].old));
        }
    } else {
        snprintf(t[0].dir, sizeof(t[0].dir), "module/pcie_aspm/parameters");
        t[0].name = "policy";
        count = aspm_state(t[0].old, sizeof(t[0].old));
    }
    *out = t;
    return count;
}

static int confine(const struct target *t, int count) {
    char(*paths)[256] = calloc((size_t)count + 1, sizeof(*paths));
    struct ula_landlock_rule *rules = calloc((size_t)count + 5, sizeof(*rules));
    if (!paths || !rules) return -1;
    static const char *const readable[] = { "class", "devices", "firmware/acpi", "module/pcie_aspm/parameters" };
    static char rpaths[4][256];
    size_t k = 0;
    for (int i = 0; i < 4; i++) {
        snprintf(rpaths[i], sizeof(rpaths[i]), "%s/%s", sys_root, readable[i]);
        rules[k++] = (struct ula_landlock_rule){ rpaths[i], ula_ll_ro_mask(), 1 };
    }
    for (int i = 0; i < count; i++) {
        snprintf(paths[i], sizeof(paths[i]), "%s/%s/%s", sys_root, t[i].dir, t[i].name);
        rules[k++] = (struct ula_landlock_rule){ paths[i], ula_ll_rw_mask(), 0 };
    }
    int rc = ula_sandbox_apply_landlock(rules, k);
    free(rules);
    free(paths);
    if (rc != 0 || (count == 0 && ula_sandbox_files_read_only() != 0) ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        fprintf(stderr, "SANDBOX_DENY: cannot confine the helper\n");
        return -1;
    }
    return 0;
}

static int change(const char *mode, const char *value, struct target *t, int count) {
    const char *what = mode + 2;
    const char *raw = value;
    int inverted = strcmp(t[0].name, "no_turbo") == 0;
    if (inverted) raw = value[0] == '1' ? "0" : "1";

    /* Open everything with the capability, then write without it. */
    if (ula_sandbox_set_effective_caps(1ULL << CAP_DAC_OVERRIDE) != 0) return ULA_EXIT_UNAVAIL;
    int failed = 0, err = 0;
    for (int i = 0; i < count; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s/%s", sys_root, t[i].dir, t[i].name);
        t[i].fd = open(path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
        if (t[i].fd < 0 && !failed) {
            failed = 1;
            err = errno;
        }
    }
    if (ula_sandbox_keep_only_caps(0) != 0) return ULA_EXIT_UNAVAIL;
    if (failed) {
        fprintf(stderr, "PWR_ERROR %s: cannot open the setting: %s\n", what, strerror(err));
        return err == EACCES || err == EPERM ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
    }
    int done = 0;
    while (done < count && put(t[done].fd, raw) == 0) done++;
    if (done < count) {
        err = errno;
        int restored = 1;
        for (int i = 0; i < done; i++) restored &= put(t[i].fd, t[i].old) == 0;
        fprintf(stderr, "PWR_ERROR %s: the kernel refused \"%s\": %s%s\n", what, value, strerror(err),
                !done ? "" : restored ? "; the old values are back" : "; WARN: some CPUs keep the new value");
        char have[160];
        if (strcmp(mode, "--governor") == 0 && get(t[done].dir, "scaling_available_governors", have, sizeof(have)))
            fprintf(stderr, "available: %s\n", have);
        if (strcmp(mode, "--governor") != 0) fprintf(stderr, "The firmware has probably fixed this setting (look in the BIOS setup)\n");
        return ULA_EXIT_ERR;
    }

    /* Read back: some drivers accept a value and keep the old one. */
    int same = 1, mixed = 0;
    char now[64];
    for (int i = 0; i < count; i++) {
        int ok = strcmp(mode, "--aspm") == 0 ? aspm_state(now, sizeof(now)) : get(t[i].dir, t[i].name, now, sizeof(now));
        same &= ok && strcmp(now, raw) == 0;
        mixed |= strcmp(t[i].old, t[0].old) != 0;
    }
    if (!same) {
        fprintf(stderr, "PWR_ERROR %s: written, but the kernel did not take it over\n", what);
        return ULA_EXIT_ERR;
    }
    const char *old = t[0].old;
    if (inverted) old = old[0] == '1' ? "0" : "1";
    printf("PWR_SET %s old=%s new=%s", what, mixed ? "mixed" : old, value);
    if (strcmp(mode, "--governor") == 0) printf(" cpu_policies=%d", count);
    printf(" until=reboot\n");
    if (!mixed && strcmp(old, value) != 0) printf("undo: ula-power-thermal %s %s\n", mode, old);
    return ULA_EXIT_OK;
}

/* ---- main ------------------------------------------------------------------ */

static int allowed(const char *mode, const char *value) {
    static const char *const governors[] = { "performance", "schedutil", "powersave", "ondemand", "conservative", NULL };
    static const char *const turbo[] = { "0", "1", NULL };
    static const char *const aspm[] = { "default", "performance", "powersave", "powersupersave", NULL };
    const char *const *l = strcmp(mode, "--governor") == 0 ? governors : strcmp(mode, "--turbo") == 0 ? turbo : strcmp(mode, "--aspm") == 0 ? aspm : NULL;
    for (; l && *l; l++) {
        if (strcmp(*l, value) == 0) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "";
    int set = argc == 3 && allowed(mode, argv[2]);
    int read_only = argc == 2 && (strcmp(mode, "--thermal") == 0 || strcmp(mode, "--battery") == 0);

    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(set ? 1ULL << CAP_DAC_OVERRIDE : 0) != 0 ||
        ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (!set && !read_only) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    struct target *t = NULL;
    int count = set ? find_targets(mode, &t) : 0;
    if (set && count == 0) {
        fprintf(stderr, "UNAVAILABLE: this machine has no %s setting\n", mode + 2);
        return ULA_EXIT_UNAVAIL;
    }
    if (confine(t, count) != 0) return ULA_EXIT_UNAVAIL;
    int rc = set ? change(mode, argv[2], t, count) : strcmp(mode, "--thermal") == 0 ? thermal() : battery();
    free(t);
    return fflush(stdout) == 0 ? rc : ULA_EXIT_ERR;
}
