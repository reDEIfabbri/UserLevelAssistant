#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/seccomp.h>
#include <net/if_arp.h>
#include <netpacket/packet.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/syscall.h>
#include <linux/capability.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-net-diag ifaces\n"
        "  ula-net-diag sockets\n"
        "  ula-net-diag sandbox-check\n"
        "  ula-net-diag ping -I <iface> [-c <N>] [-W <sec>] <target-ipv4>\n"
        "  ula-net-diag arp <iface> <target-ipv4>\n"
        "  ula-net-diag pmtud -I <iface> <target-ipv4>\n"
        "  ula-net-diag dhcp-probe <iface> [--timeout <1..10>]\n"
        "  ula-net-diag lldp <iface> [--timeout <5..65>]\n");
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

static uint16_t icmp_checksum(const unsigned char *b, size_t n) {
    uint32_t sum = 0;
    for (size_t i = 0; i + 1 < n; i += 2) sum += (uint32_t)((b[i] << 8) | b[i + 1]);
    if (n & 1) sum += (uint32_t)(b[n - 1] << 8);
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (uint16_t)~sum;
}

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* ICMP echo with TTL 1: only on-link hosts and the gateway can answer, and the
 * egress firewall drops any other worker ICMP (see 90-ula-egress.nft). */
static int cmd_ping(const char *iface, const char *target, int count, int wait_s) {
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    if (inet_pton(AF_INET, target, &dst.sin_addr) != 1) return ULA_EXIT_USAGE;

    int raw = 0;
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP); /* net.ipv4.ping_group_range */
    if (s < 0) {
        s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);  /* needs cap_net_raw */
        raw = 1;
    }
    if (s < 0) {
        fprintf(stderr, "UNAVAILABLE: no ICMP socket (%s): ping_group_range excludes this user and cap_net_raw is not set\n",
                strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    int ttl = 1;
    if (setsockopt(s, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl)) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, iface, (socklen_t)strlen(iface) + 1) != 0) {
        fprintf(stderr, "cannot bind ICMP socket to %s: %s\n", iface, strerror(errno));
        close(s);
        return ULA_EXIT_ERR;
    }

    uint16_t ident = (uint16_t)(getpid() & 0xffff); /* the kernel picks it for datagram sockets */
    int tx = 0, rx = 0;
    double rtt_sum = 0.0;
    for (int seq = 1; seq <= count; seq++) {
        unsigned char pkt[16] = { 8, 0, 0, 0, (unsigned char)(ident >> 8), (unsigned char)ident,
                                  (unsigned char)(seq >> 8), (unsigned char)seq };
        uint16_t ck = icmp_checksum(pkt, sizeof(pkt));
        pkt[2] = (unsigned char)(ck >> 8);
        pkt[3] = (unsigned char)ck;
        double t0 = now_ms();
        if (sendto(s, pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst)) < 0) {
            fprintf(stderr, "send failed: %s\n", strerror(errno));
            break;
        }
        tx++;
        for (;;) {
            int left = wait_s * 1000 - (int)(now_ms() - t0);
            if (left <= 0) break;
            struct pollfd pfd = { s, POLLIN, 0 };
            if (poll(&pfd, 1, left) <= 0) break;
            unsigned char buf[512];
            struct sockaddr_in from;
            socklen_t fl = sizeof(from);
            ssize_t n = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) break;
            size_t off = 0;
            if (raw) off = (size_t)(buf[0] & 0x0f) * 4; /* skip the IP header */
            if ((size_t)n < off + 8 || from.sin_addr.s_addr != dst.sin_addr.s_addr) continue;
            unsigned char *ic = buf + off;
            int rseq = (ic[6] << 8) | ic[7];
            if (ic[0] == 0 && rseq == seq) {
                rx++;
                rtt_sum += now_ms() - t0;
                break;
            }
        }
    }
    close(s);
    if (rx > 0) {
        printf("PING iface=%s target=%s ttl=1 tx=%d rx=%d rtt_ms=%.1f\n", iface, target, tx, rx, rtt_sum / rx);
        return ULA_EXIT_OK;
    }
    printf("PING iface=%s target=%s ttl=1 tx=%d rx=0 note=\"no reply; TTL 1 only reaches hosts on this link and the gateway\"\n",
           iface, target, tx);
    return ULA_EXIT_ERR;
}

static int install_stage2_seccomp(int listen_only, int sock);

/* One DF echo of `size` bytes (IP header included). 1 = reply, 0 = none,
 * -1 = the kernel refused the size (EMSGSIZE: above the interface MTU). */
static int pmtud_probe(int s, int raw, const struct sockaddr_in *dst, int size, uint16_t seq,
                       int tries, int wait_ms) {
    static unsigned char pkt[65536], buf[65536 + 64];
    size_t icmp_len = (size_t)size - 20; /* 20-byte IPv4 header, no options */
    memset(pkt, 0, icmp_len);
    pkt[0] = 8;
    pkt[6] = (unsigned char)(seq >> 8);
    pkt[7] = (unsigned char)seq;
    for (size_t i = 8; i < icmp_len; i++) pkt[i] = (unsigned char)i;
    uint16_t ck = icmp_checksum(pkt, icmp_len);
    pkt[2] = (unsigned char)(ck >> 8);
    pkt[3] = (unsigned char)ck;
    for (int t = 0; t < tries; t++) {
        double t0 = now_ms();
        if (sendto(s, pkt, icmp_len, 0, (const struct sockaddr *)dst, sizeof(*dst)) < 0) {
            if (errno == EMSGSIZE) return -1;
            /* ENOBUFS etc.: the frame was dropped on the way out, like a lost probe */
        }
        for (;;) {
            int left = wait_ms - (int)(now_ms() - t0);
            if (left <= 0) break;
            struct pollfd pfd = { s, POLLIN, 0 };
            if (poll(&pfd, 1, left) <= 0) break;
            struct sockaddr_in from;
            socklen_t fl = sizeof(from);
            ssize_t n = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
            if (n < 0) continue; /* e.g. EHOSTUNREACH reported on the socket */
            size_t off = raw ? (size_t)(buf[0] & 0x0f) * 4 : 0;
            if ((size_t)n < off + 8 || from.sin_addr.s_addr != dst->sin_addr.s_addr) continue;
            const unsigned char *ic = buf + off;
            /* the whole echo must come back, or it says nothing about this size */
            if (ic[0] == 0 && ic[6] == pkt[6] && ic[7] == pkt[7] && (size_t)n - off == icmp_len) return 1;
        }
    }
    return 0;
}

