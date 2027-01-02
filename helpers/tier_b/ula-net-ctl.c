#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <linux/capability.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <limits.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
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

/* --- link-down: never cut the last connection ------------------------------
 * Without a network the assistant cannot reach its AI model, and so cannot
 * undo the change either. */

#define MAX_ROUTES 32

struct uplinks {
    char name[MAX_ROUTES][IFNAMSIZ]; /* interfaces with a default route */
    int count;
};

static void add_uplink(struct uplinks *u, const char *name) {
    for (int i = 0; i < u->count; i++) {
        if (strcmp(u->name[i], name) == 0) return;
    }
    if (u->count < MAX_ROUTES) snprintf(u->name[u->count++], IFNAMSIZ, "%s", name);
}

/* Returns -1 if the routes cannot be read. */
static int read_uplinks(struct uplinks *u) {
    char line[512], name[IFNAMSIZ];
    u->count = 0;
    FILE *f = fopen("/proc/net/route", "r");
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        unsigned dest, gw, flags, mask;
        if (sscanf(line, "%15s %x %x %x %*d %*d %*d %x", name, &dest, &gw, &flags, &mask) == 5 &&
            dest == 0 && mask == 0 && (flags & 0x1) && !(flags & 0x200)) {
            add_uplink(u, name);
        }
    }
    fclose(f);
    f = fopen("/proc/net/ipv6_route", "r"); /* not there without IPv6 */
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        char dest[33];
        unsigned plen, flags;
        if (sscanf(line, "%32s %x %*s %*x %*s %*x %*x %*x %x %15s", dest, &plen, &flags, name) == 4 && plen == 0 &&
            strspn(dest, "0") == 32 && (flags & 0x1) && !(flags & 0x200) && strcmp(name, "lo") != 0) {
            add_uplink(u, name);
        }
    }
    fclose(f);
    return 0;
}

/* Whether `upper` is `iface`, or a bridge, bond or VLAN on top of it. */
static int relies_on(const char *upper, const char *iface) {
    char cur[IFNAMSIZ], path[PATH_MAX], target[PATH_MAX];
    if (strcmp(upper, iface) == 0) return 1;
    snprintf(path, sizeof(path), "/sys/class/net/%s/lower_%s", upper, iface);
    if (access(path, F_OK) == 0) return 1;
    /* Further down, for example a VLAN on a bond: walk up from iface. */
    snprintf(cur, sizeof(cur), "%s", iface);
    for (int depth = 0; depth < 8; depth++) {
        snprintf(path, sizeof(path), "/sys/class/net/%s/master", cur);
        ssize_t n = readlink(path, target, sizeof(target) - 1);
        if (n <= 0) return 0;
        target[n] = '\0';
        const char *base = strrchr(target, '/');
        snprintf(cur, sizeof(cur), "%.15s", base ? base + 1 : target);
        if (strcmp(cur, upper) == 0) return 1;
        snprintf(path, sizeof(path), "/sys/class/net/%s/lower_%s", upper, cur);
        if (access(path, F_OK) == 0) return 1;
    }
    return 0;
}

static int has_carrier(const char *iface) {
    char path[128], v[8] = "";
    snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", iface);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char *ok = fgets(v, sizeof(v), f); /* an error while the interface is down */
    fclose(f);
    return ok && v[0] == '1';
}

/* An address other than link-local ones, which every interface can have. */
static int has_address(const char *iface) {
    struct ifaddrs *list, *a;
    if (getifaddrs(&list) != 0) return 1; /* unknown: assume it is in use */
    int found = 0;
    for (a = list; a && !found; a = a->ifa_next) {
        if (!a->ifa_addr || strcmp(a->ifa_name, iface) != 0) continue;
        if (a->ifa_addr->sa_family == AF_INET) {
            found = (ntohl(((struct sockaddr_in *)(void *)a->ifa_addr)->sin_addr.s_addr) >> 16) != 0xa9fe;
        } else if (a->ifa_addr->sa_family == AF_INET6) {
            found = !IN6_IS_ADDR_LINKLOCAL(&((struct sockaddr_in6 *)(void *)a->ifa_addr)->sin6_addr);
        }
    }
    freeifaddrs(list);
    return found;
}

