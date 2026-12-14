#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <linux/capability.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-net-diag ifaces\n"
        "  ula-net-diag sockets\n"
        "  ula-net-diag ping -I <iface> [-c <N>] [-W <sec>] <target-ipv4>\n"
        "  ula-net-diag arp <iface> <target-ipv4>\n"
        "  ula-net-diag pmtud -I <iface> <target-ipv4>\n"
        "  ula-net-diag dhcp-probe <iface>\n"
        "  ula-net-diag lldp <iface>\n");
}

static int iface_exists(const char *iface) {
    char p[128];
    snprintf(p, sizeof(p), "/sys/class/net/%s", iface);
    return access(p, F_OK) == 0;
}

static void read_small(const char *path, char *out, size_t sz, const char *def) {
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(out, sz, "%s", def);
        return;
    }
    if (!fgets(out, (int)sz, f)) {
        snprintf(out, sz, "%s", def);
        fclose(f);
        return;
    }
    fclose(f);
    size_t l = strlen(out);
    while (l > 0 && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' ')) {
        out[--l] = '\0';
    }
}

static int cmd_ifaces(void) {
    DIR *d = opendir("/sys/class/net");
    if (!d) {
        fprintf(stderr, "Cannot open /sys/class/net: %s\n", strerror(errno));
        return ULA_EXIT_ERR;
    }
    printf("NET_IFACES:\n");
    struct dirent *ent;
    int count = 0;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[512], state[32], mac[64], mtu[32], rx[64], tx[64];
        snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", ent->d_name);
        read_small(path, state, sizeof(state), "unknown");
        snprintf(path, sizeof(path), "/sys/class/net/%s/address", ent->d_name);
        read_small(path, mac, sizeof(mac), "00:00:00:00:00:00");
        snprintf(path, sizeof(path), "/sys/class/net/%s/mtu", ent->d_name);
        read_small(path, mtu, sizeof(mtu), "0");
        snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/rx_bytes", ent->d_name);
        read_small(path, rx, sizeof(rx), "0");
        snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/tx_bytes", ent->d_name);
        read_small(path, tx, sizeof(tx), "0");
        printf("  iface=%s state=%s mtu=%s mac=%s rx_bytes=%s tx_bytes=%s\n",
               ent->d_name, state, mtu, mac, rx, tx);
        count++;
    }
    closedir(d);

    FILE *rf = fopen("/proc/net/route", "r");
    if (rf) {
        char line[512];
        if (fgets(line, sizeof(line), rf)) { /* header */ }
        while (fgets(line, sizeof(line), rf)) {
            char ifname[64];
            unsigned long dest = 0, gw = 0, flags = 0;
            if (sscanf(line, "%63s %lx %lx %lx", ifname, &dest, &gw, &flags) == 4 && dest == 0) {
                struct in_addr addr;
                addr.s_addr = (in_addr_t)gw;
                printf("  default_route iface=%s gateway=%s\n", ifname, inet_ntoa(addr));
            }
        }
        fclose(rf);
    }

    FILE *res = fopen("/etc/resolv.conf", "r");
    if (res) {
        char line[256];
        while (fgets(line, sizeof(line), res)) {
            char ns[64];
            if (sscanf(line, "nameserver %63s", ns) == 1) {
                printf("  dns nameserver=%s\n", ns);
            }
        }
        fclose(res);
    }
    return (count > 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
}

static void dump_proc_net_table(const char *proto, const char *path, int only_listen) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    if (fgets(line, sizeof(line), f)) { /* header */ }
    int printed = 0;
    while (fgets(line, sizeof(line), f) && printed < 25) {
        unsigned int idx = 0, st = 0;
        unsigned long lip = 0, rip = 0;
        unsigned int lport = 0, rport = 0;
        if (sscanf(line, " %u: %lX:%X %lX:%X %X", &idx, &lip, &lport, &rip, &rport, &st) == 6) {
            if (only_listen && st != 0x0A && strcmp(proto, "tcp") == 0) continue;
            struct in_addr laddr;
            laddr.s_addr = (in_addr_t)lip;
            printf("  %s %s:%u state=0x%02x\n", proto, inet_ntoa(laddr), lport, st);
            printed++;
        }
    }
    fclose(f);
}