/* Path-MTU blackhole probe, on-link like ping (TTL 1): the largest DF echo
 * the target answers. Useful on the gateway and on tunnel peers (wg0, ppp0),
 * where a too-large interface MTU loses big packets silently. */
static int cmd_pmtud(const char *iface, const char *target) {
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    if (inet_pton(AF_INET, target, &dst.sin_addr) != 1) return ULA_EXIT_USAGE;

    int raw = 0;
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (s < 0) {
        s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        raw = 1;
    }
    if (s < 0) {
        fprintf(stderr, "UNAVAILABLE: no ICMP socket (%s): ping_group_range excludes this user and cap_net_raw is not set\n",
                strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    /* Interface looked up through the socket (this network namespace). */
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", iface);
    if (ioctl(s, SIOCGIFFLAGS, &ifr) != 0) {
        fprintf(stderr, "Interface '%s' not found\n", iface);
        close(s);
        return ULA_EXIT_ERR;
    }
    if (!(ifr.ifr_flags & IFF_UP)) {
        fprintf(stderr, "Interface '%s' is down\n", iface);
        close(s);
        return ULA_EXIT_ERR;
    }
    if (ioctl(s, SIOCGIFMTU, &ifr) != 0) {
        fprintf(stderr, "cannot read the MTU of %s: %s\n", iface, strerror(errno));
        close(s);
        return ULA_EXIT_ERR;
    }
    int if_mtu = ifr.ifr_mtu;
    if (if_mtu < 68) {
        fprintf(stderr, "unexpected MTU %d on %s\n", if_mtu, iface);
        close(s);
        return ULA_EXIT_ERR;
    }
    int ttl = 1;
    int pmtu = IP_PMTUDISC_PROBE; /* DF set; sizes up to the interface MTU, cached path MTU ignored */
    if (setsockopt(s, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl)) != 0 ||
        setsockopt(s, IPPROTO_IP, IP_MTU_DISCOVER, &pmtu, sizeof(pmtu)) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, iface, (socklen_t)strlen(iface) + 1) != 0) {
        fprintf(stderr, "cannot set up ICMP socket on %s: %s\n", iface, strerror(errno));
        close(s);
        return ULA_EXIT_ERR;
    }
    if (install_stage2_seccomp(0, s) != 0) {
        close(s);
        return ULA_EXIT_ERR;
    }

    /* Worst case 3 x 1 s + 2 x 0.5 s + 16 x 2 x 0.5 s = 20 s (ulad allows 30). */
    uint16_t seq = 1;
    int probes = 1;
    if (pmtud_probe(s, raw, &dst, 68, seq++, 3, 1000) != 1) {
        close(s);
        printf("PMTUD iface=%s target=%s ttl=1 if_mtu=%d reply=none note=\"no reply to a small echo; TTL 1 only reaches hosts on this link and the gateway\"\n",
               iface, target, if_mtu);
        return ULA_EXIT_ERR;
    }
    int top = if_mtu > 65535 ? 65535 : if_mtu; /* lo has 65536; an IPv4 packet is at most 65535 */
    int lo = 68, hi = top; /* lo answered; find the largest answered size in [lo, hi] */
    probes++;
    int r = pmtud_probe(s, raw, &dst, hi, seq++, 2, 500);
    if (r == 1) {
        lo = hi;
    } else {
        hi--;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            probes++;
            r = pmtud_probe(s, raw, &dst, mid, seq++, 2, 500);
            if (r == 1) lo = mid;
            else hi = mid - 1;
        }
    }
    close(s);
    if (lo == top) {
        printf("PMTUD iface=%s target=%s ttl=1 if_mtu=%d max_mtu=%d probes=%d\n", iface, target, if_mtu, lo, probes);
    } else {
        printf("PMTUD iface=%s target=%s ttl=1 if_mtu=%d max_mtu=%d probes=%d note=\"DF packets above %d bytes get no reply (blackhole); an interface MTU of %d would avoid it\"\n",
               iface, target, if_mtu, lo, probes, lo, lo);
    }
    return ULA_EXIT_OK;
}

/* ------------------------------------------------------------------------
 * Link-layer probes: arp, dhcp-probe, lldp (AF_PACKET, cap_net_raw).
 *
 * What may leave is enforced by the kernel (netdev egress table loaded by
 * ula-l2-egress: ARP, LLDP and DHCPDISCOVER only for UID ula). This code
 * adds, in order:
 *   1. seccomp stage 1 (all subcommands): sockets only ICMP (ping) or
 *      AF_PACKET SOCK_RAW with protocol 0; no SOL_PACKET option except
 *      PACKET_ADD_MEMBERSHIP (so no PACKET_QDISC_BYPASS, no rings);
 *   2. per socket: created with protocol 0 (receives nothing), a classic-BPF
 *      filter matching only the probe's answers is attached and locked
 *      (SO_LOCK_FILTER), and only then bind() sets interface and protocol;
 *   3. seccomp stage 2: no socket, bind, connect or setsockopt any more
 *      (lldp, which only listens: no send at all);
 *   4. a self-test frame (ether type 0x88b5) that the egress rule must
 *      drop; unless send() fails with ENOBUFS the probe is not sent (exit 4).
 * ------------------------------------------------------------------------ */

