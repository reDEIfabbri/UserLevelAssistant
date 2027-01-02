#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_sha256.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <stdint.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage: ula-etc-patch --target </etc/...> --template <file> [--mode 0644|0600] [--sha256 <hex>]\n"
        "       ula-etc-patch --diff --target </etc/...> --template <file> [--mode 0644|0600]\n"
        "       ula-etc-patch --grub-rebuild\n"
        "  --diff    validate everything, write nothing, print the change (secrets hidden)\n"
        "            and the template's SHA-256; --sha256 then refuses any other template\n"
        "  --grub-rebuild  check /etc/default/grub as for a write, keep grub.cfg as\n"
        "            grub.cfg.ula-prev, then run grub-mkconfig -o <boot>/grub.cfg\n"
        "Writable targets (relative to /etc, each with a content validator):\n"
        "  NetworkManager/system-connections/*.nmconnection  wpa_supplicant.conf\n"
        "  wpa_supplicant/*.conf  modprobe.d/*.conf  sysctl.d/*.conf  resolv.conf\n"
        "  apt/sources.list  apt/sources.list.d/*.list  apt/sources.list.d/*.sources\n"
        "  systemd/network/*.network  pacman.d/mirrorlist  default/grub\n");
}

/* ------------------------------------------------------------------------
 * Target allowlist + per-target content validation.
 *
 * Root writes anywhere else under /etc are code execution (cron, systemd
 * units, ld.so.preload, profile.d, apt.conf.d hooks, sudoers, ...), so the
 * helper only writes these paths, and only content that its validator
 * accepts. Validators see the template with {{ULA_SECRET:...}} still in
 * place; resolved secrets are checked separately for control characters.
 * ------------------------------------------------------------------------ */

typedef int (*line_validator)(const char *line, char *why, size_t why_sz);

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static int is_comment_or_blank(const char *p) {
    p = skip_ws(p);
    return *p == '\0' || *p == '#';
}

static int valid_ident(const char *p, size_t n, const char *extra) {
    if (n == 0) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (!isalnum(c) && !strchr(extra, c)) return 0;
    }
    return 1;
}

/* NetworkManager keyfile: [section] / key=value. VPN profiles run plugin
 * binaries as root and are left to the operator. */
static int v_nmconnection(const char *line, char *why, size_t why_sz) {
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#' || *p == ';') return 1;
    if (*p == '[') {
        const char *e = strchr(p, ']');
        if (!e || *skip_ws(e + 1) != '\0' || !valid_ident(p + 1, (size_t)(e - p - 1), "-_.")) {
            snprintf(why, why_sz, "malformed section header");
            return 0;
        }
        if (strncmp(p, "[vpn", 4) == 0) {
            snprintf(why, why_sz, "VPN profiles are operator-only");
            return 0;
        }
        return 1;
    }
    const char *eq = strchr(p, '=');
    if (!eq || !valid_ident(p, (size_t)(eq - p), "-_.")) {
        snprintf(why, why_sz, "expected key=value");
        return 0;
    }
    return 1;
}

/* wpa_supplicant: network={ ... } blocks and key=value. Keys that load
 * shared objects or hand the control socket to another group are refused. */
static int v_wpa(const char *line, char *why, size_t why_sz) {
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#') return 1;
    if (strcmp(p, "}") == 0) return 1;
    const char *eq = strchr(p, '=');
    if (!eq || !valid_ident(p, (size_t)(eq - p), "_")) {
        snprintf(why, why_sz, "expected key=value");
        return 0;
    }
    size_t klen = (size_t)(eq - p);
    const char *val = eq + 1;
    if (klen == 7 && strncmp(p, "network", 7) == 0) {
        if (strcmp(skip_ws(val), "{") != 0) {
            snprintf(why, why_sz, "expected network={");
            return 0;
        }
        return 1;
    }
    static const char *const denied[] = {
        "ctrl_interface_group", "opensc_engine_path", "pkcs11_engine_path",
        "pkcs11_module_path", "load_dynamic_eap", "driver_param", NULL
    };
    for (size_t i = 0; denied[i]; i++) {
        if (strlen(denied[i]) == klen && strncmp(p, denied[i], klen) == 0) {
            snprintf(why, why_sz, "key '%s' is not allowed", denied[i]);
            return 0;
        }
    }
    if (klen == 14 && strncmp(p, "ctrl_interface", 14) == 0) {
        static const char *const ok[] = {
            "/run/wpa_supplicant", "/var/run/wpa_supplicant",
            "DIR=/run/wpa_supplicant GROUP=netdev", "DIR=/var/run/wpa_supplicant GROUP=netdev",
            "DIR=/run/wpa_supplicant GROUP=wheel", "DIR=/var/run/wpa_supplicant GROUP=wheel", NULL
        };
        for (size_t i = 0; ok[i]; i++) {
            if (strcmp(val, ok[i]) == 0) return 1;
        }
        snprintf(why, why_sz, "ctrl_interface must be /run/wpa_supplicant (GROUP=netdev|wheel)");
        return 0;
    }
    return 1;
}

/* modprobe.d: only "options" and "blacklist" (no install/remove hooks). */
static int v_modprobe(const char *line, char *why, size_t why_sz) {
    if (is_comment_or_blank(line)) return 1;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", skip_ws(line));
    char *save = NULL;
    char *kw = strtok_r(buf, " \t", &save);
    char *mod = strtok_r(NULL, " \t", &save);
    if (!kw || !mod || !valid_ident(mod, strlen(mod), "_-")) {
        snprintf(why, why_sz, "expected 'options|blacklist <module> ...'");
        return 0;
    }
    if (strcmp(kw, "blacklist") == 0) {
        if (strtok_r(NULL, " \t", &save)) {
            snprintf(why, why_sz, "blacklist takes one module");
            return 0;
        }
        return 1;
    }
    if (strcmp(kw, "options") == 0) {
        for (char *t = strtok_r(NULL, " \t", &save); t; t = strtok_r(NULL, " \t", &save)) {
            char *eq = strchr(t, '=');
            if (!valid_ident(t, eq ? (size_t)(eq - t) : strlen(t), "_-.")) {
                snprintf(why, why_sz, "malformed module option");
                return 0;
            }
            if (eq && !valid_ident(eq + 1, strlen(eq + 1), "_-.,:")) {
                snprintf(why, why_sz, "module option values may only contain [A-Za-z0-9_.,:-]");
                return 0;
            }
        }
        return 1;
    }
    snprintf(why, why_sz, "'%s' is not allowed (only options/blacklist)", kw);
    return 0;
}

/* sysctl.d: networking, VM tuning and inotify limits only (no
 * kernel.core_pattern / kernel.modprobe style usermode helpers). */
