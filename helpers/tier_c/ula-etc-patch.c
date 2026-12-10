#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage: ula-etc-patch --target </etc/...> --template <file> [--mode 0644|0600]\n"
        "Writable targets (relative to /etc, each with a content validator):\n"
        "  NetworkManager/system-connections/*.nmconnection  wpa_supplicant.conf\n"
        "  wpa_supplicant/*.conf  modprobe.d/*.conf  sysctl.d/*.conf  resolv.conf\n"
        "  apt/sources.list  apt/sources.list.d/*.list  pacman.d/mirrorlist  default/grub\n");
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
            if (strncmp(t, "signed-by=", 10) == 0 &&
                (strncmp(t + 10, "/usr/share/keyrings/", 20) == 0 ||
                 strncmp(t + 10, "/etc/apt/keyrings/", 18) == 0 ||
                 strncmp(t + 10, "/etc/apt/trusted.gpg.d/", 23) == 0)) {
                continue;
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

static int v_grub(const char *line, char *why, size_t why_sz) {
    if (is_comment_or_blank(line)) return 1;
    const char *p = skip_ws(line);
    static const char *const keys[] = {
        "GRUB_DEFAULT", "GRUB_SAVEDEFAULT", "GRUB_TIMEOUT", "GRUB_TIMEOUT_STYLE", "GRUB_DISTRIBUTOR",
        "GRUB_CMDLINE_LINUX", "GRUB_CMDLINE_LINUX_DEFAULT", "GRUB_DISABLE_OS_PROBER",
        "GRUB_DISABLE_RECOVERY", "GRUB_DISABLE_SUBMENU", "GRUB_GFXMODE", "GRUB_GFXPAYLOAD_LINUX",
        "GRUB_TERMINAL", "GRUB_TERMINAL_INPUT", "GRUB_TERMINAL_OUTPUT", "GRUB_SERIAL_COMMAND",
        "GRUB_RECORDFAIL_TIMEOUT", NULL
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
};

static const struct etc_target etc_targets[] = {
    { "NetworkManager/system-connections/*.nmconnection", v_nmconnection, 0600, nm_secret_keys },
    { "wpa_supplicant.conf",        v_wpa,        0600, wpa_secret_keys },
    { "wpa_supplicant/*.conf",      v_wpa,        0600, wpa_secret_keys },
    { "modprobe.d/*.conf",          v_modprobe,   0, NULL },
    { "sysctl.d/*.conf",            v_sysctl,     0, NULL },
    { "resolv.conf",                v_resolv,     0, NULL },
    { "apt/sources.list",           v_apt,        0, NULL },
    { "apt/sources.list.d/*.list",  v_apt,        0, NULL },
    { "pacman.d/mirrorlist",        v_mirrorlist, 0, NULL },
    { "default/grub",               v_grub,       0, NULL },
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
    while (*p) {
        lineno++;
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n > 0 && p[n - 1] == '\r') n--;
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
    return 1;
}

/* Templates are read as root, so they must come from a location the worker
 * (or ulad's task recorder) owns, never from an arbitrary path such as
 * /etc/shadow. Checked on the opened fd, so symlink swaps cannot redirect. */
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

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    const char *target = NULL;
    const char *tmpl_path = NULL;
    mode_t mode = 0644;
    int mode_explicit = 0;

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
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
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
    patch_out = getenv("ULA_PATCH_OUT");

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
                tmpl_path, e == EPERM ? "must live under /home/ula, /tmp/ula-work or the task patches/ dir"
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

    char why[256] = "";
    if (!validate_content(etc_target, tmpl_buf, tlen, why, sizeof(why))) {
        fprintf(stderr, "SECURITY_DENY: content rejected for %s (%s)\n", rel, why);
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
    return ULA_EXIT_OK;
}