#ifndef SO_LOCK_FILTER
#define SO_LOCK_FILTER 44
#endif
#define ULA_ETH_P_LLDP     0x88cc
#define ULA_ETH_P_SELFTEST 0x88b5 /* IEEE local experimental ether type */

/* Tiny label assembler for classic BPF (seccomp and socket filters). */
#define BA_NEXT (-1)
#define BA_MAX  96
struct bpf_asm {
    struct sock_filter ins[BA_MAX];
    int jt[BA_MAX], jf[BA_MAX];
    int label[16];
    size_t n;
    int bad;
};

static void ba_init(struct bpf_asm *a) {
    memset(a, 0, sizeof(*a));
    for (size_t i = 0; i < 16; i++) a->label[i] = -1;
}

static void ba_stmt(struct bpf_asm *a, uint16_t code, uint32_t k) {
    if (a->n >= BA_MAX) { a->bad = 1; return; }
    a->ins[a->n] = (struct sock_filter)BPF_STMT(code, k);
    a->jt[a->n] = a->jf[a->n] = BA_NEXT;
    a->n++;
}

static void ba_jeq(struct bpf_asm *a, uint32_t k, int lt, int lf) {
    if (a->n >= BA_MAX) { a->bad = 1; return; }
    a->ins[a->n] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, k, 0, 0);
    a->jt[a->n] = lt;
    a->jf[a->n] = lf;
    a->n++;
}

static void ba_label(struct bpf_asm *a, int id) { a->label[id] = (int)a->n; }

static int ba_finish(struct bpf_asm *a) {
    if (a->bad) return -1;
    for (size_t i = 0; i < a->n; i++) {
        if (BPF_CLASS(a->ins[i].code) != BPF_JMP) continue;
        int t[2] = { a->jt[i], a->jf[i] };
        uint8_t *dst[2] = { &a->ins[i].jt, &a->ins[i].jf };
        for (int j = 0; j < 2; j++) {
            if (t[j] == BA_NEXT) { *dst[j] = 0; continue; }
            int pos = a->label[t[j]];
            int off = pos - (int)i - 1;
            if (pos < 0 || off < 0 || off > 255) return -1;
            *dst[j] = (uint8_t)off;
        }
    }
    return 0;
}

enum { SL_ALLOW, SL_DENY, SL_SOCK_INET, SL_INET_TYPE, SL_INET_PROTO, SL_SSO, SL_WRITE, SL_FCNTL };

