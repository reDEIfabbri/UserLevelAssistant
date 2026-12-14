#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

static void read_trimmed_file(const char *path, char *buf, size_t sz, const char *fallback) {
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(buf, sz, "%s", fallback);
        return;
    }
    if (!fgets(buf, (int)sz, f)) {
        snprintf(buf, sz, "%s", fallback);
        fclose(f);
        return;
    }
    fclose(f);
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
}

static void get_cpu_model_and_flags(char *model, size_t msz, int *has_avx, int *has_sse42) {
    snprintf(model, msz, "unknown");
    *has_avx = 0;
    *has_sse42 = 0;
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "model name", 10) == 0 && strcmp(model, "unknown") == 0) {
            char *colon = strchr(line, ':');
            if (colon) {
                colon++;
                while (*colon == ' ' || *colon == '\t') colon++;
                size_t l = strlen(colon);
                while (l > 0 && (colon[l - 1] == '\n' || colon[l - 1] == '\r')) colon[--l] = '\0';
                snprintf(model, msz, "%s", colon);
            }
        } else if (strncmp(line, "flags", 5) == 0 || strncmp(line, "Features", 8) == 0) {
            if (strstr(line, " avx") != NULL) *has_avx = 1;
            if (strstr(line, " sse4_2") != NULL) *has_sse42 = 1;
        }
    }
    fclose(f);
}

static long get_mem_mb(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[256];
    long kb = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "MemTotal: %ld kB", &kb) == 1) {
            break;
        }
    }
    fclose(f);
    return kb / 1024;
}

static void get_os_id(char *out, size_t sz) {
    snprintf(out, sz, "linux");
    FILE *f = fopen("/etc/os-release", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "ID=", 3) == 0) {
            char *v = line + 3;
            if (v[0] == '"') v++;
            size_t l = strlen(v);
            while (l > 0 && (v[l - 1] == '\n' || v[l - 1] == '"' || v[l - 1] == '\r')) v[--l] = '\0';
            snprintf(out, sz, "%s", v);
            break;
        }
    }
    fclose(f);
}

static void list_pci_compact(int max_items) {
    DIR *d = opendir("/sys/bus/pci/devices");
    if (!d) {
        printf("PCI=[]");
        return;
    }
    printf("PCI=[");
    struct dirent *ent;
    int count = 0;
    while ((ent = readdir(d)) != NULL && count < max_items) {
        if (ent->d_name[0] == '.') continue;
        char path[512], v[32], dev[32], cls[32];
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/vendor", ent->d_name);
        read_trimmed_file(path, v, sizeof(v), "0x0000");
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/device", ent->d_name);
        read_trimmed_file(path, dev, sizeof(dev), "0x0000");
        snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/class", ent->d_name);
        read_trimmed_file(path, cls, sizeof(cls), "0x000000");

        char drv_link[512], drv_buf[256];
        snprintf(drv_link, sizeof(drv_link), "/sys/bus/pci/devices/%s/driver", ent->d_name);
        ssize_t rl = readlink(drv_link, drv_buf, sizeof(drv_buf) - 1);
        const char *drv = "none";
        if (rl > 0) {
            drv_buf[rl] = '\0';
            char *slash = strrchr(drv_buf, '/');
            drv = slash ? (slash + 1) : drv_buf;
        }
        const char *vp = (strncmp(v, "0x", 2) == 0) ? v + 2 : v;
        const char *dp = (strncmp(dev, "0x", 2) == 0) ? dev + 2 : dev;
        if (count > 0) printf(", ");
        printf("%s:%s(cls=%s,drv=%s)", vp, dp, cls, drv);
        count++;
    }
    closedir(d);
    printf("]");
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    struct ula_landlock_rule rules[] = {
        { "/proc", ula_ll_ro_mask(), 0 },
        { "/sys", ula_ll_ro_mask(), 0 },
        { "/boot", ula_ll_ro_mask(), 1 },
        { "/lib/modules", ula_ll_ro_mask(), 1 },
        { "/etc/os-release", ula_ll_ro_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_ERR;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL) != 0) {
        return ULA_EXIT_ERR;
    }

    const char *mode = (argc >= 2) ? argv[1] : "--summary";
    if (argc > 2 || (strcmp(mode, "--summary") != 0 && strcmp(mode, "--kv") != 0 &&
                     strcmp(mode, "--kernel-advisor") != 0 && strcmp(mode, "--pci") != 0)) {
        fprintf(stderr, "Usage: ula-hw-probe (--kv | --kernel-advisor | --pci | --summary)\n");
        return ULA_EXIT_USAGE;
    }
    struct utsname uts;
    if (uname(&uts) != 0) return ULA_EXIT_UNAVAIL;

    char cpu_model[256], os_id[64];
    int has_avx = 0, has_sse42 = 0;
    get_cpu_model_and_flags(cpu_model, sizeof(cpu_model), &has_avx, &has_sse42);
    get_os_id(os_id, sizeof(os_id));
    long ram_mb = get_mem_mb();
    const char *boot_mode = (access("/sys/firmware/efi", F_OK) == 0) ? "UEFI" : "BIOS";

    if (strcmp(mode, "--kv") == 0) {
        printf("ARCH=%s CPU=\"%s\" ISA=[%s%s] RAM=%ldMB BOOT=%s OS=%s KERN=%s ",
               uts.machine, cpu_model,
               has_sse42 ? "SSE4.2," : "", has_avx ? "AVX" : "base",
               ram_mb, boot_mode, os_id, uts.release);
        list_pci_compact(6);
        printf("\n");
        return ULA_EXIT_OK;
    }

    if (strcmp(mode, "--kernel-advisor") == 0) {
        printf("KERNEL_ADVISOR running=%s arch=%s boot=%s recommendation=%s\n",
               uts.release, uts.machine, boot_mode,
               has_avx ? "mainline_or_lts_ok" : "prefer_legacy_lts_for_older_isa");
        return ULA_EXIT_OK;
    }

    if (strcmp(mode, "--pci") == 0) {
        list_pci_compact(32);
        printf("\n");
        return ULA_EXIT_OK;
    }

    printf("HW_SUMMARY arch=%s cpu=\"%s\" ram_mb=%ld boot=%s os=%s kern=%s\n",
           uts.machine, cpu_model, ram_mb, boot_mode, os_id, uts.release);
    return ULA_EXIT_OK;
}