/* Whether switching iface off would leave the computer without a way out. */
static int is_last_connection(const char *iface) {
    struct uplinks u;
    if (read_uplinks(&u) != 0) return 1;
    int used = has_address(iface), other = 0;
    for (int i = 0; i < u.count; i++) {
        if (relies_on(u.name[i], iface)) used = 1;
        else if (has_carrier(u.name[i])) other = 1;
    }
    return used && !other;
}

/* --- wifi-scan: nl80211 ---------------------------------------------------- */

#define MAX_NETWORKS 40
#define SCAN_SECONDS 15

struct network {
    char ssid[3 * 32 + 4]; /* printable */
    char security[24];
    int signal, freq;
};

struct msg {
    struct nlmsghdr nl;
    struct genlmsghdr ge;
    char attrs[256];
};

static void put_attr(struct msg *m, int type, const void *data, size_t len) {
    struct nlattr *a = (struct nlattr *)(void *)((char *)m + NLMSG_ALIGN(m->nl.nlmsg_len));
    a->nla_type = (unsigned short)type;
    a->nla_len = (unsigned short)(NLA_HDRLEN + len);
    if (len) memcpy((char *)a + NLA_HDRLEN, data, len);
    m->nl.nlmsg_len = NLMSG_ALIGN(m->nl.nlmsg_len) + NLA_ALIGN(a->nla_len);
}

static int send_msg(int fd, struct msg *m) {
    struct sockaddr_nl kernel = { .nl_family = AF_NETLINK };
    return sendto(fd, m, m->nl.nlmsg_len, 0, (struct sockaddr *)&kernel, sizeof(kernel)) < 0 ? -1 : 0;
}

static struct msg new_msg(int family, int cmd, int flags, unsigned seq) {
    struct msg m;
    memset(&m, 0, sizeof(m));
    m.nl.nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN);
    m.nl.nlmsg_type = (unsigned short)family;
    m.nl.nlmsg_flags = (unsigned short)(NLM_F_REQUEST | flags);
    m.nl.nlmsg_seq = seq;
    m.ge.cmd = (unsigned char)cmd;
    m.ge.version = 1;
    return m;
}

/* The attribute of this type in a list, with its length. */
static const unsigned char *find_attr(const unsigned char *p, size_t len, int type, size_t *out_len) {
    while (len >= NLA_HDRLEN) {
        struct nlattr a;
        memcpy(&a, p, sizeof(a));
        if (a.nla_len < NLA_HDRLEN || a.nla_len > len) return NULL;
        if ((a.nla_type & NLA_TYPE_MASK) == type) {
            *out_len = a.nla_len - NLA_HDRLEN;
            return p + NLA_HDRLEN;
        }
        size_t step = NLA_ALIGN(a.nla_len);
        if (step >= len) return NULL;
        p += step;
        len -= step;
    }
    return NULL;
}

/* Security from the information elements of a beacon. */
static void read_security(const unsigned char *ie, size_t len, int privacy, char *out, size_t out_sz) {
    int wpa = 0, rsn = 0, psk = 0, sae = 0, eap = 0, owe = 0;
    while (len >= 2 && (size_t)ie[1] + 2 <= len) {
        const unsigned char *d = ie + 2;
        size_t n = ie[1];
        if (ie[0] == 221 && n >= 4 && memcmp(d, "\x00\x50\xf2\x01", 4) == 0) wpa = 1;
        if (ie[0] == 48 && n >= 8) {
            rsn = 1;
            size_t at = 6, count = d[at] | (size_t)d[at + 1] << 8;
            at += 2 + 4 * count; /* after the pairwise ciphers */
            if (at + 2 <= n) {
                count = d[at] | (size_t)d[at + 1] << 8;
                at += 2;
                for (; count > 0 && at + 4 <= n; count--, at += 4) {
                    if (memcmp(d + at, "\x00\x0f\xac", 3) != 0) continue;
                    int akm = d[at + 3];
                    if (akm == 2 || akm == 4 || akm == 6) psk = 1;
                    else if (akm == 8 || akm == 9 || akm == 24 || akm == 25) sae = 1;
                    else if (akm == 18) owe = 1;
                    else eap = 1;
                }
            }
        }
        len -= n + 2;
        ie += n + 2;
    }
    const char *v = "open";
    if (eap) v = "enterprise";
    else if (sae && psk) v = "WPA2/WPA3";
    else if (sae) v = "WPA3";
    else if (owe) v = "open-encrypted";
    else if (rsn) v = wpa ? "WPA/WPA2" : "WPA2";
    else if (wpa) v = "WPA";
    else if (privacy) v = "WEP";
    snprintf(out, out_sz, "%s", v);
}