static int install_stage1_seccomp(void) {
    struct bpf_asm a;
    ba_init(&a);
    /* A = syscall number */
    ba_jeq(&a, __NR_socket, BA_NEXT, SL_SSO);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]));
    ba_jeq(&a, AF_PACKET, BA_NEXT, SL_SOCK_INET);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1]));
    ba_stmt(&a, BPF_ALU | BPF_AND | BPF_K, 0xf); /* strip SOCK_NONBLOCK / SOCK_CLOEXEC */
    ba_jeq(&a, SOCK_RAW, BA_NEXT, SL_DENY);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2]));
    ba_jeq(&a, 0, SL_ALLOW, SL_DENY);            /* protocol 0: receives nothing until bound */
    ba_label(&a, SL_SOCK_INET);
    ba_jeq(&a, AF_INET, SL_INET_TYPE, BA_NEXT);
    ba_jeq(&a, AF_INET6, SL_INET_TYPE, SL_DENY);
    ba_label(&a, SL_INET_TYPE);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1]));
    ba_stmt(&a, BPF_ALU | BPF_AND | BPF_K, 0xf);
    ba_jeq(&a, SOCK_DGRAM, SL_INET_PROTO, BA_NEXT);
    ba_jeq(&a, SOCK_RAW, SL_INET_PROTO, SL_DENY);
    ba_label(&a, SL_INET_PROTO);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2]));
    ba_jeq(&a, IPPROTO_ICMP, SL_ALLOW, BA_NEXT);
    ba_jeq(&a, IPPROTO_ICMPV6, SL_ALLOW, SL_DENY);
    ba_label(&a, SL_SSO);
    ba_jeq(&a, __NR_setsockopt, BA_NEXT, SL_ALLOW);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1]));
    ba_jeq(&a, SOL_PACKET, BA_NEXT, SL_ALLOW);
    ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2]));
    ba_jeq(&a, PACKET_ADD_MEMBERSHIP, SL_ALLOW, SL_DENY); /* refuses PACKET_QDISC_BYPASS, rings, ... */
    ba_label(&a, SL_ALLOW);
    ba_stmt(&a, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    ba_label(&a, SL_DENY);
    ba_stmt(&a, BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
    if (ba_finish(&a) != 0) return -1;
    return ula_sandbox_install_seccomp_prog(a.ins, a.n);
}

/* After the probe socket is set up: no new sockets, no rebinding, no
 * filter or option changes. listen_only (lldp): nothing can be sent either. */
static int install_stage2_seccomp(int listen_only, int sock) {
    struct bpf_asm a;
    ba_init(&a);
    static const int always[] = { __NR_socket, __NR_socketpair, __NR_bind, __NR_connect, __NR_setsockopt };
    for (size_t i = 0; i < sizeof(always) / sizeof(always[0]); i++) ba_jeq(&a, (uint32_t)always[i], SL_DENY, BA_NEXT);
    if (listen_only) {
        static const int sends[] = {
            __NR_sendto, __NR_sendmsg, __NR_sendmmsg, __NR_dup, __NR_dup3,
#ifdef __NR_dup2
            __NR_dup2,
#endif
        };
        for (size_t i = 0; i < sizeof(sends) / sizeof(sends[0]); i++) ba_jeq(&a, (uint32_t)sends[i], SL_DENY, BA_NEXT);
        /* write()/writev() on the packet socket would send a frame */
        ba_jeq(&a, __NR_write, SL_WRITE, BA_NEXT);
        ba_jeq(&a, __NR_writev, SL_WRITE, BA_NEXT);
        ba_jeq(&a, __NR_fcntl, SL_FCNTL, SL_ALLOW);
        ba_label(&a, SL_WRITE); /* write/writev: deny on the socket fd */
        ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]));
        ba_jeq(&a, (uint32_t)sock, SL_DENY, SL_ALLOW);
        ba_label(&a, SL_FCNTL); /* fcntl: no F_DUPFD */
        ba_stmt(&a, BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1]));
        ba_jeq(&a, F_DUPFD, SL_DENY, BA_NEXT);
        ba_jeq(&a, F_DUPFD_CLOEXEC, SL_DENY, SL_ALLOW);
    }
    ba_label(&a, SL_ALLOW);
    ba_stmt(&a, BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    ba_label(&a, SL_DENY);
    ba_stmt(&a, BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
    if (ba_finish(&a) != 0) return -1;
    return ula_sandbox_install_seccomp_prog(a.ins, a.n);
}

enum { FL_ACCEPT, FL_DROP };

static void fl_end(struct bpf_asm *a) {
    ba_label(a, FL_ACCEPT);
    ba_stmt(a, BPF_RET | BPF_K, 0xffff);
    ba_label(a, FL_DROP);
    ba_stmt(a, BPF_RET | BPF_K, 0);
}

/* ARP replies from the target address only. */
static void filter_arp(struct bpf_asm *a, uint32_t target_be) {
    ba_init(a);
    ba_stmt(a, BPF_LD | BPF_H | BPF_ABS, 12);
    ba_jeq(a, ETH_P_ARP, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_H | BPF_ABS, 20);          /* ARP opcode */
    ba_jeq(a, 2, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_W | BPF_ABS, 28);          /* sender protocol address */
    ba_jeq(a, ntohl(target_be), FL_ACCEPT, FL_DROP);
    fl_end(a);
}

/* Unfragmented IPv4 UDP to port 68 carrying a BOOTREPLY with our xid. */
static void filter_dhcp(struct bpf_asm *a, uint32_t xid) {
    ba_init(a);
    ba_stmt(a, BPF_LD | BPF_H | BPF_ABS, 12);
    ba_jeq(a, ETH_P_IP, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_B | BPF_ABS, 23);          /* IP protocol */
    ba_jeq(a, IPPROTO_UDP, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_H | BPF_ABS, 20);          /* flags + fragment offset */
    ba_stmt(a, BPF_ALU | BPF_AND | BPF_K, 0x3fff);
    ba_jeq(a, 0, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LDX | BPF_B | BPF_MSH, 14);         /* X = IP header length */
    ba_stmt(a, BPF_LD | BPF_H | BPF_IND, 14 + 2);      /* UDP destination port */
    ba_jeq(a, 68, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_B | BPF_IND, 14 + 8);      /* BOOTP op */
    ba_jeq(a, 2, BA_NEXT, FL_DROP);
    ba_stmt(a, BPF_LD | BPF_W | BPF_IND, 14 + 8 + 4);  /* xid */
    ba_jeq(a, xid, FL_ACCEPT, FL_DROP);
    fl_end(a);
}

static void filter_lldp(struct bpf_asm *a) {
    ba_init(a);
    ba_stmt(a, BPF_LD | BPF_H | BPF_ABS, 12);
    ba_jeq(a, ULA_ETH_P_LLDP, FL_ACCEPT, FL_DROP);
    fl_end(a);
}

/* Opens the probe socket: protocol 0, locked filter, then bind(). Returns the
 * fd, or -1 with *rc set to the exit code. */
static int open_l2(const char *iface, uint16_t proto, struct bpf_asm *flt, int join_lldp,
                   int *ifindex, unsigned char mac[6], int *rc) {
    *rc = ULA_EXIT_ERR;
    if (ba_finish(flt) != 0) {
        fprintf(stderr, "internal error: socket filter\n");
        return -1;
    }
    int s = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, 0);
    if (s < 0) {
        fprintf(stderr, "UNAVAILABLE: no packet socket (%s): cap_net_raw is not set on ula-net-diag\n", strerror(errno));
        *rc = ULA_EXIT_UNAVAIL;
        return -1;
    }
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", iface);
    if (ioctl(s, SIOCGIFINDEX, &ifr) != 0) {
        fprintf(stderr, "Interface '%s' not found\n", iface);
        close(s);
        return -1;
    }
    *ifindex = ifr.ifr_ifindex;
    if (ioctl(s, SIOCGIFHWADDR, &ifr) != 0 || ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER) {
        fprintf(stderr, "'%s' is not an Ethernet or Wi-Fi interface\n", iface);
        *rc = ULA_EXIT_USAGE;
        close(s);
        return -1;
    }
    memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
    if (ioctl(s, SIOCGIFFLAGS, &ifr) != 0 || !(ifr.ifr_flags & IFF_UP)) {
        fprintf(stderr, "Interface '%s' is down\n", iface);
        close(s);
        return -1;
    }
    struct sock_fprog prog = { .len = (unsigned short)flt->n, .filter = flt->ins };
    int one = 1;
    if (setsockopt(s, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof(prog)) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_LOCK_FILTER, &one, sizeof(one)) != 0) {
        fprintf(stderr, "UNAVAILABLE: cannot attach the receive filter: %s\n", strerror(errno));
        *rc = ULA_EXIT_UNAVAIL;
        close(s);
        return -1;
    }
    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof(sll));
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(proto);
    sll.sll_ifindex = *ifindex;
    if (bind(s, (struct sockaddr *)&sll, sizeof(sll)) != 0) {
        fprintf(stderr, "cannot bind to %s: %s\n", iface, strerror(errno));
        close(s);
        return -1;
    }
    if (join_lldp) {
        /* Many NICs drop 01:80:c2:00:00:0e unless it is in their multicast list. */
        struct packet_mreq mr;
        memset(&mr, 0, sizeof(mr));
        mr.mr_ifindex = *ifindex;
        mr.mr_type = PACKET_MR_MULTICAST;
        mr.mr_alen = 6;
        static const unsigned char lldp_mc[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e };
        memcpy(mr.mr_address, lldp_mc, 6);
        if (setsockopt(s, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &mr, sizeof(mr)) != 0) {
            fprintf(stderr, "note: cannot join the LLDP multicast group: %s\n", strerror(errno));
        }
    }
    return s;
}