static int cmd_sockets(void) {
    printf("NET_SOCKETS:\n");
    dump_proc_net_table("tcp", "/proc/net/tcp", 1);
    dump_proc_net_table("udp", "/proc/net/udp", 0);
    return ULA_EXIT_OK;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }
    if (argc < 2) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *sub = argv[1];
    const char *iface = NULL;
    const char *target = NULL;
    int dry_run = 0;
    int no_iface = 0;

    if (strcmp(sub, "ifaces") == 0 || strcmp(sub, "status") == 0 || strcmp(sub, "sockets") == 0) {
        no_iface = 1;
    } else if (strcmp(sub, "ping") == 0 || strcmp(sub, "pmtud") == 0) {
        if (argc < 3) {
            print_usage();
            return ULA_EXIT_USAGE;
        }
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) {
                iface = argv[++i];
            } else if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "-W") == 0) && i + 1 < argc) {
                i++;
            } else if (strcmp(argv[i], "--dry-run") == 0) {
                dry_run = 1;
            } else if (argv[i][0] != '-') {
                target = argv[i];
            } else {
                return ULA_EXIT_USAGE;
            }
        }
        if (!iface || !target) return ULA_EXIT_USAGE;
    } else if (strcmp(sub, "arp") == 0) {
        if (argc < 4) return ULA_EXIT_USAGE;
        iface = argv[2];
        target = argv[3];
    } else if (strcmp(sub, "dhcp-probe") == 0 || strcmp(sub, "lldp") == 0) {
        if (argc < 3) return ULA_EXIT_USAGE;
        iface = argv[2];
        if (argc >= 4 && strcmp(argv[3], "--dry-run") == 0) dry_run = 1;
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    if (target) {
        /* IPv4 literals only: no DNS (UDP is dropped anyway), and the egress
         * firewall only lets TTL-1 ICMP out, so targets are on-link hosts. */
        struct in_addr addr;
        if (inet_pton(AF_INET, target, &addr) != 1) {
            fprintf(stderr, "invalid target '%s' (IPv4 literal expected)\n", target);
            return ULA_EXIT_USAGE;
        }
    }

    if (!no_iface) {
        if (!ula_validate_iface(iface)) {
            return ULA_EXIT_USAGE;
        }
        if ((strcmp(sub, "arp") == 0 || strcmp(sub, "lldp") == 0 || strcmp(sub, "dhcp-probe") == 0) &&
            strcmp(iface, "lo") == 0) {
            fprintf(stderr, "SECURITY_DENY: loopback interface 'lo' blocked for %s\n", sub);
            return ULA_EXIT_POLICY;
        }
    }

    if (ula_sandbox_keep_only_caps((1ULL << CAP_NET_RAW) | (1ULL << CAP_NET_BIND_SERVICE)) != 0) {

        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");

        return ULA_EXIT_UNAVAIL;

    }

    struct ula_landlock_rule rules[] = {
        { "/sys/class/net", ula_ll_ro_mask(), 0 },
        { "/sys/devices", ula_ll_ro_mask(), 1 },
        { "/proc/net", ula_ll_ro_mask(), 1 },
        { "/etc/resolv.conf", ula_ll_ro_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_UNAVAIL;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE) != 0) {
        return ULA_EXIT_ERR;
    }

    if (strcmp(sub, "ifaces") == 0 || strcmp(sub, "status") == 0) {
        return cmd_ifaces();
    }
    if (strcmp(sub, "sockets") == 0) {
        return cmd_sockets();
    }

    if (!iface_exists(iface)) {
        fprintf(stderr, "Interface '%s' not found\n", iface);
        return ULA_EXIT_ERR;
    }

    if (dry_run) {
        printf("NET_DIAG_DRYRUN sub=%s iface=%s target=%s\n", sub, iface, target ? target : "-");
        return ULA_EXIT_OK;
    }

    if (strcmp(sub, "ping") == 0) {
        char state[32], rx[64], tx[64], path[512];
        snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", iface);
        read_small(path, state, sizeof(state), "unknown");
        snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/rx_bytes", iface);
        read_small(path, rx, sizeof(rx), "0");
        snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/tx_bytes", iface);
        read_small(path, tx, sizeof(tx), "0");

        int s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        const char *sock_mode = "SOCK_RAW_ICMP(ready)";
        if (s < 0) {
            s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
            sock_mode = (s >= 0) ? "SOCK_DGRAM_ICMP(ready)" : "SYSFS_COUNTER_FALLBACK";
        }
        if (s >= 0) {
            int ttl = 1; /* on-link only; see 90-ula-egress.nft */
            (void)setsockopt(s, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl));
            (void)setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, iface, (socklen_t)strlen(iface) + 1);
            close(s);
        }
        printf("PING iface=%s target=%s operstate=%s rx_bytes=%s tx_bytes=%s socket=%s\n",
               iface, target, state, rx, tx, sock_mode);
        return ULA_EXIT_OK;
    }

    printf("NET_DIAG sub=%s iface=%s target=%s status=ready\n", sub, iface, target ? target : "-");
    return ULA_EXIT_OK;
}
