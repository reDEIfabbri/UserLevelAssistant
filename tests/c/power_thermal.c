/* ula-power-thermal on a made-up sysfs: values are read correctly, serial
 * numbers stay out, a refused setting puts the old values back, and only the
 * files of the chosen setting can be written.
 * Argument: an empty scratch directory. Exit 0 = as specified. */
#define _GNU_SOURCE
#include <sys/types.h>
#include <unistd.h>
static int refuse_at = -1, writes;
static ssize_t sysfs_pwrite(int fd, const void *s, size_t n, off_t at);
#define pwrite sysfs_pwrite
#define main ula_power_thermal_main
#include "../../helpers/tier_b/ula-power-thermal.c"
#undef main
#undef pwrite
#include <sys/stat.h>

/* A write to a sysfs file replaces its value, and the kernel can refuse it. */
static ssize_t sysfs_pwrite(int fd, const void *s, size_t n, off_t at) {
    if (writes++ == refuse_at) {
        errno = EINVAL;
        return -1;
    }
    return ftruncate(fd, 0) == 0 ? pwrite(fd, s, n, at) : -1;
}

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
static void check(int ok, const char *what) {
    if (ok) return;
    fprintf(stderr, "FAIL: %s\n", what);
    bad = 1;
}
static void file(const char *name, const char *text) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", sys_root, name);
    for (char *p = path + strlen(sys_root) + 1; (p = strchr(p, '/')); p++) {
        *p = '\0';
        if (mkdir(path, 0700) != 0 && errno != EEXIST) exit(2);
        *p = '/';
    }
    FILE *f = fopen(path, "w");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) exit(2);
}
static int is(const char *dir, const char *name, const char *value) {
    char v[64];
    return get(dir, name, v, sizeof(v)) && strcmp(v, value) == 0;
}
static int run(const char *mode, const char *value) {
    struct target *t;
    int n = find_targets(mode, &t);
    int rc = n ? change(mode, value, t, n) : ULA_EXIT_UNAVAIL;
    for (int i = 0; i < n; i++) if (t[i].fd > 0) close(t[i].fd);
    free(t);
    return rc;
}