/* The egress rule must drop this frame. A successful send means the rule is
 * not attached to this interface (not loaded, kernel < 5.16, interface newer
 * than the last reload, or not running as the worker user). */
static int egress_selftest(int s, const unsigned char mac[6], const char *iface, const char *sub) {
    unsigned char f[60];
    memset(f, 0, sizeof(f));
    memcpy(f, mac, 6);
    memcpy(f + 6, mac, 6);
    f[12] = ULA_ETH_P_SELFTEST >> 8;
    f[13] = ULA_ETH_P_SELFTEST & 0xff;
    memcpy(f + 14, "ULA-L2-SELFTEST", 15);
    if (send(s, f, sizeof(f), 0) < 0 && errno == ENOBUFS) return 0;
    fprintf(stderr,
            "UNAVAILABLE: the link-layer egress rule is not active on %s (ula-l2-egress not loaded for it, "
            "kernel without the netdev egress hook, or not running as the worker user); %s not sent\n",
            iface, sub);
    return -1;
}

static void fmt_mac(const unsigned char *m, char out[18]) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static void fmt_ip(const unsigned char *p, char out[16]) {
    snprintf(out, 16, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
}

/* Network-supplied text: printable ASCII only, no quotes or backslashes. */
static void fmt_text(const unsigned char *p, size_t n, char *out, size_t out_sz) {
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < out_sz; i++) {
        unsigned char c = p[i];
        out[o++] = (c >= 0x20 && c < 0x7f && c != '"' && c != '\\') ? (char)c : '?';
    }
    out[o] = '\0';
}

static int wait_frame(int s, unsigned char *buf, size_t sz, double deadline_ms) {
    for (;;) {
        int left = (int)(deadline_ms - now_ms());
        if (left <= 0) return 0;
        struct pollfd pfd = { s, POLLIN, 0 };
        int pr = poll(&pfd, 1, left);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) return 0;
        ssize_t n = recv(s, buf, sz, 0);
        if (n > 0) return (int)n;
        if (n < 0 && errno == EINTR) continue;
        return 0;
    }
}

static int cmd_arp(const char *iface, const char *target) {
    struct in_addr tip;
    if (inet_pton(AF_INET, target, &tip) != 1) return ULA_EXIT_USAGE;
    struct bpf_asm flt;
    filter_arp(&flt, tip.s_addr);
    int ifindex = 0, rc = 0;
    unsigned char mac[6];
    int s = open_l2(iface, ETH_P_ARP, &flt, 0, &ifindex, mac, &rc);
    if (s < 0) return rc;
    if (install_stage2_seccomp(0, s) != 0) {
        fprintf(stderr, "SANDBOX_DENY: seccomp stage 2\n");
        close(s);
        return ULA_EXIT_UNAVAIL;
    }
    if (egress_selftest(s, mac, iface, "ARP request") != 0) {
        close(s);
        return ULA_EXIT_UNAVAIL;
    }
    /* RFC 5227 ARP probe: sender address 0.0.0.0, so no neighbour cache on
     * the link learns anything from it. */
    unsigned char f[60];
    memset(f, 0, sizeof(f));
    memset(f, 0xff, 6);
    memcpy(f + 6, mac, 6);
    f[12] = 0x08; f[13] = 0x06;
    f[14] = 0; f[15] = 1;           /* Ethernet */
    f[16] = 0x08; f[17] = 0x00;     /* IPv4 */
    f[18] = 6; f[19] = 4;
    f[20] = 0; f[21] = 1;           /* request */
    memcpy(f + 22, mac, 6);
    memcpy(f + 38, &tip.s_addr, 4);

    char macs[4][18];
    int nmacs = 0, tx = 0;
    double rtt = 0.0;
    unsigned char buf[128];
    for (int attempt = 0; attempt < 3 && nmacs == 0; attempt++) {
        double t0 = now_ms();
        if (send(s, f, sizeof(f), 0) < 0) {
            fprintf(stderr, "send failed: %s\n", strerror(errno));
            break;
        }
        tx++;
        double deadline = t0 + 1000.0;
        int n;
        while ((n = wait_frame(s, buf, sizeof(buf), deadline)) > 0) {
            if (n < 42) continue;
            char m[18];
            fmt_mac(buf + 22, m);
            int dup = 0;
            for (int i = 0; i < nmacs; i++) dup |= strcmp(macs[i], m) == 0;
            if (dup || nmacs >= 4) continue;
            if (nmacs == 0) {
                rtt = now_ms() - t0;
                deadline = now_ms() + 300.0; /* keep listening briefly: a second MAC is an address conflict */
            }
            snprintf(macs[nmacs++], sizeof(macs[0]), "%s", m);
        }
    }
    close(s);
    if (nmacs == 0) {
        printf("ARP iface=%s target=%s tx=%d reply=none\n", iface, target, tx);
        return ULA_EXIT_ERR;
    }
    printf("ARP iface=%s target=%s mac=%s rtt_ms=%.1f", iface, target, macs[0], rtt);
    if (nmacs > 1) {
        printf(" conflict_macs=");
        for (int i = 1; i < nmacs; i++) printf("%s%s", i > 1 ? "," : "", macs[i]);
        printf(" note=\"more than one host answers for this address\"");
    }
    printf("\n");
    return ULA_EXIT_OK;
}