static int v_sysctl(const char *line, char *why, size_t why_sz) {
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#' || *p == ';') return 1;
    if (*p == '-') p++;
    const char *eq = strchr(p, '=');
    if (!eq) {
        snprintf(why, why_sz, "expected key = value");
        return 0;
    }
    const char *ke = eq;
    while (ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
    if (!valid_ident(p, (size_t)(ke - p), "._-/*")) {
        snprintf(why, why_sz, "malformed sysctl key");
        return 0;
    }
    static const char *const prefixes[] = { "net.", "vm.", "fs.inotify.", "fs.file-max", NULL };
    for (size_t i = 0; prefixes[i]; i++) {
        if (strncmp(p, prefixes[i], strlen(prefixes[i])) == 0) {
            if (!valid_ident(skip_ws(eq + 1), strlen(skip_ws(eq + 1)), " _-.:,")) {
                snprintf(why, why_sz, "sysctl values may only contain [A-Za-z0-9 _.:,-]");
                return 0;
            }
            return 1;
        }
    }
    snprintf(why, why_sz, "only net.*, vm.*, fs.inotify.*, fs.file-max sysctls are allowed");
    return 0;
}

/* resolv.conf: resolver directives only. */
static int v_resolv(const char *line, char *why, size_t why_sz) {
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#' || *p == ';') return 1;
    static const char *const kws[] = { "nameserver ", "search ", "domain ", "options ", "sortlist ", NULL };
    for (size_t i = 0; kws[i]; i++) {
        if (strncmp(p, kws[i], strlen(kws[i])) == 0) return 1;
    }
    snprintf(why, why_sz, "expected nameserver/search/domain/options/sortlist");
    return 0;
}

/* One keyring file directly in a root-owned keyring directory. apt follows
 * ".." and takes lists of paths (measured with apt 3.0), so a prefix check
 * alone would let a source name a key that the AI wrote. */
static int apt_keyring_ok(const char *p, size_t n) {
    static const char *const dirs[] = {
        "/usr/share/keyrings/", "/etc/apt/keyrings/", "/etc/apt/trusted.gpg.d/", NULL
    };
    for (size_t i = 0; dirs[i]; i++) {
        size_t dl = strlen(dirs[i]);
        if (n > dl && strncmp(p, dirs[i], dl) == 0) {
            return p[dl] != '.' && valid_ident(p + dl, n - dl, "_-.+");
        }
    }
    return 0;
}

/* apt one-line sources: deb/deb-src over http(s) only, no trust overrides,
 * Signed-By only from system keyring directories. */
static int v_apt(const char *line, char *why, size_t why_sz) {
    if (is_comment_or_blank(line)) return 1;
    const char *p = skip_ws(line);
    if (strncmp(p, "deb ", 4) == 0) p += 4;
    else if (strncmp(p, "deb-src ", 8) == 0) p += 8;
    else {
        snprintf(why, why_sz, "only deb/deb-src lines are allowed");
        return 0;
    }
    p = skip_ws(p);
    if (*p == '[') {
        const char *e = strchr(p, ']');
        if (!e) {
            snprintf(why, why_sz, "unterminated [options]");
            return 0;
        }
        char opts[512];
        size_t n = (size_t)(e - p - 1);
        if (n >= sizeof(opts)) n = sizeof(opts) - 1;
        memcpy(opts, p + 1, n);
        opts[n] = '\0';
        char *save = NULL;
        for (char *t = strtok_r(opts, " \t", &save); t; t = strtok_r(NULL, " \t", &save)) {
            if (strncmp(t, "arch=", 5) == 0) continue;
            if (strncmp(t, "signed-by=", 10) == 0) {
                const char *k = t + 10;
                size_t kn = strcspn(k, ",");
                while (apt_keyring_ok(k, kn) && k[kn] == ',') {
                    k += kn + 1;
                    kn = strcspn(k, ",");
                }
                if (apt_keyring_ok(k, kn)) continue;
            }
            snprintf(why, why_sz, "apt option '%s' is not allowed", t);
            return 0;
        }
        p = skip_ws(e + 1);
    }
    if (strncmp(p, "http://", 7) != 0 && strncmp(p, "https://", 8) != 0) {
        snprintf(why, why_sz, "repository URI must be http(s)://");
        return 0;
    }
    return 1;
}

/* What a multi-line format needs to remember between lines. Reset by
 * validate_content() for each file. */
static struct {
    int field;    /* deb822: index into deb822_fields, -1 = none (blank line) */
    unsigned have;/* deb822: fields with a value in this stanza */
    int stanzas;
    int section;  /* networkd: index into net_sections, -1 = none yet */
    int matches;  /* networkd: settings in [Match] */
} doc;

/* apt deb822 sources (*.sources): the same rules as for the one-line format.
 * Trusted, Allow-Insecure, Allow-Weak, Check-Valid-Until and every other
 * field that is not listed is refused, and so is a key block in Signed-By. */
enum { F_TYPES, F_URIS, F_SUITES, F_COMPONENTS, F_SIGNED, F_ENABLED, F_WORDS };
static const struct { const char *name; int kind; } deb822_fields[] = {
    { "Types", F_TYPES }, { "URIs", F_URIS }, { "Suites", F_SUITES },
    { "Components", F_COMPONENTS }, { "Signed-By", F_SIGNED }, { "Enabled", F_ENABLED },
    { "Architectures", F_WORDS }, { "Languages", F_WORDS }, { NULL, 0 }
};

static int apt_uri_ok(const char *w) {
    /* Debian's cloud images: a mirror list that only root can write. */
    static const char mirrors[] = "mirror+file:///etc/apt/mirrors/";
    size_t n = sizeof(mirrors) - 1;
    if (strncmp(w, mirrors, n) == 0) {
        return w[n] != '.' && valid_ident(w + n, strlen(w + n), "_-.");
    }
    if (strncmp(w, "http://", 7) != 0 && strncmp(w, "https://", 8) != 0) return 0;
    return strpbrk(w, "\"'\\<>[]") == NULL;
}

static int deb822_stanza_end(char *why, size_t why_sz) {
    const unsigned need = 1u << F_TYPES | 1u << F_URIS | 1u << F_SUITES;
    if (doc.have && (doc.have & need) != need) {
        snprintf(why, why_sz, "every entry needs Types, URIs and Suites");
        return 0;
    }
    doc.have = 0;
    doc.field = -1;
    return 1;
}

static int v_deb822(const char *line, char *why, size_t why_sz) {
    if (line[0] == '#') return 1;
    if (line[0] == '\0') return deb822_stanza_end(why, why_sz);
    const char *val = line;
    if (line[0] == ' ' || line[0] == '\t') {
        /* Continuation of the field above, also across comments. */
        if (doc.field < 0 || *skip_ws(line) == '\0') {
            snprintf(why, why_sz, "indented line without a field above it, or only spaces");
            return 0;
        }
    } else {
        const char *colon = strchr(line, ':');
        size_t n = colon ? (size_t)(colon - line) : 0;
        int f = -1;
        for (int i = 0; n && deb822_fields[i].name; i++) {
            if (strlen(deb822_fields[i].name) == n && strncasecmp(line, deb822_fields[i].name, n) == 0) f = i;
        }
        if (f < 0) {
            snprintf(why, why_sz, "field '%.*s' is not allowed", n ? (int)(n > 60 ? 60 : n) : 20, line);
            return 0;
        }
        if (doc.have == 0) doc.stanzas++;
        doc.field = f;
        val = colon + 1;
    }
    int kind = deb822_fields[doc.field].kind;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", val);
    char *save = NULL;
    for (char *w = strtok_r(buf, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
        int ok;
        switch (kind) {
        case F_TYPES:   ok = strcmp(w, "deb") == 0 || strcmp(w, "deb-src") == 0; break;
        case F_URIS:    ok = apt_uri_ok(w); break;
        case F_SIGNED:  ok = apt_keyring_ok(w, strlen(w)); break;
        case F_ENABLED: ok = strcmp(w, "yes") == 0 || strcmp(w, "no") == 0; break;
        default:        ok = valid_ident(w, strlen(w), "_-./~+:$()"); break;
        }
        if (!ok) {
            snprintf(why, why_sz, "'%.80s' is not allowed in %s", w, deb822_fields[doc.field].name);
            return 0;
        }
        doc.have |= 1u << kind;
    }
    return 1;
}

static int end_deb822(char *why, size_t why_sz) {
    if (!deb822_stanza_end(why, why_sz)) return 0;
    if (doc.stanzas == 0) {
        snprintf(why, why_sz, "no source in the file");
        return 0;
    }
    return 1;
}

/* systemd-networkd *.network: addresses, routes, DNS and DHCP client settings
 * of existing links. Left out on purpose: NFTSet= (would add to ULA's own
 * firewall sets), DHCPServer/IPv6SendRA (serving other machines), IPForward,
 * IPMasquerade, tunnels and everything not listed. */
static const char *const net_match[] = {
    "Name", "MACAddress", "PermanentMACAddress", "Path", "Driver", "Type", "Kind",
    "WLANInterfaceType", "SSID", "BSSID", "Host", "Virtualization", "Architecture", NULL
};
static const char *const net_link[] = {
    "MACAddress", "MTUBytes", "ARP", "Multicast", "AllMulticast", "Unmanaged",
    "RequiredForOnline", "RequiredFamilyForOnline", "ActivationPolicy", NULL
};
static const char *const net_network[] = {
    "Description", "DHCP", "Address", "Gateway", "DNS", "Domains", "DNSDefaultRoute", "NTP",
    "LLMNR", "MulticastDNS", "DNSOverTLS", "DNSSEC", "LinkLocalAddressing", "IPv6AcceptRA",
    "IPv6PrivacyExtensions", "IPv6LinkLocalAddressGenerationMode", "IPv6DuplicateAddressDetection",
    "IPv6MTUBytes", "LLDP", "ConfigureWithoutCarrier", "IgnoreCarrierLoss", "KeepConfiguration",
    "VLAN", "Bridge", "Bond", NULL
};
static const char *const net_address[] = {
    "Address", "Peer", "Broadcast", "Label", "PreferredLifetime", "Scope", "RouteMetric",
    "DuplicateAddressDetection", "AddPrefixRoute", NULL
};
static const char *const net_route[] = {
    "Gateway", "GatewayOnLink", "Destination", "Source", "Metric", "PreferredSource", "Scope",
    "Type", "MTUBytes", "IPv6Preference", NULL
};
static const char *const net_dhcp4[] = {
    "UseDNS", "UseNTP", "UseDomains", "UseRoutes", "UseGateway", "UseMTU", "UseHostname",
    "RouteMetric", "ClientIdentifier", "SendHostname", "Hostname", "Anonymize", "SendRelease", NULL
};
static const char *const net_dhcp6[] = {
    "UseDNS", "UseNTP", "UseDomains", "UseAddress", "UseHostname", "UseDelegatedPrefix",
    "WithoutRA", "RapidCommit", NULL
};
static const char *const net_ra[] = {
    "UseDNS", "UseDomains", "UseGateway", "UseRoutePrefix", "UseAutonomousPrefix",
    "UseOnLinkPrefix", "UseMTU", "DHCPv6Client", "RouteMetric", NULL
};
static const struct { const char *name; const char *const *keys; } net_sections[] = {
    { "[Match]", net_match }, { "[Link]", net_link }, { "[Network]", net_network },
    { "[Address]", net_address }, { "[Route]", net_route }, { "[DHCPv4]", net_dhcp4 },
    { "[DHCPv6]", net_dhcp6 }, { "[IPv6AcceptRA]", net_ra }, { NULL, NULL }
};

static int v_network(const char *line, char *why, size_t why_sz) {
    /* systemd joins lines at a trailing backslash; no listed setting needs one. */
    if (strchr(line, '\\')) {
        snprintf(why, why_sz, "backslashes are not allowed");
        return 0;
    }
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#' || *p == ';') return 1;
    size_t n = strlen(p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
    if (*p == '[') {
        for (int i = 0; net_sections[i].name; i++) {
            if (strlen(net_sections[i].name) == n && strncmp(p, net_sections[i].name, n) == 0) {
                doc.section = i;
                return 1;
            }
        }
        snprintf(why, why_sz, "section '%.*s' is not allowed", (int)(n > 60 ? 60 : n), p);
        return 0;
    }
    const char *eq = strchr(p, '=');
    if (!eq || doc.section < 0) {
        snprintf(why, why_sz, "expected a [Section], then Key=value");
        return 0;
    }
    size_t k = (size_t)(eq - p);
    while (k > 0 && (p[k - 1] == ' ' || p[k - 1] == '\t')) k--;
    const char *const *keys = net_sections[doc.section].keys;
    for (size_t i = 0; keys[i]; i++) {
        if (strlen(keys[i]) == k && strncmp(p, keys[i], k) == 0) {
            if (doc.section == 0 && *skip_ws(eq + 1) != '\0') doc.matches++;
            return 1;
        }
    }
    snprintf(why, why_sz, "'%.*s' is not allowed in %s", (int)(k > 60 ? 60 : k), p, net_sections[doc.section].name);
    return 0;
}

static int end_network(char *why, size_t why_sz) {
    if (doc.matches > 0) return 1;
    snprintf(why, why_sz, "[Match] must name the links (for example Name=enp1s0)");
    return 0;
}

/* pacman mirrorlist: Server = http(s)://... only. */
static int v_mirrorlist(const char *line, char *why, size_t why_sz) {
    if (is_comment_or_blank(line)) return 1;
    const char *p = skip_ws(line);
    if (strncmp(p, "Server", 6) == 0) {
        p = skip_ws(p + 6);
        if (*p == '=') {
            p = skip_ws(p + 1);
            if (strncmp(p, "http://", 7) == 0 || strncmp(p, "https://", 8) == 0) return 1;
        }
    }
    snprintf(why, why_sz, "only 'Server = http(s)://...' lines are allowed");
    return 0;
}

/* /etc/default/grub is sourced as shell by grub-mkconfig (as root), so
 * values may not contain shell syntax, and kernel parameters that change
 * init, LSMs or drop to a root shell are refused. */
static int grub_param_denied(const char *t) {
    static const char *const prefixes[] = {
        "init=", "rdinit=", "lsm=", "security=", "selinux=", "apparmor=", "enforcing=",
        "module.sig_enforce", "loadpin.", "lockdown=", "ima_", "systemd.", "rd.shell",
        "rd.break", "rd.emergency", "rd.rescue", "rd.debug", "rd.systemd.", "kgdb", "sysrq_always_enabled",
        "single", "emergency", "rescue", "debug_shell", NULL
    };
    for (size_t i = 0; prefixes[i]; i++) {
        if (strncmp(t, prefixes[i], strlen(prefixes[i])) == 0) return 1;
    }
    static const char *const exact[] = { "1", "s", "S", "-s", "b", NULL };
    for (size_t i = 0; exact[i]; i++) {
        if (strcmp(t, exact[i]) == 0) return 1;
    }
    return 0;
}

/* Distribution defaults for GRUB_DISTRIBUTOR, accepted only byte for byte.
 * They run a command substitution, which the rules below refuse, but they
 * only print the distribution name (lsb_release, or /etc/os-release, which
 * ula-etc-patch cannot write). Without them ULA could not edit a stock
 * /etc/default/grub, and a rollback to it could not rebuild grub.cfg (found
 * on a Debian 13 VM). Taken from the Debian grub2 sources:
 * 2.06 (Debian 11/12, and images built from them) and 2.12+ (Debian 13+,
 * Kali). Any other command substitution is still refused. */
static const char *const grub_stock_lines[] = {
    "GRUB_DISTRIBUTOR=`lsb_release -i -s 2> /dev/null || echo Debian`",
    "GRUB_DISTRIBUTOR=`( . /etc/os-release && echo ${NAME} )`",
    NULL
};

static int v_grub(const char *line, char *why, size_t why_sz) {
    if (is_comment_or_blank(line)) return 1;
    for (size_t i = 0; grub_stock_lines[i]; i++) {
        if (strcmp(line, grub_stock_lines[i]) == 0) return 1;
    }
    const char *p = skip_ws(line);
    static const char *const keys[] = {
        "GRUB_DEFAULT", "GRUB_SAVEDEFAULT", "GRUB_TIMEOUT", "GRUB_TIMEOUT_STYLE", "GRUB_DISTRIBUTOR",
        "GRUB_CMDLINE_LINUX", "GRUB_CMDLINE_LINUX_DEFAULT", "GRUB_DISABLE_OS_PROBER",
        "GRUB_DISABLE_RECOVERY", "GRUB_DISABLE_SUBMENU", "GRUB_GFXMODE", "GRUB_GFXPAYLOAD_LINUX",
        "GRUB_TERMINAL", "GRUB_TERMINAL_INPUT", "GRUB_TERMINAL_OUTPUT", "GRUB_SERIAL_COMMAND",
        "GRUB_RECORDFAIL_TIMEOUT", "GRUB_HIDDEN_TIMEOUT", "GRUB_HIDDEN_TIMEOUT_QUIET",
        /* Appearance and boot-loader options distributions ship by default
         * (Manjaro: theme, colours, preloaded GRUB modules). None of them
         * runs code on the booted system. Keys that load code (early
         * initrds, Xen command lines) stay refused. */
        "GRUB_PRELOAD_MODULES", "GRUB_THEME", "GRUB_BACKGROUND", "GRUB_COLOR_NORMAL",
        "GRUB_COLOR_HIGHLIGHT", "GRUB_INIT_TUNE", "GRUB_ENABLE_CRYPTODISK",
        "GRUB_DISABLE_LINUX_UUID", "GRUB_DISABLE_LINUX_PARTUUID", "GRUB_DISABLE_UUID", NULL
    };
    const char *eq = strchr(p, '=');
    if (!eq) {
        snprintf(why, why_sz, "expected GRUB_KEY=value");
        return 0;
    }
    size_t klen = (size_t)(eq - p);
    int known = 0;
    for (size_t i = 0; keys[i]; i++) {
        if (strlen(keys[i]) == klen && strncmp(p, keys[i], klen) == 0) known = 1;
    }
    if (!known) {
        snprintf(why, why_sz, "GRUB key '%.*s' is not allowed", (int)klen, p);
        return 0;
    }
    char val[1024];
    snprintf(val, sizeof(val), "%s", eq + 1);
    size_t vl = strlen(val);
    if (vl >= 2 && ((val[0] == '"' && val[vl - 1] == '"') || (val[0] == '\'' && val[vl - 1] == '\''))) {
        memmove(val, val + 1, vl - 2);
        val[vl - 2] = '\0';
    } else if (strpbrk(val, " \t")) {
        /* Unquoted, "GRUB_TIMEOUT=5 cmd" is an assignment prefix for a
         * command that grub-mkconfig would run as root. */
        snprintf(why, why_sz, "unquoted GRUB value with whitespace (quote it)");
        return 0;
    }
    for (const char *c = val; *c; c++) {
        if (strncmp(c, "{{ULA_SECRET:", 13) == 0) {
            /* Placeholder: name is validated later; secrets are single-line, no control chars. */
            const char *end = strstr(c, "}}");
            if (end) {
                c = end + 1;
                continue;
            }
        }
        if (strchr("$`\\\"';|&<>(){}*?!~#", *c)) {
            snprintf(why, why_sz, "shell metacharacter '%c' in GRUB value", *c);
            return 0;
        }
    }
    if (klen >= 18 && strncmp(p, "GRUB_CMDLINE_LINUX", 18) == 0) {
        char *save = NULL;
        for (char *t = strtok_r(val, " \t", &save); t; t = strtok_r(NULL, " \t", &save)) {
            if (grub_param_denied(t)) {
                snprintf(why, why_sz, "kernel parameter '%s' is not allowed", t);
                return 0;
            }
        }
    }
    return 1;
}

/* Keys whose value may be a {{ULA_SECRET:...}} placeholder. Secrets are
 * refused anywhere else: a secret in a module option, sysctl or kernel
 * command line ends up world-readable (/sys/module, /proc/sys,
 * /proc/cmdline), and one in an identity/ssid field is sent in clear to
 * whatever network the profile names. */
static const char *const wpa_secret_keys[] = {
    "psk", "password", "sae_password", "private_key_passwd", "private_key2_passwd",
    "wep_key0", "wep_key1", "wep_key2", "wep_key3", NULL
};
static const char *const nm_secret_keys[] = {
    "psk", "password", "pin", "leap-password", "private-key-password",
    "phase2-private-key-password", "wep-key0", "wep-key1", "wep-key2", "wep-key3", NULL
};

struct etc_target {
    const char *pattern;   /* fnmatch(3) pattern relative to the etc root */
    line_validator validate;
    mode_t forced_mode;    /* 0 = caller's choice (0644/0600) */
    const char *const *secret_keys; /* NULL = no secrets allowed in this target */
    int (*finish)(char *why, size_t why_sz); /* check after the last line, or NULL */
};

static const struct etc_target etc_targets[] = {
    { "NetworkManager/system-connections/*.nmconnection", v_nmconnection, 0600, nm_secret_keys, NULL },
    { "wpa_supplicant.conf",        v_wpa,        0600, wpa_secret_keys, NULL },
    { "wpa_supplicant/*.conf",      v_wpa,        0600, wpa_secret_keys, NULL },
    { "modprobe.d/*.conf",          v_modprobe,   0, NULL, NULL },
    { "sysctl.d/*.conf",            v_sysctl,     0, NULL, NULL },
    { "resolv.conf",                v_resolv,     0, NULL, NULL },
    { "apt/sources.list",           v_apt,        0, NULL, NULL },
    { "apt/sources.list.d/*.list",  v_apt,        0, NULL, NULL },
    { "apt/sources.list.d/*.sources", v_deb822,   0, NULL, end_deb822 },
    /* networkd reads its files as its own user: 0600 would hide them. */
    { "systemd/network/*.network",  v_network,    0644, NULL, end_network },
    { "pacman.d/mirrorlist",        v_mirrorlist, 0, NULL, NULL },
    { "default/grub",               v_grub,       0, NULL, NULL },
};

/* A line containing a placeholder must be exactly `key=<placeholder>` or
 * `key="<placeholder>"` with key in the target's secret_keys list. */
static int check_secret_placement(const struct etc_target *t, const char *line,
                                  char *why, size_t why_sz) {
    if (!strstr(line, "{{ULA_SECRET:")) return 1;
    if (!t->secret_keys) {
        snprintf(why, why_sz, "secrets may only be injected into Wi-Fi profiles");
        return 0;
    }
    const char *p = skip_ws(line);
    const char *eq = strchr(p, '=');
    if (!eq) {
        snprintf(why, why_sz, "secret placeholder outside key=value");
        return 0;
    }
    const char *ke = eq;
    while (ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
    size_t klen = (size_t)(ke - p);
    int key_ok = 0;
    for (size_t i = 0; t->secret_keys[i]; i++) {
        if (strlen(t->secret_keys[i]) == klen && strncmp(p, t->secret_keys[i], klen) == 0) key_ok = 1;
    }
    if (!key_ok) {
        snprintf(why, why_sz, "secret placeholder not allowed in key '%.*s'", (int)klen, p);
        return 0;
    }
    char val[1024];
    snprintf(val, sizeof(val), "%s", skip_ws(eq + 1));
    size_t vl = strlen(val);
    while (vl > 0 && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) val[--vl] = '\0';
    if (vl >= 2 && val[0] == '"' && val[vl - 1] == '"') {
        memmove(val, val + 1, vl - 2);
        val[vl - 2] = '\0';
        vl -= 2;
    }
    if (vl < 15 || strncmp(val, "{{ULA_SECRET:", 13) != 0 || strcmp(val + vl - 2, "}}") != 0 ||
        strstr(val + 13, "{{") || strstr(val + 13, "}}") != val + vl - 2) {
        snprintf(why, why_sz, "a secret must be the whole value of '%.*s'", (int)klen, p);
        return 0;
    }
    return 1;
}

static const struct etc_target *find_etc_target(const char *rel) {
    if (!rel || rel[0] == '\0' || rel[0] == '/' || strstr(rel, "//")) return NULL;
    for (size_t i = 0; i < sizeof(etc_targets) / sizeof(etc_targets[0]); i++) {
        if (fnmatch(etc_targets[i].pattern, rel, FNM_PATHNAME | FNM_PERIOD) == 0) {
            return &etc_targets[i];
        }
    }
    return NULL;
}

/* Returns 1 if every line of buf passes the target's validator. */
static int validate_content(const struct etc_target *t, const char *buf, size_t len,
                            char *why, size_t why_sz) {
    if (memchr(buf, '\0', len)) {
        snprintf(why, why_sz, "NUL byte in template");
        return 0;
    }
    const char *p = buf;
    int lineno = 0;
    memset(&doc, 0, sizeof(doc));
    doc.field = doc.section = -1;
    while (*p) {
        lineno++;
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        /* Multi-line formats: a line of "\r" is blank to us but not to apt. */
        if (n > 0 && p[n - 1] == '\r' && !t->finish) n--;
        if (n >= 1024) {
            snprintf(why, why_sz, "line %d longer than 1023 bytes", lineno);
            return 0;
        }
        char line[1024];
        memcpy(line, p, n);
        line[n] = '\0';
        for (size_t i = 0; i < n; i++) {
            if ((unsigned char)line[i] < 0x20 && line[i] != '\t') {
                snprintf(why, why_sz, "control character on line %d", lineno);
                return 0;
            }
        }
        char reason[160] = "";
        if (!t->validate(line, reason, sizeof(reason)) ||
            !check_secret_placement(t, line, reason, sizeof(reason))) {
            snprintf(why, why_sz, "line %d: %s", lineno, reason);
            return 0;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return t->finish ? t->finish(why, why_sz) : 1;
}

/* Templates are read as root, so they must come from a location the worker
 * (or ulad's task recorder) owns, never from an arbitrary path such as
 * /etc/shadow. Checked on the opened fd, so symlink swaps cannot redirect. */
#define TEMPLATE_WORKSPACE "/var/lib/ula/workspace/"

static int is_workspace_owner(uid_t uid) {
    static const char *const names[] = { "ula", "ulad", NULL };
    for (size_t i = 0; names[i]; i++) {
        struct passwd *pw = getpwnam(names[i]);
        if (pw && pw->pw_uid == uid) return 1;
    }
    return 0;
}

static int open_template(const char *path, int restrict_roots) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size >= 16384) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    if (restrict_roots) {
        char link[64], real[4096];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, real, sizeof(real) - 1);
        if (n <= 0) {
            close(fd);
            errno = EACCES;
            return -1;
        }
        real[n] = '\0';
        static const char *const roots[] = { "/home/ula/", "/tmp/ula-work/", "/var/log/ula/tasks/", NULL };
        int ok = 0;
        for (size_t i = 0; roots[i]; i++) {
            if (strncmp(real, roots[i], strlen(roots[i])) == 0) ok = 1;
        }
        /* The workspace shares a file system with the vault: no hard links, and
         * only files that the worker or ulad made. */
        if (strncmp(real, TEMPLATE_WORKSPACE, strlen(TEMPLATE_WORKSPACE)) == 0 &&
            st.st_nlink == 1 && is_workspace_owner(st.st_uid)) ok = 1;
        if (!ok) {
            close(fd);
            errno = EPERM;
            return -1;
        }
    }
    return fd;
}

static int check_no_symlink_escape(const char *target, const char *allowed_root) {
    /* Walk parent directory using realpath + check leaf with lstat(O_NOFOLLOW semantics) */
    char copy_dir[1024];
    snprintf(copy_dir, sizeof(copy_dir), "%s", target);
    char *dir = dirname(copy_dir);
    char resolved_dir[4096]; /* realpath() may write up to PATH_MAX bytes */
    if (!realpath(dir, resolved_dir)) {
        return 0;
    }
    /* Compare against the root without its trailing slash so that targets
     * directly in the root (/etc/resolv.conf: dirname "/etc") are accepted. */
    size_t rl = strlen(allowed_root);
    while (rl > 1 && allowed_root[rl - 1] == '/') rl--;
    if (strncmp(resolved_dir, allowed_root, rl) != 0 ||
        (resolved_dir[rl] != '\0' && resolved_dir[rl] != '/')) {
        return 0;
    }
    struct stat st;
    if (lstat(target, &st) == 0 && S_ISLNK(st.st_mode)) {
        return 0; /* Target itself is a symlink */
    }
    return 1;
}

/* ---- Per-secret bindings ----------------------------------------------
 * The operator binds each secret to /etc target globs and a Wi-Fi SSID
 * (`ula secret bind`, file "secrets.bind" next to the vault: one
 * "name<TAB>glob<TAB>ssid[<TAB>eap-domain]" per line). A secret is injected
 * only when the target matches a binding's glob and the profile's SSID equals
 * that binding's SSID, so the AI cannot place a stored password into a
 * profile for a network it chose. EAP secrets also need the profile to verify
 * the server (system CA store + the bound domain). No binding = refused. */

#define MAX_PLACEHOLDERS 16

/* Bounded copy that always NUL-terminates (truncates silently). */
static void copy_str(char *dst, size_t dst_sz, const char *src) {
    size_t n = strnlen(src, dst_sz - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

struct placeholder_ctx {
    char name[48];
    int is_eap;      /* EAP password / private key passphrase */
    char ssid[64];   /* SSID of the profile/network block it sits in ("" = none) */
    int ca_ok;       /* scope pins the server CA to the system trust store */
    char domain[128];/* scope's single server domain match ("" = none or several) */
};

/* One NetworkManager profile, or one wpa_supplicant network={...} block. */
struct scope {
    char ssid[64];
    int ssid_count;
    int ca_trusted, ca_untrusted;
    char domain[128];
    int domain_count;
};

/* CA files/dirs must come from the root-owned system trust store, never from
 * a file the AI wrote (its own CA would let a rogue server pass). */
static int trusted_ca_path(const char *v) {
    static const char *const roots[] = {
        "/etc/ssl/certs/", "/etc/ca-certificates/", "/etc/pki/",
        "/usr/share/ca-certificates/", "/usr/local/share/ca-certificates/", NULL
    };
    if (strncmp(v, "file://", 7) == 0) v += 7;
    if (strstr(v, "..") || strstr(v, "//")) return 0;
    for (size_t i = 0; roots[i]; i++) {
        if (strncmp(v, roots[i], strlen(roots[i])) == 0) return 1;
    }
    return 0;
}

/* Splits "key=value" (value unquoted); returns 0 if the line is not key=value. */
static int split_kv(const char *line, char *key, size_t key_sz, char *val, size_t val_sz) {
    const char *p = skip_ws(line);
    const char *eq = strchr(p, '=');
    if (!eq || eq == p) return 0;
    size_t kl = (size_t)(eq - p);
    if (kl >= key_sz) kl = key_sz - 1;
    memcpy(key, p, kl);
    key[kl] = '\0';
    char v[512];
    size_t vl = strnlen(eq + 1, sizeof(v) - 1);
    memcpy(v, eq + 1, vl);
    v[vl] = '\0';
    while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) v[--vl] = '\0';
    if (vl >= 2 && v[0] == '"' && v[vl - 1] == '"') {
        v[vl - 1] = '\0';
        memmove(v, v + 1, vl - 1);
    }
    vl = strnlen(v, sizeof(v));
    if (vl >= val_sz) vl = val_sz - 1;
    memcpy(val, v, vl);
    val[vl] = '\0';
    return 1;
}

/* Records CA / domain settings of an EAP scope. */
static void note_eap_setting(struct scope *sc, int is_nm, const char *key, const char *val) {
    const char *ca1 = is_nm ? "ca-cert" : "ca_cert";
    const char *ca2 = is_nm ? "ca-path" : "ca_path";
    const char *dm1 = is_nm ? "domain-suffix-match" : "domain_suffix_match";
    const char *dm2 = is_nm ? "domain-match" : "domain_match";
    if (strcmp(key, ca1) == 0 || strcmp(key, ca2) == 0) {
        if (trusted_ca_path(val)) sc->ca_trusted = 1;
        else sc->ca_untrusted = 1;
    } else if (is_nm && strcmp(key, "system-ca-certs") == 0) {
        if (strcmp(val, "true") == 0) sc->ca_trusted = 1;
    } else if (strcmp(key, dm1) == 0 || strcmp(key, dm2) == 0) {
        copy_str(sc->domain, sizeof(sc->domain), val);
        sc->domain_count++;
    }
}

static void apply_scope(struct placeholder_ctx *ph, int from, int to, const struct scope *sc) {
    for (int i = from; i < to; i++) {
        copy_str(ph[i].ssid, sizeof(ph[i].ssid), sc->ssid);
        ph[i].ca_ok = sc->ca_trusted && !sc->ca_untrusted;
        if (sc->domain_count == 1 && !strpbrk(sc->domain, ";,")) {
            copy_str(ph[i].domain, sizeof(ph[i].domain), sc->domain);
        } else {
            ph[i].domain[0] = '\0';
        }
    }
}

/* Collect every {{ULA_SECRET:name}} in the template with the scope it
 * belongs to. NetworkManager keyfiles hold one profile: the single ssid= in
 * [wifi], EAP settings in [802-1x]. wpa_supplicant: the single ssid= and the
 * EAP settings of the network={...} block that holds the placeholder.
 * Returns the count, or -1 (why set) when an SSID is ambiguous. */
static int collect_placeholders(const struct etc_target *t, const char *tmpl,
                                struct placeholder_ctx *ph, char *why, size_t why_sz) {
    static const char *const wpa_eap_keys[] = { "password", "private_key_passwd", "private_key2_passwd", NULL };
    int is_nm = (t->validate == v_nmconnection);
    int n = 0;
    struct scope sc;
    memset(&sc, 0, sizeof(sc));
    int in_block = 0, block_first = 0;
    char section[64] = "";

    const char *p = tmpl;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (len > 0 && line[len - 1] == '\r') line[len - 1] = '\0';
        const char *s = skip_ws(line);
        char key[64] = "", val[256] = "";
        int is_kv = split_kv(s, key, sizeof(key), val, sizeof(val));

        if (is_nm) {
            if (s[0] == '[') {
                copy_str(section, sizeof(section), s);
            } else if (strcmp(section, "[wifi]") == 0 && is_kv && strcmp(key, "ssid") == 0) {
                copy_str(sc.ssid, sizeof(sc.ssid), val);
                sc.ssid_count++;
            } else if (strcmp(section, "[802-1x]") == 0 && is_kv) {
                note_eap_setting(&sc, 1, key, val);
            }
        } else {
            if (strncmp(s, "network={", 9) == 0) {
                in_block = 1;
                block_first = n;
                memset(&sc, 0, sizeof(sc));
            } else if (in_block && strcmp(s, "}") == 0) {
                if (n > block_first && sc.ssid_count != 1) {
                    snprintf(why, why_sz, "network block with secret '%s' must have exactly one ssid=",
                             ph[block_first].name);
                    return -1;
                }
                apply_scope(ph, block_first, n, &sc);
                in_block = 0;
            } else if (in_block && is_kv && strcmp(key, "ssid") == 0) {
                copy_str(sc.ssid, sizeof(sc.ssid), val);
                sc.ssid_count++;
            } else if (in_block && is_kv) {
                note_eap_setting(&sc, 0, key, val);
            }
        }

        const char *q = line;
        while ((q = strstr(q, "{{ULA_SECRET:")) != NULL) {
            const char *end = strstr(q + 13, "}}");
            if (!end) break;
            size_t nl2 = (size_t)(end - (q + 13));
            if (n >= MAX_PLACEHOLDERS || nl2 == 0 || nl2 >= sizeof(ph[n].name)) {
                snprintf(why, why_sz, "too many or malformed secret placeholders");
                return -1;
            }
            memset(&ph[n], 0, sizeof(ph[n]));
            memcpy(ph[n].name, q + 13, nl2);
            ph[n].name[nl2] = '\0';
            if (!is_nm && !in_block) {
                snprintf(why, why_sz, "secret '%s' outside a network={...} block", ph[n].name);
                return -1;
            }
            if (is_nm) {
                ph[n].is_eap = (strcmp(section, "[802-1x]") == 0);
            } else {
                for (size_t k = 0; wpa_eap_keys[k]; k++) {
                    if (strcmp(key, wpa_eap_keys[k]) == 0) ph[n].is_eap = 1;
                }
            }
            n++;
            q = end + 2;
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (!is_nm && in_block) {
        snprintf(why, why_sz, "unterminated network={ block");
        return -1;
    }
    if (is_nm && n > 0) {
        if (sc.ssid_count != 1) {
            snprintf(why, why_sz, "profile with a secret must have exactly one ssid= in [wifi]");
            return -1;
        }
        apply_scope(ph, 0, n, &sc);
    }
    return n;
}

/* Returns 1 if every placeholder has a binding matching rel and its SSID. */
static int check_bindings(const char *vault_path, const char *rel, const struct etc_target *t,
                          const char *tmpl, char *why, size_t why_sz) {
    struct placeholder_ctx ph[MAX_PLACEHOLDERS];
    int n = collect_placeholders(t, tmpl, ph, why, why_sz);
    if (n < 0) return 0;
    if (n == 0) return 1;

    char vdir[1024];
    copy_str(vdir, sizeof(vdir), vault_path);
    char bind_path[1100];
    snprintf(bind_path, sizeof(bind_path), "%s/secrets.bind", dirname(vdir));

    int fd = open(bind_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    FILE *f = NULL;
    if (fd >= 0) {
        /* Only the operator (via ulad) may write it: same owner as the vault
         * (ulad) or root, and not group/world-writable. */
        struct stat vst;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || (st.st_mode & 022) ||
            stat(vault_path, &vst) != 0 || (st.st_uid != 0 && st.st_uid != vst.st_uid)) {
            close(fd);
            snprintf(why, why_sz, "secrets.bind is not a private regular file owned by the vault owner");
            return 0;
        }
        f = fdopen(fd, "r");
        if (!f) close(fd);
    }

    for (int i = 0; i < n; i++) {
        int bound = 0, ok = 0;
        const char *eap_why = NULL;
        if (f) {
            rewind(f);
            char line[512];
            while (fgets(line, sizeof(line), f)) {
                size_t l = strlen(line);
                while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
                if (line[0] == '#' || line[0] == '\0') continue;
                char *t1 = strchr(line, '\t');
                if (!t1) continue;
                *t1 = '\0';
                char *t2 = strchr(t1 + 1, '\t');
                if (!t2) continue;
                *t2 = '\0';
                const char *glob = t1 + 1, *ssid = t2 + 1;
                const char *domain = "";
                char *t3 = strchr(t2 + 1, '\t');
                if (t3) {
                    *t3 = '\0';
                    domain = t3 + 1;
                }
                if (strcmp(line, ph[i].name) != 0) continue;
                bound = 1;
                if (fnmatch(glob, rel, FNM_PATHNAME | FNM_PERIOD) != 0 || ssid[0] == '\0' ||
                    strcmp(ssid, ph[i].ssid) != 0) {
                    continue;
                }
                if (ph[i].is_eap) {
                    /* EAP: the server must be verified against the system
                     * trust store and the operator-bound domain, or a rogue
                     * access point with the same SSID collects the secret. */
                    if (domain[0] == '\0') {
                        eap_why = "the binding has no EAP server domain (ula secret bind ... --eap-domain <domain>)";
                        continue;
                    }
                    if (!ph[i].ca_ok) {
                        eap_why = "the profile must verify the server against the system CA store "
                                  "(ca_cert/ca-cert under /etc/ssl/certs or similar, or system-ca-certs=true)";
                        continue;
                    }
                    if (strcmp(domain, ph[i].domain) != 0) {
                        eap_why = "the profile's single domain_suffix_match/domain-suffix-match must equal the bound EAP domain";
                        continue;
                    }
                }
                ok = 1;
                break;
            }
        }
        if (!ok) {
            if (f) fclose(f);
            if (!bound) {
                snprintf(why, why_sz,
                         "secret '%.47s' is not bound to any target; the operator must run: "
                         "ula secret bind %.47s <etc-target-glob> --ssid <ssid>",
                         ph[i].name, ph[i].name);
            } else if (eap_why) {
                snprintf(why, why_sz, "EAP secret '%.47s': %.200s", ph[i].name, eap_why);
            } else {
                snprintf(why, why_sz,
                         "secret '%.47s' is not bound to /etc/%.200s with this profile's SSID", ph[i].name, rel);
            }
            return 0;
        }
    }
    if (f) fclose(f);
    return 1;
}

static int lookup_vault_secret(const char *vault_path, const char *name, char *out, size_t out_sz) {
    FILE *f = fopen(vault_path, "r");
    if (!f) return 0;
    char line[1024];
    size_t nlen = strlen(name);
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        if (line[0] == '#' || line[0] == '\0') continue;
        if (strncmp(line, name, nlen) == 0 && (line[nlen] == '=' || line[nlen] == ':')) {
            snprintf(out, out_sz, "%s", line + nlen + 1);
            found = 1;
            break;
        }
    }
    explicit_bzero(line, sizeof(line));
    fclose(f);
    return found;
}

/* ---- --diff: preview the change for the approval request ---------------
 * Prints a unified diff between the current target and the template, with
 * {{ULA_SECRET:...}} placeholders left unresolved and the values of
 * password-type keys (and URL passwords) hidden on both sides: the current
 * file may hold secrets the vault does not know, and this output goes to the
 * operator's approval view and the task log. Nothing is written. */

#define DIFF_MAX_CUR_BYTES (256 * 1024)
#define DIFF_MAX_CELLS 4000000UL
#define DIFF_CONTEXT 3
#define DIFF_MAX_OUT_LINES 400

struct text_lines {
    char *buf;
    size_t len;
    char **line;
    unsigned char *in_secrets; /* line lies in a [*-secrets] section */
    int n;
};

static void free_lines(struct text_lines *t) {
    if (t->buf) explicit_bzero(t->buf, t->len);
    free(t->buf);
    free(t->line);
    free(t->in_secrets);
    t->buf = NULL;
    t->line = NULL;
    t->in_secrets = NULL;
    t->n = 0;
}

/* Splits a copy of src into lines (without '\n' or a trailing '\r'). */
static int split_lines(const char *src, size_t len, struct text_lines *t) {
    t->buf = malloc(len + 1);
    t->len = len;
    t->n = 0;
    t->line = NULL;
    if (!t->buf) return -1;
    memcpy(t->buf, src, len);
    t->buf[len] = '\0';
    int cap = 1;
    for (size_t i = 0; i < len; i++) if (t->buf[i] == '\n') cap++;
    t->line = calloc((size_t)cap, sizeof(char *));
    t->in_secrets = calloc((size_t)cap, 1);
    if (!t->line || !t->in_secrets) return -1;
    char *p = t->buf;
    int secrets_section = 0;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        size_t n = strlen(p);
        if (n > 0 && p[n - 1] == '\r') p[n - 1] = '\0';
        const char *q = skip_ws(p);
        if (*q == '[') {
            const char *close = strchr(q, ']');
            secrets_section = close && close - q > 8 && strncmp(close - 8, "-secrets", 8) == 0;
        }
        t->in_secrets[t->n] = (unsigned char)secrets_section;
        t->line[t->n++] = p;
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

/* Keys in secret-bearing targets whose values are hidden in previews. The
 * current file may be any NetworkManager profile (VPN, WireGuard, 802.1X),
 * not only one ULA wrote, so match broadly: a hidden path costs nothing, a
 * shown key leaks it to the approval view and the task log. */
static int looks_secret_key(const char *k, size_t n) {
    static const char *const keep[] = { "key-mgmt", "key_mgmt", "wep-key-type", "wep_tx_keyidx",
                                        "wep-tx-keyidx", "psk-flags", "password-flags", NULL };
    for (size_t i = 0; keep[i]; i++) {
        if (strlen(keep[i]) == n && strncmp(k, keep[i], n) == 0) return 0;
    }
    static const char *const sub[] = { "psk", "pass", "secret", "key", "pin", "token", NULL };
    char low[128];
    if (n >= sizeof(low)) return 1;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)k[i]);
    low[n] = '\0';
    for (size_t i = 0; sub[i]; i++) {
        if (strstr(low, sub[i])) return 1;
    }
    return 0;
}

/* Copies line to out, hiding secret values: in secret-bearing targets every
 * `key=value` whose key looks secret or that sits in a [*-secrets] section
 * (unless the value is a placeholder), and in every target the userinfo of
 * `scheme://user:pass@host` URLs. */
static void redact_line(const struct etc_target *t, const char *line, int in_secrets, char *out, size_t out_sz) {
    if (t->secret_keys) {
        const char *p = skip_ws(line);
        const char *eq = strchr(p, '=');
        if (eq && *p != '[' && *p != '#') {
            const char *ke = eq;
            while (ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
            const char *v = skip_ws(eq + 1);
            if (*v == '"') v++;
            if ((in_secrets || looks_secret_key(p, (size_t)(ke - p))) &&
                strncmp(v, "{{ULA_SECRET:", 13) != 0 && *v != '\0') {
                snprintf(out, out_sz, "%.*s<value hidden>", (int)(eq + 1 - line), line);
                return;
            }
        }
    }
    size_t o = 0;
    const char *p = line;
    while (*p && o + 1 < out_sz) {
        const char *s = strstr(p, "://");
        if (!s) break;
        const char *u = s + 3;
        size_t span = strcspn(u, "/ \t\"'");
        const char *at = memchr(u, '@', span);
        if (!at) {
            size_t n = (size_t)(u - p);
            if (n > out_sz - 1 - o) n = out_sz - 1 - o;
            memcpy(out + o, p, n);
            o += n;
            p = u;
            continue;
        }
        size_t n = (size_t)(u - p);
        if (n > out_sz - 1 - o) n = out_sz - 1 - o;
        memcpy(out + o, p, n);
        o += n;
        int w = snprintf(out + o, out_sz - o, "<credentials hidden>");
        if (w > 0) o += (size_t)w < out_sz - o ? (size_t)w : out_sz - 1 - o;
        p = at;
    }
    snprintf(out + o, out_sz - o, "%s", p);
}

struct diff_op {
    char kind; /* ' ', '-', '+' */
    int a, b;  /* line index in old / new (whichever applies) */
    int apos, bpos; /* lines of old / new consumed before this op */
};

/* LCS edit script; returns the op count, or -1 if the files are too large
 * to compare line by line (the caller then shows a full replacement). */
static int diff_ops(const struct text_lines *A, const struct text_lines *B, struct diff_op **out) {
    int n = A->n, m = B->n;
    if ((unsigned long)(n + 1) * (unsigned long)(m + 1) > DIFF_MAX_CELLS || n > 65000 || m > 65000) return -1;
    uint16_t *L = calloc((size_t)(n + 1) * (size_t)(m + 1), sizeof(uint16_t));
    struct diff_op *ops = calloc((size_t)(n + m + 1), sizeof(struct diff_op));
    if (!L || !ops) {
        free(L);
        free(ops);
        return -1;
    }
#define LCS(i, j) L[(size_t)(i) * (size_t)(m + 1) + (size_t)(j)]
    for (int i = n - 1; i >= 0; i--) {
        for (int j = m - 1; j >= 0; j--) {
            if (strcmp(A->line[i], B->line[j]) == 0) LCS(i, j) = (uint16_t)(LCS(i + 1, j + 1) + 1);
            else LCS(i, j) = LCS(i + 1, j) >= LCS(i, j + 1) ? LCS(i + 1, j) : LCS(i, j + 1);
        }
    }
    int i = 0, j = 0, k = 0;
    while (i < n || j < m) {
        ops[k].apos = i;
        ops[k].bpos = j;
        if (i < n && j < m && strcmp(A->line[i], B->line[j]) == 0) {
            ops[k].kind = ' '; ops[k].a = i++; ops[k].b = j++;
        } else if (j >= m || (i < n && LCS(i + 1, j) >= LCS(i, j + 1))) {
            ops[k].kind = '-'; ops[k].a = i++; ops[k].b = -1;
        } else {
            ops[k].kind = '+'; ops[k].a = -1; ops[k].b = j++;
        }
        k++;
    }
#undef LCS
    free(L);
    *out = ops;
    return k;
}

static int emit_line(int *budget, char kind, const struct etc_target *t, const char *line, int in_secrets) {
    if (*budget <= 0) return 0;
    char red[1200];
    redact_line(t, line, in_secrets, red, sizeof(red));
    printf("%c%s\n", kind, red);
    (*budget)--;
    return 1;
}

static void print_hunks(const struct etc_target *t, const struct text_lines *A, const struct text_lines *B,
                        const struct diff_op *ops, int nops, int *budget) {
    int s = 0;
    while (s < nops) {
        while (s < nops && ops[s].kind == ' ') s++;
        if (s >= nops) break;
        int start = s - DIFF_CONTEXT < 0 ? 0 : s - DIFF_CONTEXT;
        int e = s;
        for (;;) {
            while (e < nops && ops[e].kind != ' ') e++;
            int next = e;
            while (next < nops && ops[next].kind == ' ') next++;
            if (next < nops && next - e <= 2 * DIFF_CONTEXT) {
                e = next;
                continue;
            }
            break;
        }
        int end = e + DIFF_CONTEXT > nops ? nops : e + DIFF_CONTEXT;
        int ac = 0, bc = 0;
        for (int x = start; x < end; x++) {
            if (ops[x].kind != '+') ac++;
            if (ops[x].kind != '-') bc++;
        }
        int as = ac ? ops[start].apos + 1 : ops[start].apos;
        int bs = bc ? ops[start].bpos + 1 : ops[start].bpos;
        if (*budget <= 0) return;
        printf("@@ -%d,%d +%d,%d @@\n", as, ac, bs, bc);
        (*budget)--;
        for (int x = start; x < end; x++) {
            int fromB = ops[x].kind == '+';
            const char *line = fromB ? B->line[ops[x].b] : A->line[ops[x].a];
            int sec = fromB ? B->in_secrets[ops[x].b] : A->in_secrets[ops[x].a];
            if (!emit_line(budget, ops[x].kind, t, line, sec)) return;
        }
        s = end;
    }
}

/* Reads the current target (if any) into *cur. Returns 0 on success, 1 when
 * it does not exist, -1 on error (message printed). */
static int read_current(const char *target, char **cur, size_t *cur_len, mode_t *cur_mode, int *too_large, int *binary) {
    *cur = NULL;
    *cur_len = 0;
    *too_large = 0;
    *binary = 0;
    int fd = open(target, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) {
        if (errno == ENOENT) return 1;
        fprintf(stderr, "Cannot read current %s: %s\n", target, strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        fprintf(stderr, "SECURITY_DENY: current %s is not a regular file\n", target);
        return -2;
    }
    *cur_mode = st.st_mode & 07777;
    if (st.st_size > DIFF_MAX_CUR_BYTES) {
        *too_large = 1;
        *cur_len = (size_t)st.st_size;
        close(fd);
        return 0;
    }
    char *b = malloc((size_t)st.st_size + 1);
    if (!b) {
        close(fd);
        return -1;
    }
    size_t got = 0;
    while (got < (size_t)st.st_size) {
        ssize_t r = read(fd, b + got, (size_t)st.st_size - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    b[got] = '\0';
    if (memchr(b, '\0', got)) *binary = 1;
    *cur = b;
    *cur_len = got;
    return 0;
}

static int print_etc_diff(const char *target, const struct etc_target *t, const char *tmpl, size_t tlen,
                          mode_t new_mode, const char *secrets, const char *sha) {
    char *cur = NULL;
    size_t cur_len = 0;
    mode_t cur_mode = 0;
    int too_large = 0, binary = 0;
    int rc = read_current(target, &cur, &cur_len, &cur_mode, &too_large, &binary);
    if (rc == -2) return ULA_EXIT_POLICY;
    if (rc < 0) return ULA_EXIT_ERR;
    int exists = rc == 0;

    struct text_lines A = {0}, B = {0};
    if (split_lines(tmpl, tlen, &B) != 0 ||
        split_lines(exists && !too_large && !binary ? cur : "", exists && !too_large && !binary ? cur_len : 0, &A) != 0) {
        free_lines(&A);
        free_lines(&B);
        if (cur) explicit_bzero(cur, cur_len);
        free(cur);
        return ULA_EXIT_ERR;
    }
    if (cur) explicit_bzero(cur, cur_len);
    free(cur);

    struct diff_op *ops = NULL;
    int nops = (exists && (too_large || binary)) ? -1 : diff_ops(&A, &B, &ops);
    int added = 0, removed = 0;
    if (nops >= 0) {
        for (int x = 0; x < nops; x++) {
            if (ops[x].kind == '+') added++;
            if (ops[x].kind == '-') removed++;
        }
    } else {
        added = B.n;
        removed = A.n;
    }
    const char *status = !exists ? "new" : (nops >= 0 && added == 0 && removed == 0 ? "unchanged" : "changed");
    char before[8];
    if (exists) snprintf(before, sizeof(before), "%04o", (unsigned)cur_mode);
    else snprintf(before, sizeof(before), "none");

    printf("ETC_DIFF target=%s status=%s mode_before=%s mode_after=%04o added=%d removed=%d secrets=[%s] sha256=%s\n",
           target, status, before, (unsigned)new_mode, added, removed, secrets[0] ? secrets : "none", sha);
    int budget = DIFF_MAX_OUT_LINES;
    if (strcmp(status, "unchanged") != 0) {
        printf("--- %s\n+++ %s (after patch)\n", exists ? target : "/dev/null", target);
        if (nops >= 0) {
            print_hunks(t, &A, &B, ops, nops, &budget);
        } else {
            if (too_large) printf("ETC_DIFF_NOTE current file is %zu bytes, too large to compare; it is replaced by:\n", cur_len);
            else if (binary) printf("ETC_DIFF_NOTE current file is not text; it is replaced by:\n");
            else printf("ETC_DIFF_NOTE files too large to compare line by line; full replacement:\n");
            printf("@@ -%d,%d +1,%d @@\n", A.n ? 1 : 0, A.n, B.n);
            for (int x = 0; x < A.n && emit_line(&budget, '-', t, A.line[x], A.in_secrets[x]); x++) {}
            for (int x = 0; x < B.n && emit_line(&budget, '+', t, B.line[x], B.in_secrets[x]); x++) {}
        }
        if (budget <= 0) printf("ETC_DIFF_NOTE output cut after %d lines\n", DIFF_MAX_OUT_LINES);
    }
    if (t->secret_keys) {
        printf("ETC_DIFF_NOTE values of password/key settings are hidden; {{ULA_SECRET:...}} placeholders are filled in only when the patch is written\n");
    }
    free(ops);
    free_lines(&A);
    free_lines(&B);
    return ULA_EXIT_OK;
}

/* ------------------------------------------------------------------------
 * --grub-rebuild: regenerate grub.cfg from /etc/default/grub.
 *
 * grub-mkconfig sources /etc/default/grub as shell, as root, so the current
 * file is checked with the same validator as a write first: a file changed
 * by anything else (or a distribution default ULA does not accept) is
 * refused, not executed. The tool runs with a fixed argv and environment;
 * the old grub.cfg is kept as grub.cfg.ula-prev. grub-mkconfig itself
 * writes grub.cfg.new and replaces grub.cfg only after a syntax check.
 * ------------------------------------------------------------------------ */

static int copy_backup(int dirfd, const char *name, const char *backup) {
    int in = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (in < 0) return errno == ENOENT ? 0 : -1;
    struct stat st;
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (16 << 20)) {
        close(in);
        return -1;
    }
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", backup);
    (void)unlinkat(dirfd, tmp, 0);
    int out = openat(dirfd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (out < 0) {
        close(in);
        return -1;
    }
    char buf[65536];
    int ok = 1;
    ssize_t n;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        if (write(out, buf, (size_t)n) != n) {
            ok = 0;
            break;
        }
    }
    if (n < 0) ok = 0;
    close(in);
    if (fsync(out) != 0) ok = 0;
    if (close(out) != 0) ok = 0;
    if (ok && renameat(dirfd, tmp, dirfd, backup) != 0) ok = 0;
    if (!ok) {
        (void)unlinkat(dirfd, tmp, 0);
        return -1;
    }
    return 1;
}

static int grub_rebuild(void) {
    const char *etc_root = "/etc";
    const char *tool = NULL, *cfg_dir = NULL;
    char test_cfg_dir[PATH_MAX];
    if (geteuid() != 0) {
        const char *te = getenv("ULA_TEST_ETC_ROOT");
        const char *tb = getenv("ULA_TEST_BOOT_ROOT");
        const char *tt = getenv("ULA_TEST_GRUB_MKCONFIG");
        if (!te || !*te || !tb || !*tb || !tt || !*tt) {
            fprintf(stderr, "ula-etc-patch --grub-rebuild runs as root via ula-tierc-broker "
                            "(tests: set ULA_TEST_ETC_ROOT, ULA_TEST_BOOT_ROOT, ULA_TEST_GRUB_MKCONFIG)\n");
            return ULA_EXIT_UNAVAIL;
        }
        etc_root = te;
        if ((size_t)snprintf(test_cfg_dir, sizeof(test_cfg_dir), "%s/grub", tb) >= sizeof(test_cfg_dir) - 16) {
            return ULA_EXIT_USAGE;
        }
        tool = tt;
        cfg_dir = test_cfg_dir;
    } else {
        static const struct { const char *tool, *dir; } cands[] = {
            { "/usr/bin/grub-mkconfig", "/boot/grub" },
            { "/usr/sbin/grub-mkconfig", "/boot/grub" },
            { "/usr/sbin/grub2-mkconfig", "/boot/grub2" },
            { "/usr/bin/grub2-mkconfig", "/boot/grub2" },
        };
        for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]) && !tool; i++) {
            struct stat ds;
            if (access(cands[i].tool, X_OK) == 0 && lstat(cands[i].dir, &ds) == 0 && S_ISDIR(ds.st_mode)) {
                tool = cands[i].tool;
                cfg_dir = cands[i].dir;
            }
        }
        if (!tool) {
            fprintf(stderr, "UNAVAILABLE: no grub-mkconfig/grub2-mkconfig with /boot/grub or /boot/grub2 (not a GRUB system?)\n");
            return ULA_EXIT_UNAVAIL;
        }
    }

    /* 1. The file grub-mkconfig will source must pass the write validator. */
    char path[PATH_MAX];
    size_t rl = strlen(etc_root);
    while (rl > 1 && etc_root[rl - 1] == '/') rl--;
    if ((size_t)snprintf(path, sizeof(path), "%.*s/default/grub", (int)rl, etc_root) >= sizeof(path)) {
        return ULA_EXIT_USAGE;
    }
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s\n", path, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 256 * 1024) {
        close(fd);
        fprintf(stderr, "SECURITY_DENY: %s is not a regular file of at most 256 KiB\n", path);
        return ULA_EXIT_POLICY;
    }
    char *buf = calloc(1, (size_t)st.st_size + 1);
    if (!buf) {
        close(fd);
        return ULA_EXIT_ERR;
    }
    size_t got = 0;
    while (got < (size_t)st.st_size) {
        ssize_t n = read(fd, buf + got, (size_t)st.st_size - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    const struct etc_target *t = find_etc_target("default/grub");
    char why[256] = "";
    int valid = t && validate_content(t, buf, got, why, sizeof(why));
    int has_placeholder = strstr(buf, "{{ULA_SECRET:") != NULL;
    free(buf);
    if (!valid || has_placeholder) {
        fprintf(stderr, "SECURITY_DENY: %s has content ULA does not run (%s); grub-mkconfig sources it as root. "
                        "Rewrite it with ula-etc-patch --target /etc/default/grub first, or rebuild by hand.\n",
                path, valid ? "a secret placeholder" : why);
        return ULA_EXIT_POLICY;
    }

    /* 2. Keep the current grub.cfg. */
    int dfd = open(cfg_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) {
        fprintf(stderr, "UNAVAILABLE: cannot open %s: %s\n", cfg_dir, strerror(errno));
        return ULA_EXIT_UNAVAIL;
    }
    int b = copy_backup(dfd, "grub.cfg", "grub.cfg.ula-prev");
    close(dfd);
    if (b < 0) {
        fprintf(stderr, "cannot back up %s/grub.cfg; not rebuilding\n", cfg_dir);
        return ULA_EXIT_ERR;
    }

    /* 3. Fixed argv and environment; stdout goes to stderr so that stdout
     *    carries only the result line. */
    char cfg[PATH_MAX + 16];
    snprintf(cfg, sizeof(cfg), "%s/grub.cfg", cfg_dir);
    const char *slash = strrchr(tool, '/');
    char *argv[] = { (char *)(slash ? slash + 1 : tool), "-o", cfg, NULL };
    char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "LANG=C", "LC_ALL=C", NULL };
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return ULA_EXIT_ERR;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (devnull < 0 || dup2(devnull, STDIN_FILENO) < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) _exit(126);
        execve(tool, argv, envp);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return ULA_EXIT_ERR;
    }
    int rc = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
    if (rc != 0) {
        printf("GRUB_REBUILD_FAILED tool=%s rc=%d cfg=%s (grub-mkconfig keeps the previous file when it fails)\n", argv[0], rc, cfg);
        return ULA_EXIT_ERR;
    }
    printf("GRUB_REBUILD_OK cfg=%s tool=%s backup=%s\n", cfg, argv[0], b == 1 ? "grub.cfg.ula-prev" : "none");
    return ULA_EXIT_OK;
}

/* Keeps the previewed template in the task's patches/ directory as
 * <sha256>.tmpl, so reproduce.sh can replay exactly this template (it still
 * holds {{ULA_SECRET:...}} placeholders, never resolved values). As root the
 * task directory must lie under /var/log/ula/tasks/; the copy is created
 * O_EXCL|O_NOFOLLOW and given to the directory's owner (ulad) to read.
 * Failure only means no replay copy, so it is reported, not fatal. */
static void save_template_copy(const char *tmpl, size_t tlen, const char *sha) {
    const char *task_dir = getenv("ULA_TASK_DIR");
    if (!task_dir || task_dir[0] != '/') return;
    char real[4096];
    if (!realpath(task_dir, real)) return;
    if (geteuid() == 0 && strncmp(real, "/var/log/ula/tasks/", 19) != 0) {
        fprintf(stderr, "ETC_DIFF_NOTE task directory outside /var/log/ula/tasks; no replay copy kept\n");
        return;
    }
    int dfd = open(real, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) return;
    if (geteuid() == 0) {
        /* realpath() and open() are two steps; a parent swapped for a symlink
         * in between would move the copy elsewhere. Check what was opened. */
        char link[64], opened[4096];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", dfd);
        ssize_t n = readlink(link, opened, sizeof(opened) - 1);
        if (n <= 0) {
            close(dfd);
            return;
        }
        opened[n] = '\0';
        if (strncmp(opened, "/var/log/ula/tasks/", 19) != 0 || strchr(opened + 19, '/') != NULL) {
            fprintf(stderr, "ETC_DIFF_NOTE task directory moved; no replay copy kept\n");
            close(dfd);
            return;
        }
    }
    (void)mkdirat(dfd, "patches", 0750);
    int pfd = openat(dfd, "patches", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat dst;
    int have_owner = fstat(dfd, &dst) == 0;
    close(dfd);
    if (pfd < 0) return;
    if (geteuid() == 0 && have_owner && fchownat(pfd, "", dst.st_uid, dst.st_gid, AT_EMPTY_PATH) != 0) {
        fprintf(stderr, "ETC_DIFF_NOTE cannot hand patches/ to the task owner; no replay copy kept\n");
        close(pfd);
        return;
    }
    char name[80];
    snprintf(name, sizeof(name), "%s.tmpl", sha);
    int fd = openat(pfd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (fd < 0) { /* EEXIST: same content already kept */
        close(pfd);
        return;
    }
    int ok = write(fd, tmpl, tlen) == (ssize_t)tlen;
    if (ok && geteuid() == 0 && have_owner && fchown(fd, dst.st_uid, dst.st_gid) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (!ok) {
        /* Never leave a partial <sha>.tmpl: O_EXCL would keep it for good. */
        (void)unlinkat(pfd, name, 0);
        fprintf(stderr, "ETC_DIFF_NOTE replay copy of the template could not be written; none kept\n");
    }
    close(pfd);
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *target = NULL;
    const char *tmpl_path = NULL;
    mode_t mode = 0644;
    int mode_explicit = 0;
    int diff_mode = 0;
    const char *want_sha = NULL;
    int grub_mode = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--target") == 0 && i + 1 < argc) {
            target = argv[++i];
        } else if (strcmp(argv[i], "--template") == 0 && i + 1 < argc) {
            tmpl_path = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (strcmp(m, "0644") == 0 || strcmp(m, "644") == 0) {
                mode = 0644;
            } else if (strcmp(m, "0600") == 0 || strcmp(m, "600") == 0) {
                mode = 0600;
            } else {
                fprintf(stderr, "SECURITY_DENY: --mode must be 0644 or 0600\n");
                return ULA_EXIT_POLICY;
            }
            mode_explicit = 1;
        } else if (strcmp(argv[i], "--diff") == 0) {
            diff_mode = 1;
        } else if (strcmp(argv[i], "--grub-rebuild") == 0) {
            grub_mode = 1;
        } else if (strcmp(argv[i], "--sha256") == 0 && i + 1 < argc) {
            want_sha = argv[++i];
            size_t hl = strlen(want_sha);
            int hex_ok = hl == 64;
            for (size_t k = 0; k < hl && hex_ok; k++) {
                hex_ok = (want_sha[k] >= '0' && want_sha[k] <= '9') || (want_sha[k] >= 'a' && want_sha[k] <= 'f');
            }
            if (!hex_ok) {
                fprintf(stderr, "--sha256 needs 64 lowercase hex digits\n");
                return ULA_EXIT_USAGE;
            }
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (grub_mode) {
        if (target || tmpl_path || diff_mode || want_sha || mode_explicit) {
            fprintf(stderr, "--grub-rebuild takes no other options\n");
            return ULA_EXIT_USAGE;
        }
        return grub_rebuild();
    }
    if (!target || !tmpl_path) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *allowed_root = "/etc/";
    /* The only vault (owned by ulad, read here as root via ula-tierc-broker). */
    const char *vault_path = "/var/lib/ula/secrets.vault";
    const char *patch_out = NULL;
    int is_test_root = 0;

    if (geteuid() != 0) {
        const char *tr = getenv("ULA_TEST_ETC_ROOT");
        const char *vp = getenv("ULA_VAULT_PATH");
        if (tr && tr[0] != '\0') {
            allowed_root = tr;
            is_test_root = 1;
        }
        if (vp && vp[0] != '\0') vault_path = vp;
    }
    patch_out = geteuid() == 0 ? NULL : getenv("ULA_PATCH_OUT"); /* fopen follows symlinks: tests only */

    if (ula_has_path_traversal(target) || ula_has_path_traversal(tmpl_path)) {
        fprintf(stderr, "SECURITY_DENY: path traversal blocked\n");
        return ULA_EXIT_POLICY;
    }

    if (!is_test_root && ula_is_protected_etc_path(target)) {
        fprintf(stderr, "SECURITY_DENY: protected target path '%s' blocked\n", target);
        return ULA_EXIT_POLICY;
    }
    size_t root_len = strlen(allowed_root);
    if (strncmp(target, allowed_root, root_len) != 0) {
        fprintf(stderr, "SECURITY_DENY: target '%s' is outside %s\n", target, allowed_root);
        return ULA_EXIT_POLICY;
    }
    const char *rel = target + root_len;
    while (*rel == '/') rel++;
    const struct etc_target *etc_target = find_etc_target(rel);
    if (!etc_target) {
        fprintf(stderr, "SECURITY_DENY: '%s' is not an allowlisted ula-etc-patch target\n", target);
        return ULA_EXIT_POLICY;
    }

    if (!check_no_symlink_escape(target, allowed_root)) {
        fprintf(stderr, "SECURITY_DENY: symlink escape detected on '%s'\n", target);
        return ULA_EXIT_POLICY;
    }

    int tfd = open_template(tmpl_path, !is_test_root);
    if (tfd < 0) {
        int e = errno;
        fprintf(stderr, "%s template %s: %s\n", e == EPERM ? "SECURITY_DENY: refusing" : "Cannot open",
                tmpl_path, e == EPERM ? "must live under /home/ula, /tmp/ula-work, the task patches/ dir, or belong to ula in /var/lib/ula/workspace"
                                      : strerror(e));
        return e == EPERM ? ULA_EXIT_POLICY : ULA_EXIT_ERR;
    }

    char tmpl_buf[16384];
    size_t tlen = 0;
    for (;;) {
        ssize_t r = read(tfd, tmpl_buf + tlen, sizeof(tmpl_buf) - 1 - tlen);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        tlen += (size_t)r;
        if (tlen >= sizeof(tmpl_buf) - 1) break;
    }
    close(tfd);
    tmpl_buf[tlen] = '\0';

    char tmpl_sha[65];
    ula_sha256_hex(tmpl_buf, tlen, tmpl_sha);
    if (want_sha && strcmp(want_sha, tmpl_sha) != 0) {
        fprintf(stderr, "SECURITY_DENY: template changed since it was previewed (sha256 %s, approved %s)\n",
                tmpl_sha, want_sha);
        return ULA_EXIT_POLICY;
    }

    char why[512] = "";
    if (!validate_content(etc_target, tmpl_buf, tlen, why, sizeof(why))) {
        fprintf(stderr, "SECURITY_DENY: content rejected for %s (%s)\n", rel, why);
        return ULA_EXIT_POLICY;
    }
    if (!check_bindings(vault_path, rel, etc_target, tmpl_buf, why, sizeof(why))) {
        fprintf(stderr, "SECURITY_DENY: %s\n", why);
        return ULA_EXIT_POLICY;
    }

    /* Substitute {{ULA_SECRET:<name>}} strictly in memory */
    char out_buf[32768];
    char injected_names[512] = "";
    size_t o = 0;
    const char *p = tmpl_buf;
    int secrets_count = 0;

    while (*p != '\0' && o + 1 < sizeof(out_buf)) {
        if (strncmp(p, "{{ULA_SECRET:", 13) == 0) {
            const char *end = strstr(p + 13, "}}");
            if (!end || (size_t)(end - (p + 13)) >= 48) {
                explicit_bzero(out_buf, sizeof(out_buf));
                return ULA_EXIT_USAGE;
            }
            char sname[64];
            size_t slen = (size_t)(end - (p + 13));
            memcpy(sname, p + 13, slen);
            sname[slen] = '\0';
            if (!ula_validate_secret_name(sname)) {
                explicit_bzero(out_buf, sizeof(out_buf));
                return ULA_EXIT_USAGE;
            }
            char sval[512];
            int found_secret = lookup_vault_secret(vault_path, sname, sval, sizeof(sval));
            if (!found_secret) {
                explicit_bzero(out_buf, sizeof(out_buf));
                fprintf(stderr, "Vault secret '%s' not found\n", sname);
                return ULA_EXIT_ERR;
            }
            size_t vlen = strlen(sval);
            for (size_t k = 0; k < vlen; k++) {
                if ((unsigned char)sval[k] < 0x20 || sval[k] == 0x7f) {
                    explicit_bzero(sval, sizeof(sval));
                    explicit_bzero(out_buf, sizeof(out_buf));
                    fprintf(stderr, "SECURITY_DENY: vault secret '%s' contains control characters\n", sname);
                    return ULA_EXIT_POLICY;
                }
            }
            if (o + vlen >= sizeof(out_buf)) {
                explicit_bzero(sval, sizeof(sval));
                explicit_bzero(out_buf, sizeof(out_buf));
                return ULA_EXIT_ERR;
            }
            memcpy(out_buf + o, sval, vlen);
            o += vlen;
            explicit_bzero(sval, sizeof(sval));

            if (secrets_count > 0 && strlen(injected_names) + 2 < sizeof(injected_names)) {
                strcat(injected_names, ",");
            }
            strncat(injected_names, sname, sizeof(injected_names) - strlen(injected_names) - 1);
            secrets_count++;
            p = end + 2;
            continue;
        }
        out_buf[o++] = *p++;
    }
    out_buf[o] = '\0';

    (void)mode_explicit;
    if (etc_target->forced_mode) {
        mode = etc_target->forced_mode;
    }
    if (secrets_count > 0) {
        mode = 0600;
    }

    if (diff_mode) {
        /* Secrets were resolved above only to fail exactly as a real write
         * would (unknown name, control characters); the preview shows the
         * template with placeholders. */
        explicit_bzero(out_buf, sizeof(out_buf));
        int drc = print_etc_diff(target, etc_target, tmpl_buf, tlen, mode,
                                 secrets_count ? injected_names : "", tmpl_sha);
        if (drc == ULA_EXIT_OK) save_template_copy(tmpl_buf, tlen, tmpl_sha);
        return drc;
    }

    /* Atomic write via O_EXCL temp file + chmod + rename */
    char tmp_target[1088];
    snprintf(tmp_target, sizeof(tmp_target), "%s.ulatmp.%d", target, (int)getpid());
    int wfd = open(tmp_target, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (wfd < 0) {
        explicit_bzero(out_buf, sizeof(out_buf));
        fprintf(stderr, "Cannot create temp file %s: %s\n", tmp_target, strerror(errno));
        return ULA_EXIT_ERR;
    }
    ssize_t wr = write(wfd, out_buf, o);
    (void)fchmod(wfd, mode);
    close(wfd);
    explicit_bzero(out_buf, sizeof(out_buf));

    if (wr != (ssize_t)o) {
        unlink(tmp_target);
        return ULA_EXIT_ERR;
    }
    if (rename(tmp_target, target) != 0) {
        unlink(tmp_target);
        return ULA_EXIT_ERR;
    }

    /* Emit sanitized (unexpanded {{ULA_SECRET:...}}) template into patches/ if configured */
    if (patch_out && patch_out[0] != '\0') {
        FILE *pf = fopen(patch_out, "w");
        if (pf) {
            fwrite(tmpl_buf, 1, tlen, pf);
            fclose(pf);
        }
    }

    printf("PATCH_OK target=%s mode=%04o secrets_injected=[%s]\n",
           target, (unsigned)mode, secrets_count ? injected_names : "none");
    if (etc_target->validate == v_grub) {
        printf("GRUB_REBUILD_NEEDED the change takes effect after: ula-etc-patch --grub-rebuild\n");
    }
    return ULA_EXIT_OK;
}
