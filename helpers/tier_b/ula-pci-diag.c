#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr, "Usage: ula-pci-diag (--device <NNNN:NN:NN.N> [--aspm|--aer] | --all)\n");
}

static int inspect_pci_bdf(const char *bdf) {
    char cfg_path[256];
    snprintf(cfg_path, sizeof(cfg_path), "/sys/bus/pci/devices/%s/config", bdf);
    /* The kernel returns more than the 64-byte header only if the file was
     * opened with CAP_SYS_ADMIN (it checks the opener's credentials), so
     * the capability is effective for this open() alone, then dropped
     * before any data is read or parsed. */
    if (ula_sandbox_set_effective_caps(1ULL << CAP_SYS_ADMIN) != 0) return ULA_EXIT_UNAVAIL;
    int fd = open(cfg_path, O_RDONLY | O_CLOEXEC);
    int open_errno = errno;
    if (ula_sandbox_set_effective_caps(0) != 0) {
        if (fd >= 0) close(fd);
        return ULA_EXIT_UNAVAIL;
    }
    errno = open_errno;
    if (fd < 0) {
        fprintf(stderr, "Cannot open %s RO: %s\n", cfg_path, strerror(errno));
        return (errno == ENOENT) ? ULA_EXIT_ERR : ULA_EXIT_UNAVAIL;
    }

    uint8_t cfg[4096];
    memset(cfg, 0, sizeof(cfg));
    ssize_t n = read(fd, cfg, sizeof(cfg));
    close(fd);
    if (n < 64) {
        fprintf(stderr, "Short PCI config read (%zd bytes)\n", n);
        return ULA_EXIT_ERR;
    }

    uint16_t vendor = (uint16_t)(cfg[0] | (cfg[1] << 8));
    uint16_t device = (uint16_t)(cfg[2] | (cfg[3] << 8));
    uint8_t  rev    = cfg[8];
    const char *ext_note = (n >= 4096) ? "4096B(ext)" : (n >= 256) ? "256B(std; extended space needs cap_sys_admin)" : "64B(header only; install cap_sys_admin for more)";

    /* Walk standard PCI capabilities to find PCIe capability (ID 0x10) */
    int pcie_cap = -1;
    if ((cfg[6] & 0x10) != 0) {
        uint8_t ptr = cfg[0x34] & 0xFC;
        int guard = 0;
        while (ptr >= 0x40 && ptr < 0xFC && guard++ < 48) {
            if (cfg[ptr] == 0x10) {
                pcie_cap = ptr;
                break;
            }
            ptr = cfg[ptr + 1] & 0xFC;
        }
    }

    if (pcie_cap > 0 && pcie_cap + 0x12 < n) {
        uint16_t lnk_ctl = (uint16_t)(cfg[pcie_cap + 0x10] | (cfg[pcie_cap + 0x11] << 8));
        uint16_t lnk_sta = (uint16_t)(cfg[pcie_cap + 0x12] | (cfg[pcie_cap + 0x13] << 8));
        unsigned aspm = lnk_ctl & 0x03U;
        unsigned speed = lnk_sta & 0x0FU;
        unsigned width = (lnk_sta >> 4) & 0x3FU;
        const char *aspm_str = (aspm == 0) ? "Disabled" :
                               (aspm == 1) ? "L0s" :
                               (aspm == 2) ? "L1" : "L0s+L1";
        printf("PCI %s [%04x:%04x] rev=0x%02x cfg=%s gen=%u width=x%u ASPM=%s\n",
               bdf, vendor, device, rev, ext_note, speed, width, aspm_str);
    } else {
        printf("PCI %s [%04x:%04x] rev=0x%02x cfg=%s pcie_cap=none\n",
               bdf, vendor, device, rev, ext_note);
    }
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *bdf = NULL;
    int all = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--device") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            bdf = argv[++i];
            if (strstr(bdf, "/dev/mem") != NULL || strstr(bdf, "/dev/kmem") != NULL ||
                ula_has_path_traversal(bdf)) {
                fprintf(stderr, "SECURITY_DENY: raw memory or path traversal rejected\n");
                return ULA_EXIT_POLICY;
            }
            if (!ula_validate_bdf(bdf)) {
                fprintf(stderr, "Invalid PCI BDF '%s' (expected NNNN:NN:NN.N)\n", bdf);
                return ULA_EXIT_USAGE;
            }
        } else if (strcmp(argv[i], "--all") == 0) {
            all = 1;
        } else if (strcmp(argv[i], "--aspm") == 0 || strcmp(argv[i], "--aer") == 0) {
            continue;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (!bdf && !all) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    /* Keep CAP_SYS_ADMIN permitted but not effective; inspect_pci_bdf
     * raises it only around open(). seccomp below is installed first and
     * denies what the capability would otherwise unlock. */
    if (ula_sandbox_keep_only_caps(1ULL << CAP_SYS_ADMIN) != 0 || ula_sandbox_set_effective_caps(0) != 0) {
        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");
        return ULA_EXIT_UNAVAIL;
    }

    struct ula_landlock_rule rules[] = {
        { "/sys/bus/pci/devices", ula_ll_ro_mask(), 0 },
        { "/sys/devices", ula_ll_ro_mask(), 0 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL |
                                    ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0) {
        return ULA_EXIT_ERR;
    }

    if (bdf) {
        return inspect_pci_bdf(bdf);
    }

    DIR *d = opendir("/sys/bus/pci/devices");
    if (!d) return ULA_EXIT_UNAVAIL;
    struct dirent *ent;
    int seen = 0;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        if (ula_validate_bdf(ent->d_name)) {
            (void)inspect_pci_bdf(ent->d_name);
            seen++;
        }
    }
    closedir(d);
    return (seen > 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
}