static uint16_t ip_checksum(const unsigned char *b, size_t n) { return icmp_checksum(b, n); }

static int cmd_dhcp_probe(const char *iface, int timeout_s) {
    uint32_t xid = 0;
    if (getrandom(&xid, sizeof(xid), 0) != (ssize_t)sizeof(xid)) {
        xid = (uint32_t)getpid() ^ (uint32_t)now_ms();
    }
    struct bpf_asm flt;
    filter_dhcp(&flt, xid);
    int ifindex = 0, rc = 0;
    unsigned char mac[6];
    int s = open_l2(iface, ETH_P_IP, &flt, 0, &ifindex, mac, &rc);
    if (s < 0) return rc;
    if (install_stage2_seccomp(0, s) != 0) {
        fprintf(stderr, "SANDBOX_DENY: seccomp stage 2\n");
        close(s);
        return ULA_EXIT_UNAVAIL;
    }
    if (egress_selftest(s, mac, iface, "DHCPDISCOVER") != 0) {
        close(s);
        return ULA_EXIT_UNAVAIL;
    }

    /* Ethernet(14) + IPv4(20) + UDP(8) + BOOTP(300, options included) */
    enum { BOOTP_LEN = 300, FRAME_LEN = 14 + 20 + 8 + BOOTP_LEN };
    unsigned char f[FRAME_LEN];
    memset(f, 0, sizeof(f));
    memset(f, 0xff, 6);
    memcpy(f + 6, mac, 6);
    f[12] = 0x08; f[13] = 0x00;
    unsigned char *ip = f + 14, *udp = ip + 20, *bp = udp + 8;
    ip[0] = 0x45;
    ip[2] = (20 + 8 + BOOTP_LEN) >> 8; ip[3] = (20 + 8 + BOOTP_LEN) & 0xff;
    ip[8] = 64;
    ip[9] = IPPROTO_UDP;
    memset(ip + 16, 0xff, 4);       /* 0.0.0.0 -> 255.255.255.255 */
    uint16_t ck = ip_checksum(ip, 20);
    ip[10] = (unsigned char)(ck >> 8); ip[11] = (unsigned char)ck;
    udp[0] = 0; udp[1] = 68; udp[2] = 0; udp[3] = 67;
    udp[4] = (8 + BOOTP_LEN) >> 8; udp[5] = (8 + BOOTP_LEN) & 0xff; /* checksum 0: none (IPv4) */
    bp[0] = 1; bp[1] = 1; bp[2] = 6;               /* BOOTREQUEST, Ethernet */
    uint32_t xid_be = htonl(xid);
    memcpy(bp + 4, &xid_be, 4);
    bp[10] = 0x80;                                  /* broadcast flag: we have no address */
    memcpy(bp + 28, mac, 6);                        /* chaddr */
    static const unsigned char opts[] = {
        0x63, 0x82, 0x53, 0x63,                     /* magic cookie */
        53, 1, 1,                                   /* DHCPDISCOVER, always the first option */
        55, 6, 1, 3, 6, 15, 26, 51,                 /* mask, router, DNS, domain, MTU, lease */
        255
    };
    memcpy(bp + 236, opts, sizeof(opts));

    if (send(s, f, sizeof(f), 0) < 0) {
        fprintf(stderr, "send failed: %s\n", strerror(errno));
        close(s);
        return ULA_EXIT_ERR;
    }

    unsigned char servers[8][4];
    int nservers = 0, offers = 0;
    unsigned char buf[1600];
    double deadline = now_ms() + timeout_s * 1000.0;
    int n;
    while ((n = wait_frame(s, buf, sizeof(buf), deadline)) > 0 && offers < 8) {
        if (n < 14 + 20) continue;
        size_t ihl = (size_t)(buf[14] & 0x0f) * 4;
        if (ihl < 20) continue;
        size_t b = 14 + ihl + 8;
        if ((size_t)n < b + 240 || memcmp(buf + b + 236, opts, 4) != 0) continue;
        int mtype = 0, ndns = 0;
        unsigned char srv[4] = {0}, mask[4] = {0}, gw[4] = {0}, dns[3][4];
        unsigned int mtu = 0;
        unsigned long lease = 0;
        int has_srv = 0, has_mask = 0, has_gw = 0, has_lease = 0;
        char domain[65] = "";
        size_t i = b + 240;
        while (i < (size_t)n) {
            unsigned char code = buf[i];
            if (code == 0) { i++; continue; }
            if (code == 255 || i + 1 >= (size_t)n) break;
            size_t len = buf[i + 1];
            const unsigned char *v = buf + i + 2;
            if (i + 2 + len > (size_t)n) break;
            switch (code) {
            case 53: if (len == 1) mtype = v[0]; break;
            case 54: if (len == 4) { memcpy(srv, v, 4); has_srv = 1; } break;
            case 1:  if (len == 4) { memcpy(mask, v, 4); has_mask = 1; } break;
            case 3:  if (len >= 4) { memcpy(gw, v, 4); has_gw = 1; } break;
            case 6:  for (size_t k = 0; k + 4 <= len && ndns < 3; k += 4) memcpy(dns[ndns++], v + k, 4); break;
            case 26: if (len == 2) mtu = (unsigned int)((v[0] << 8) | v[1]); break;
            case 51: if (len == 4) { lease = ((unsigned long)v[0] << 24) | ((unsigned long)v[1] << 16) | ((unsigned long)v[2] << 8) | v[3]; has_lease = 1; } break;
            case 15: fmt_text(v, len, domain, sizeof(domain)); break;
            default: break;
            }
            i += 2 + len;
        }
        if (mtype != 2) continue; /* only DHCPOFFER */
        offers++;
        char t[16];
        fmt_ip(buf + b + 16, t);
        printf("DHCP_OFFER iface=%s ip=%s", iface, t);
        if (has_srv) { fmt_ip(srv, t); printf(" server=%s", t); }
        if (has_mask) { fmt_ip(mask, t); printf(" mask=%s", t); }
        if (has_gw) { fmt_ip(gw, t); printf(" gw=%s", t); }
        for (int k = 0; k < ndns; k++) { fmt_ip(dns[k], t); printf("%s%s", k ? "," : " dns=", t); }
        if (mtu) printf(" mtu=%u", mtu);
        if (has_lease) printf(" lease_s=%lu", lease);
        if (domain[0]) printf(" domain=\"%s\"", domain);
        printf("\n");
        const unsigned char *key = has_srv ? srv : buf + 26; /* else the IP source address */
        int seen = 0;
        for (int k = 0; k < nservers; k++) seen |= memcmp(servers[k], key, 4) == 0;
        if (!seen && nservers < 8) memcpy(servers[nservers++], key, 4);
    }
    close(s);
    if (offers == 0) {
        printf("DHCP_NO_OFFER iface=%s timeout_s=%d note=\"no DHCP server answered on this link\"\n", iface, timeout_s);
        return ULA_EXIT_ERR;
    }
    printf("DHCP_SUMMARY iface=%s offers=%d servers=%d lease_taken=no%s\n", iface, offers, nservers,
           nservers > 1 ? " note=\"more than one DHCP server answered (possible rogue server)\"" : "");
    return ULA_EXIT_OK;
}