#define CPU "devices/system/cpu/"
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    sys_root = argv[1];
    FILE *saved;

    check(thermal() == ULA_EXIT_UNAVAIL && battery() == ULA_EXIT_UNAVAIL && run("--governor", "performance") == ULA_EXIT_UNAVAIL, "an empty machine is unavailable");

    file("class/hwmon/hwmon3/name", "coretemp\n");
    file("class/hwmon/hwmon3/temp1_input", "97000\n");
    file("class/hwmon/hwmon3/temp1_label", "Package id 0\n");
    file("class/hwmon/hwmon3/temp1_crit", "100000\n");
    file("class/hwmon/hwmon3/temp2_input", "61000\n");
    file("class/hwmon/hwmon3/temp3_input", "-273000\n"); /* not connected */
    file("class/hwmon/hwmon3/fan1_input", "4200\n");
    file("class/thermal/thermal_zone0/type", "x86\x1b_pkg\"temp\n");
    file("class/thermal/thermal_zone0/temp", "45000\n");
    file("class/thermal/thermal_zone0/trip_point_0_type", "critical\n");
    file("class/thermal/thermal_zone0/trip_point_0_temp", "105000\n");
    file("class/powercap/intel-rapl:0/name", "package-0\n");
    file("class/powercap/intel-rapl:0/constraint_0_name", "long_term\n");
    file("class/powercap/intel-rapl:0/constraint_0_power_limit_uw", "25000000\n");
    file("class/powercap/intel-rapl:0:0/name", "core\n");
    file(CPU "cpu0/thermal_throttle/package_throttle_count", "7\n");
    file(CPU "cpu10/thermal_throttle/core_throttle_count", "12\n");
    file(CPU "cpu10/thermal_throttle/core_throttle_total_time_ms", "340\n");
    file("module/pcie_aspm/parameters/policy", "[default] performance powersave powersupersave \n");
    for (int i = 0; i < 4; i++) {
        char p[80];
        static const char *const f[][2] = { { "scaling_governor", "powersave\n" }, { "scaling_driver", "intel_pstate\n" }, { "scaling_cur_freq", "800000\n" }, { "scaling_max_freq", "2000000\n" }, { "cpuinfo_max_freq", "4000000\n" }, { "scaling_available_governors", "performance powersave\n" } };
        for (size_t k = 0; k < sizeof(f) / sizeof(f[0]); k++) {
            snprintf(p, sizeof(p), CPUFREQ "/policy%d/%s", i, f[k][0]);
            file(p, f[k][1]);
        }
    }
    file(CPU "intel_pstate/no_turbo", "1\n");
    saved = begin();
    int rc = thermal();
    end(saved);
    check(rc == ULA_EXIT_OK, "--thermal exit code");
    want("PWR_THERMAL pkg_temp=97C throttling=no throttled_cnt=12 throttled_ms=340 gov=powersave driver=intel_pstate turbo=off aspm=default\n", 1);
    want("TEMP chip=\"coretemp\" hottest=97C at=\"Package id 0\" sensors=2 crit=100C\n", 1);
    want("FAN chip=\"coretemp\" fan1=4200rpm\n", 1);
    want("ZONE type=\"x86?_pkg'temp\" temp=45C critical=105C\n", 1);
    want("CPU_FREQ now=800-800MHz allowed_max=2000MHz hardware_max=4000MHz\n", 1);
    want("POWER_LIMIT intel-rapl:0 name=\"package-0\" long_term=25.0W\n", 1);
    want("rapl:0:0", 0);
    want("NOTE throttled: the CPU slowed itself down 12 times", 1);
    want("WARN hot", 1);
    want("NOTE limited", 1);

    file("class/power_supply/BAT0/type", "Battery\n");
    file("class/power_supply/BAT0/status", "Discharging\n");
    file("class/power_supply/BAT0/serial_number", "SERIALMARK77\n");
    file("class/power_supply/BAT0/capacity", "41\n");
    file("class/power_supply/BAT0/charge_full", "2000000\n");
    file("class/power_supply/BAT0/charge_full_design", "4000000\n");
    file("class/power_supply/BAT0/charge_now", "1000000\n");
    file("class/power_supply/BAT0/current_now", "-500000\n");
    file("class/power_supply/BAT0/voltage_now", "12000000\n");
    file("class/power_supply/hid-mouse/type", "Battery\n");
    file("class/power_supply/hid-mouse/scope", "Device\n");
    file("class/power_supply/AC/type", "Mains\n");
    file("class/power_supply/AC/online", "0\n");
    saved = begin();
    rc = battery();
    end(saved);
    check(rc == ULA_EXIT_OK, "--battery exit code");
    want("BATTERY 1 status=\"Discharging\" charge=41% health=50% power=6.0W time_left=2.0h\n", 1);
    want("BATTERY 2 of=peripheral", 1);
    want("POWER_SOURCE type=Mains online=no\n", 1);
    want("WARN worn: battery 1 holds 50%", 1);
    want("SERIALMARK", 0);

    saved = begin();
    rc = run("--governor", "performance");
    end(saved);
    want("PWR_SET governor old=powersave new=performance cpu_policies=4 until=reboot\nundo: ula-power-thermal --governor powersave\n", 1);
    check(rc == ULA_EXIT_OK && is(CPUFREQ "/policy3", "scaling_governor", "performance"), "governor set everywhere");
    writes = 0;
    refuse_at = 2; /* the third CPU refuses */
    check(run("--governor", "powersave") == ULA_EXIT_ERR, "a refused governor is an error");
    refuse_at = -1;
    for (int i = 0; i < 4; i++) {
        char d[64];
        snprintf(d, sizeof(d), CPUFREQ "/policy%d", i);
        check(is(d, "scaling_governor", "performance"), "the old governor is back");
    }
    saved = begin();
    rc = run("--turbo", "1");
    end(saved);
    want("PWR_SET turbo old=0 new=1 until=reboot\nundo: ula-power-thermal --turbo 0\n", 1);
    check(rc == ULA_EXIT_OK && is(CPU "intel_pstate", "no_turbo", "0"), "turbo on is no_turbo=0");
    check(!allowed("--governor", "userspace") && !allowed("--turbo", "2") && !allowed("--aspm", "../policy") && !allowed("--msr", "0"), "values outside the lists");

    /* Confined for one setting: its files are writable, nothing else. */
    struct target *t;
    int n = find_targets("--governor", &t);
    char other[512], own[512];
    snprintf(other, sizeof(other), "%s/" CPUFREQ "/policy0/scaling_max_freq", sys_root);
    snprintf(own, sizeof(own), "%s/" CPUFREQ "/policy0/scaling_governor", sys_root);
    if (ula_sandbox_init_no_new_privs() != 0 || confine(t, n) != 0) return 2;
    check(open(own, O_WRONLY) >= 0, "the governor file is writable");
    check(open(other, O_WRONLY) < 0 && open(other, O_RDONLY) >= 0, "scaling_max_freq is read-only");
    check(open("/dev/cpu/0/msr", O_RDONLY) < 0 && open("/etc/passwd", O_RDONLY) < 0, "nothing outside sysfs");
    free(t);
    return bad;
}
