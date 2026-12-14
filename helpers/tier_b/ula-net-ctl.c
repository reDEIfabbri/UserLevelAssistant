#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <linux/capability.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-net-ctl (link-up|link-down|wifi-scan|ethtool-info) <iface> [--dry-run]\n"
        "  ula-net-ctl sysctl-test <whitelisted-key> <value> [--dry-run]\n");
}

static int is_whitelisted_sysctl(const char *k) {
    if (strcmp(k, "net.ipv4.ip_forward") == 0 ||
        strcmp(k, "net.ipv4.tcp_mtu_probing") == 0 ||
        strcmp(k, "net.core.rmem_max") == 0 ||
        strcmp(k, "net.core.wmem_max") == 0) {
        return 1;
    }
    return 0;
}

static int is_denied_net_action(const char *s) {
    return strcasestr(s, "nft") != NULL ||
           strcasestr(s, "iptables") != NULL ||
           strcasestr(s, "netfilter") != NULL ||
           strcasestr(s, "wireguard") != NULL ||
           strcasestr(s, "tunnel") != NULL;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *sub = argv[1];
    if (is_denied_net_action(sub)) {
        fprintf(stderr, "SECURITY_DENY: netfilter/tunnel action '%s' blocked\n", sub);
        return ULA_EXIT_POLICY;
    }

    int dry_run = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dry-run") == 0) dry_run = 1;
    }

    if (strcmp(sub, "sysctl-test") == 0) {
        if (argc < 4) return ULA_EXIT_USAGE;
        const char *key = argv[2];
        const char *val = argv[3];
        if (!is_whitelisted_sysctl(key)) {
            fprintf(stderr, "SECURITY_DENY: sysctl '%s' is not whitelisted\n", key);
            return ULA_EXIT_POLICY;
        }
        for (const char *p = val; *p; p++) {
            if (*p < '0' || *p > '9') return ULA_EXIT_USAGE;
        }
    } else if (strcmp(sub, "link-up") == 0 || strcmp(sub, "link-down") == 0 ||
               strcmp(sub, "wifi-scan") == 0 || strcmp(sub, "ethtool-info") == 0) {
        if (!ula_validate_iface(argv[2])) return ULA_EXIT_USAGE;
        if (strcmp(argv[2], "lo") == 0 && strcmp(sub, "link-down") == 0) {
            return ULA_EXIT_POLICY;
        }
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    if (ula_sandbox_keep_only_caps(1ULL << CAP_NET_ADMIN) != 0) {

        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");

        return ULA_EXIT_UNAVAIL;

    }

    struct ula_landlock_rule rules[] = {
        { "/sys/class/net", ula_ll_ro_mask(), 0 },
        /* /sys/class/net/<iface> links into /sys/devices; Landlock checks the resolved path */
        { "/sys/devices", ula_ll_ro_mask(), 1 },
        { "/proc/sys/net/ipv4", ula_ll_rw_mask(), 1 },
        { "/proc/sys/net/core", ula_ll_rw_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    /* Block AF_INET/AF_INET6 and execve; permit AF_NETLINK (route/generic) & AF_UNIX */
    if (ula_sandbox_install_seccomp(
            ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL |
            ULA_SECCOMP_ALLOW_NETLINK | ULA_SECCOMP_ALLOW_UNIX) != 0) {
        return ULA_EXIT_ERR;
    }

    if (dry_run) {
        printf("NET_CTL_DRYRUN sub=%s target=%s\n", sub, argv[2]);
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "ethtool-info") == 0) {
        char oper_path[128], oper[64] = "unknown";
        snprintf(oper_path, sizeof(oper_path), "/sys/class/net/%s/operstate", argv[2]);
        FILE *f = fopen(oper_path, "r");
        if (!f) {
            fprintf(stderr, "cannot read %s: %s\n", oper_path, strerror(errno));
            return ULA_EXIT_ERR;
        }
        if (fgets(oper, sizeof(oper), f)) {
            size_t l = strlen(oper);
            if (l > 0 && oper[l - 1] == '\n') oper[l - 1] = '\0';
        }
        fclose(f);
        printf("ETHTOOL iface=%s operstate=%s\n", argv[2], oper);
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "link-up") == 0 || strcmp(sub, "link-down") == 0) {
        int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
        if (fd < 0) return ULA_EXIT_ERR;
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        snprintf(ifr.ifr_name, IFNAMSIZ, "%s", argv[2]);
        if (ioctl(fd, SIOCGIFFLAGS, &ifr) != 0) {
            close(fd);
            return ULA_EXIT_ERR;
        }
        if (strcmp(sub, "link-up") == 0) ifr.ifr_flags |= IFF_UP;
        else ifr.ifr_flags &= ~IFF_UP;
        if (ioctl(fd, SIOCSIFFLAGS, &ifr) != 0) {
            int err = errno;
            close(fd);
            return (err == EPERM || err == EACCES) ? ULA_EXIT_UNAVAIL : ULA_EXIT_ERR;
        }
        close(fd);
        printf("NET_OK action=%s iface=%s\n", sub, argv[2]);
        return ULA_EXIT_OK;
    }

    /* wifi-scan and sysctl-test pass validation (and --dry-run) but are not
     * implemented: never report a success that did not happen. */
    fprintf(stderr, "UNAVAILABLE: '%s' is not implemented yet\n", sub);
    return ULA_EXIT_UNAVAIL;
}