static int cmd_lldp(const char *iface, int timeout_s) {
    struct bpf_asm flt;
    filter_lldp(&flt);
    int ifindex = 0, rc = 0;
    unsigned char mac[6];
    int s = open_l2(iface, ULA_ETH_P_LLDP, &flt, 1, &ifindex, mac, &rc);
    if (s < 0) return rc;
    /* Passive: nothing is sent, so no self-test; stage 2 forbids sending. */
    if (install_stage2_seccomp(1, s) != 0) {
        fprintf(stderr, "SANDBOX_DENY: seccomp stage 2\n");
        close(s);
        return ULA_EXIT_UNAVAIL;
    }
    unsigned char buf[1600];
    int n = wait_frame(s, buf, sizeof(buf), now_ms() + timeout_s * 1000.0);
    close(s);
    if (n < 16) {
        printf("LLDP_NONE iface=%s timeout_s=%d note=\"no LLDP frame heard; the switch may not send LLDP\"\n", iface, timeout_s);
        return ULA_EXIT_ERR;
    }
    char from[18];
    fmt_mac(buf + 6, from);
    printf("LLDP iface=%s from=%s", iface, from);
    size_t i = 14;
    while (i + 2 <= (size_t)n) {
        unsigned int type = buf[i] >> 1;
        size_t len = ((size_t)(buf[i] & 1) << 8) | buf[i + 1];
        const unsigned char *v = buf + i + 2;
        if (type == 0 || i + 2 + len > (size_t)n) break;
        char txt[81], t[18];
        switch (type) {
        case 1: case 2: /* chassis ID, port ID: subtype + value */
            if (len < 2) break;
            if (v[0] == (type == 1 ? 4 : 3) && len == 7) fmt_mac(v + 1, t), printf(" %s=%s", type == 1 ? "chassis" : "port", t);
            else if (type == 1 && v[0] == 5 && len == 6 && v[1] == 1) fmt_ip(v + 2, t), printf(" chassis=%s", t);
            else fmt_text(v + 1, len - 1, txt, 65), printf(" %s=\"%s\"", type == 1 ? "chassis" : "port", txt);
            break;
        case 3: if (len == 2) printf(" ttl=%u", (unsigned int)((v[0] << 8) | v[1])); break;
        case 4: fmt_text(v, len, txt, 65); printf(" port_desc=\"%s\"", txt); break;
        case 5: fmt_text(v, len, txt, 65); printf(" sys_name=\"%s\"", txt); break;
        case 6: fmt_text(v, len, txt, sizeof(txt)); printf(" sys_desc=\"%s\"", txt); break;
        case 8: /* management address: length, subtype, address */
            if (len >= 6 && v[0] == 5 && v[1] == 1) fmt_ip(v + 2, t), printf(" mgmt=%s", t);
            break;
        case 127: /* IEEE 802.1 port VLAN ID */
            if (len == 6 && v[0] == 0x00 && v[1] == 0x80 && v[2] == 0xc2 && v[3] == 1)
                printf(" vlan=%u", (unsigned int)((v[4] << 8) | v[5]));
            break;
        default: break;
        }
        i += 2 + len;
    }
    printf("\n");
    return ULA_EXIT_OK;
}

/* Tries what the seccomp stages must refuse and prints the outcome, so the
 * filters can be checked where the helper really runs (tests use a user +
 * network namespace, where cap_net_raw is available). Sends nothing. */
static void sbc_report(const char *name, int r) {
    if (r >= 0) printf(" %s=allowed", name);
    else if (errno == EPERM) printf(" %s=denied", name);
    else printf(" %s=error:%d", name, errno);
}