/* Anyone nearby chooses these names: only plain characters get through. */
static void read_ssid(const unsigned char *ie, size_t len, char *out, size_t out_sz) {
    out[0] = '\0';
    while (len >= 2 && (size_t)ie[1] + 2 <= len) {
        if (ie[0] == 0) {
            size_t n = ie[1] > 32 ? 32 : ie[1], o = 0;
            int empty = 1;
            for (size_t i = 0; i < n; i++) empty &= ie[2 + i] == 0;
            for (size_t i = 0; i < n && !empty && o + 4 < out_sz; i++) {
                unsigned char c = ie[2 + i];
                if (c >= 0x20 && c < 0x7f && c != '"' && c != '\\' && c != '%') out[o++] = (char)c;
                else o += (size_t)snprintf(out + o, out_sz - o, "%%%02X", c);
            }
            out[o] = '\0';
            return;
        }
        len -= (size_t)ie[1] + 2;
        ie += (size_t)ie[1] + 2;
    }
}

static int channel_of(int mhz) {
    if (mhz == 2484) return 14;
    if (mhz < 2484) return (mhz - 2407) / 5;
    if (mhz >= 5955) return (mhz - 5950) / 5;
    return (mhz - 5000) / 5;
}

static void add_network(struct network *list, int *count, int *more, const unsigned char *bss, size_t len) {
    struct network n;
    size_t l;
    memset(&n, 0, sizeof(n));
    const unsigned char *p = find_attr(bss, len, NL80211_BSS_FREQUENCY, &l);
    if (p && l >= 4) memcpy(&n.freq, p, 4);
    n.signal = -100;
    p = find_attr(bss, len, NL80211_BSS_SIGNAL_MBM, &l);
    if (p && l >= 4) {
        int mbm;
        memcpy(&mbm, p, 4);
        n.signal = mbm / 100;
    }
    unsigned short cap = 0;
    p = find_attr(bss, len, NL80211_BSS_CAPABILITY, &l);
    if (p && l >= 2) memcpy(&cap, p, 2);
    const unsigned char *ie = find_attr(bss, len, NL80211_BSS_INFORMATION_ELEMENTS, &l);
    if (!ie) l = 0;
    read_ssid(ie, l, n.ssid, sizeof(n.ssid));
    read_security(ie, l, cap & 0x10, n.security, sizeof(n.security));
    /* One line for the access points of one network in one band. */
    for (int i = 0; i < *count; i++) {
        if (strcmp(list[i].ssid, n.ssid) == 0 && strcmp(list[i].security, n.security) == 0 &&
            (list[i].freq < 3000) == (n.freq < 3000) && (list[i].freq >= 5955) == (n.freq >= 5955)) {
            if (n.signal > list[i].signal) list[i] = n;
            return;
        }
    }
    if (*count < MAX_NETWORKS) list[(*count)++] = n;
    else (*more)++;
}

static int by_signal(const void *a, const void *b) {
    return ((const struct network *)b)->signal - ((const struct network *)a)->signal;
}

/* Reads answers until `done` decides. Returns 0, or a positive errno. */
enum { WANT_FAMILY, WANT_ACK, WANT_SCAN, WANT_DUMP };

struct scan {
    int fd, family, group, ifindex;
    struct network list[MAX_NETWORKS];
    int count, more;
};