static int cmd_sandbox_check(void) {
    printf("SANDBOX_CHECK");
    int r = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
    sbc_report("packet_all", r);
    if (r >= 0) close(r);
    r = socket(AF_PACKET, SOCK_DGRAM, 0);
    sbc_report("packet_dgram", r);
    if (r >= 0) close(r);
    r = socket(AF_INET, SOCK_STREAM, 0);
    sbc_report("tcp", r);
    if (r >= 0) close(r);
    r = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sbc_report("udp", r);
    if (r >= 0) close(r);
    r = socket(AF_UNIX, SOCK_STREAM, 0);
    sbc_report("unix", r);
    if (r >= 0) close(r);
    int p = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, 0);
    sbc_report("packet_proto0", p);
    if (p < 0) {
        printf("\n");
        return ULA_EXIT_UNAVAIL;
    }
    int one = 1;
    sbc_report("qdisc_bypass", setsockopt(p, SOL_PACKET, PACKET_QDISC_BYPASS, &one, sizeof(one)));
    unsigned int req[4] = { 0, 0, 0, 0 }; /* struct tpacket_req */
    sbc_report("tx_ring", setsockopt(p, SOL_PACKET, PACKET_TX_RING, req, sizeof(req)));
    if (install_stage2_seccomp(1, p) != 0) {
        printf(" stage2=failed\n");
        return ULA_EXIT_ERR;
    }
    r = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    sbc_report("stage2_socket", r);
    if (r >= 0) close(r);
    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof(sll));
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_ALL);
    sbc_report("stage2_bind", bind(p, (struct sockaddr *)&sll, sizeof(sll)));
    sbc_report("stage2_detach_filter", setsockopt(p, SOL_SOCKET, SO_DETACH_FILTER, &one, sizeof(one)));
    unsigned char f[60] = {0};
    sbc_report("listen_send", (int)send(p, f, sizeof(f), 0));
    sbc_report("listen_write", (int)write(p, f, sizeof(f)));
    sbc_report("listen_dup", dup(p));
    sbc_report("listen_fcntl_dupfd", fcntl(p, F_DUPFD_CLOEXEC, 100));
    printf("\n");
    close(p);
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
    int count = 3, wait_s = 2, timeout_s = 0;

    if (strcmp(sub, "ifaces") == 0 || strcmp(sub, "status") == 0 || strcmp(sub, "sockets") == 0 ||
        strcmp(sub, "sandbox-check") == 0) {
        no_iface = 1;
    } else if (strcmp(sub, "ping") == 0 || strcmp(sub, "pmtud") == 0) {
        int is_ping = strcmp(sub, "ping") == 0; /* pmtud picks its own sizes and timing */
        if (argc < 3) {
            print_usage();
            return ULA_EXIT_USAGE;
        }
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) {
                iface = argv[++i];
            } else if (is_ping && strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
                count = atoi(argv[++i]);
                if (count < 1 || count > 10) return ULA_EXIT_USAGE;
            } else if (is_ping && strcmp(argv[i], "-W") == 0 && i + 1 < argc) {
                wait_s = atoi(argv[++i]);
                if (wait_s < 1 || wait_s > 5) return ULA_EXIT_USAGE;
            } else if (strcmp(argv[i], "--dry-run") == 0) {
                dry_run = 1;
            } else if (argv[i][0] != '-') {
                target = argv[i];
            } else {
                return ULA_EXIT_USAGE;
            }
        }
        if (!iface || !target) return ULA_EXIT_USAGE;
    } else if (strcmp(sub, "arp") == 0 || strcmp(sub, "dhcp-probe") == 0 || strcmp(sub, "lldp") == 0) {
        int is_arp = strcmp(sub, "arp") == 0, is_lldp = strcmp(sub, "lldp") == 0;
        int npos = 0;
        timeout_s = is_lldp ? 31 : 3; /* LLDP is sent every 30 s by default */
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--dry-run") == 0) {
                dry_run = 1;
            } else if (!is_arp && strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
                timeout_s = atoi(argv[++i]);
                if (is_lldp ? (timeout_s < 5 || timeout_s > 65) : (timeout_s < 1 || timeout_s > 10)) return ULA_EXIT_USAGE;
            } else if (argv[i][0] != '-' && npos == 0) {
                iface = argv[i];
                npos++;
            } else if (argv[i][0] != '-' && npos == 1 && is_arp) {
                target = argv[i];
                npos++;
            } else {
                return ULA_EXIT_USAGE;
            }
        }
        if (!iface || (is_arp && !target)) return ULA_EXIT_USAGE;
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
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE) != 0 || install_stage1_seccomp() != 0) {
        return ULA_EXIT_ERR;
    }

    if (strcmp(sub, "ifaces") == 0 || strcmp(sub, "status") == 0) {
        return cmd_ifaces();
    }
    if (strcmp(sub, "sockets") == 0) {
        return cmd_sockets();
    }
    if (strcmp(sub, "sandbox-check") == 0) {
        return cmd_sandbox_check();
    }

    if (dry_run) {
        if (!iface_exists(iface)) {
            fprintf(stderr, "Interface '%s' not found\n", iface);
            return ULA_EXIT_ERR;
        }
        printf("NET_DIAG_DRYRUN sub=%s iface=%s target=%s\n", sub, iface, target ? target : "-");
        return ULA_EXIT_OK;
    }

    /* The link-layer probes look the interface up through the socket (this
     * network namespace), not /sys/class/net. */
    if (strcmp(sub, "arp") == 0) {
        return cmd_arp(iface, target);
    }
    if (strcmp(sub, "dhcp-probe") == 0) {
        return cmd_dhcp_probe(iface, timeout_s);
    }
    if (strcmp(sub, "lldp") == 0) {
        return cmd_lldp(iface, timeout_s);
    }
    if (strcmp(sub, "pmtud") == 0) {
        return cmd_pmtud(iface, target);
    }

    if (!iface_exists(iface)) {
        fprintf(stderr, "Interface '%s' not found\n", iface);
        return ULA_EXIT_ERR;
    }
    if (strcmp(sub, "ping") == 0) {
        return cmd_ping(iface, target, count, wait_s);
    }
    print_usage();
    return ULA_EXIT_USAGE;
}