static int receive(struct scan *s, int want, unsigned seq, int seconds) {
    static unsigned char buf[65536];
    time_t end = time(NULL) + seconds;
    for (;;) {
        time_t left = end - time(NULL);
        struct pollfd pfd = { .fd = s->fd, .events = POLLIN };
        if (left <= 0 || poll(&pfd, 1, (int)left * 1000) <= 0) return ETIMEDOUT;
        struct sockaddr_nl from;
        socklen_t from_len = sizeof(from);
        ssize_t got = recvfrom(s->fd, buf, sizeof(buf), 0, (struct sockaddr *)&from, &from_len);
        if (got < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        if (from.nl_pid != 0) continue; /* not from the kernel */
        size_t at = 0;
        while (at + NLMSG_HDRLEN <= (size_t)got) {
            struct nlmsghdr h;
            memcpy(&h, buf + at, sizeof(h));
            if (h.nlmsg_len < NLMSG_HDRLEN || at + h.nlmsg_len > (size_t)got) break;
            const unsigned char *body = buf + at + NLMSG_HDRLEN;
            size_t body_len = h.nlmsg_len - NLMSG_HDRLEN;
            at += NLMSG_ALIGN(h.nlmsg_len);
            if (h.nlmsg_type == NLMSG_ERROR) {
                int e = 0;
                if (h.nlmsg_seq != seq || body_len < 4) continue;
                memcpy(&e, body, 4);
                if (e != 0) return -e;
                if (want == WANT_ACK) return 0;
                continue;
            }
            if (h.nlmsg_type == NLMSG_DONE) {
                if (want == WANT_DUMP && h.nlmsg_seq == seq) return 0;
                continue;
            }
            if (body_len < GENL_HDRLEN) continue;
            int cmd = body[0];
            const unsigned char *attrs = body + GENL_HDRLEN;
            size_t attrs_len = body_len - GENL_HDRLEN, l;
            if (want == WANT_FAMILY && h.nlmsg_type == GENL_ID_CTRL && h.nlmsg_seq == seq) {
                const unsigned char *id = find_attr(attrs, attrs_len, CTRL_ATTR_FAMILY_ID, &l);
                unsigned short v = 0;
                if (!id || l < 2) return ENOENT;
                memcpy(&v, id, 2);
                s->family = v;
                size_t groups_len;
                const unsigned char *g = find_attr(attrs, attrs_len, CTRL_ATTR_MCAST_GROUPS, &groups_len);
                for (int i = 1; g && i < 32; i++) {
                    size_t one_len;
                    const unsigned char *one = find_attr(g, groups_len, i, &one_len);
                    if (!one) continue;
                    const unsigned char *name = find_attr(one, one_len, CTRL_ATTR_MCAST_GRP_NAME, &l);
                    if (!name || l != 5 || memcmp(name, "scan", 5) != 0) continue;
                    id = find_attr(one, one_len, CTRL_ATTR_MCAST_GRP_ID, &l);
                    if (id && l >= 4) memcpy(&s->group, id, 4);
                }
                return s->group > 0 ? 0 : ENOENT;
            }
            if (h.nlmsg_type != s->family) continue;
            const unsigned char *idx = find_attr(attrs, attrs_len, NL80211_ATTR_IFINDEX, &l);
            int ifindex = 0;
            if (idx && l >= 4) memcpy(&ifindex, idx, 4);
            if (ifindex != s->ifindex) continue;
            if (want == WANT_SCAN && cmd == NL80211_CMD_NEW_SCAN_RESULTS) return 0;
            if (want == WANT_SCAN && cmd == NL80211_CMD_SCAN_ABORTED) return ECANCELED;
            if (want == WANT_DUMP && h.nlmsg_seq == seq) {
                const unsigned char *bss = find_attr(attrs, attrs_len, NL80211_ATTR_BSS, &l);
                if (bss) add_network(s->list, &s->count, &s->more, bss, l);
            }
        }
    }
}

static int wifi_scan(const char *iface) {
    static struct scan s;
    char path[128];
    snprintf(path, sizeof(path), "/sys/class/net/%s/phy80211", iface);
    if (access(path, F_OK) != 0) {
        fprintf(stderr, "UNAVAILABLE: '%s' is not a Wi-Fi interface\n", iface);
        return ULA_EXIT_UNAVAIL;
    }
    s.ifindex = (int)if_nametoindex(iface);
    s.fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
    struct sockaddr_nl me = { .nl_family = AF_NETLINK };
    if (s.ifindex == 0 || s.fd < 0 || bind(s.fd, (struct sockaddr *)&me, sizeof(me)) != 0) return ULA_EXIT_ERR;

    struct msg m = new_msg(GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0, 1);
    put_attr(&m, CTRL_ATTR_FAMILY_NAME, "nl80211", 8);
    int e = send_msg(s.fd, &m) != 0 ? errno : receive(&s, WANT_FAMILY, 1, 3);
    /* Before the request, so that its end cannot be missed. */
    if (e == 0 && setsockopt(s.fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &s.group, sizeof(s.group)) != 0) e = errno;
    if (e != 0) {
        fprintf(stderr, "UNAVAILABLE: the kernel's Wi-Fi interface does not answer: %s\n", strerror(e));
        return ULA_EXIT_UNAVAIL;
    }

    const char *note = "";
    m = new_msg(s.family, NL80211_CMD_TRIGGER_SCAN, NLM_F_ACK, 2);
    put_attr(&m, NL80211_ATTR_IFINDEX, &s.ifindex, 4);
    struct { struct nlattr a; } any = { { NLA_HDRLEN, 1 } }; /* one empty name: every network */
    put_attr(&m, NL80211_ATTR_SCAN_SSIDS, &any, sizeof(any));
    e = send_msg(s.fd, &m) != 0 ? errno : receive(&s, WANT_ACK, 2, 3);
    if (e == ENETDOWN) {
        fprintf(stderr, "'%s' is switched off; try link-up, or check for a radio block with ula-hw-probe\n", iface);
        return ULA_EXIT_ERR;
    }
    if (e == EPERM || e == EOPNOTSUPP) {
        fprintf(stderr, "UNAVAILABLE: cannot scan with '%s': %s\n", iface, strerror(e));
        return ULA_EXIT_UNAVAIL;
    }
    /* Busy: NetworkManager is scanning, and its results are as good. */
    if (e == 0 || e == EBUSY) e = receive(&s, WANT_SCAN, 2, SCAN_SECONDS);
    if (e != 0) note = " note=scan_incomplete_older_results";

    m = new_msg(s.family, NL80211_CMD_GET_SCAN, NLM_F_DUMP, 3);
    put_attr(&m, NL80211_ATTR_IFINDEX, &s.ifindex, 4);
    e = send_msg(s.fd, &m) != 0 ? errno : receive(&s, WANT_DUMP, 3, 5);
    close(s.fd);
    if (e != 0) {
        fprintf(stderr, "cannot read the scan results: %s\n", strerror(e));
        return ULA_EXIT_ERR;
    }
    qsort(s.list, (size_t)s.count, sizeof(s.list[0]), by_signal);
    int hidden = 0;
    for (int i = 0; i < s.count; i++) {
        const struct network *n = &s.list[i];
        if (n->ssid[0] == '\0') {
            hidden++;
            continue;
        }
        printf("WIFI signal=%ddBm band=%s channel=%d security=%s ssid=\"%s\"\n", n->signal,
               n->freq < 3000 ? "2.4GHz" : n->freq >= 5955 ? "6GHz" : "5GHz", channel_of(n->freq), n->security, n->ssid);
    }
    printf("NET_OK action=wifi-scan iface=%s networks=%d without_name=%d not_shown=%d%s\n", iface, s.count - hidden, hidden, s.more, note);
    return ULA_EXIT_OK;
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
            fprintf(stderr, "SECURITY_DENY: local programs need 'lo'\n");
            return ULA_EXIT_POLICY;
        }
    } else {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    /* Before the sandbox, which does not open /proc/net. */
    if (strcmp(sub, "link-down") == 0 && is_last_connection(argv[2])) {
        fprintf(stderr, "SECURITY_DENY: '%s' is the only connection of this computer. Without it the assistant loses its AI model "
                        "and cannot switch it on again. To renew the connection, restart the network service instead; "
                        "only the operator can switch it off\n", argv[2]);
        return ULA_EXIT_POLICY;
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

    if (strcmp(sub, "wifi-scan") == 0) return wifi_scan(argv[2]);

    /* sysctl-test passes validation (and --dry-run) but is not implemented:
     * never report a success that did not happen. */
    fprintf(stderr, "UNAVAILABLE: '%s' is not implemented yet\n", sub);
    return ULA_EXIT_UNAVAIL;
}
