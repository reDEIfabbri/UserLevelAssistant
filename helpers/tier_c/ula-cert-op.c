/* ula-cert-op: generate TLS, SSH and WireGuard keys on the root side and
 * print only public material (public key, certificate path, fingerprint,
 * CSR), via ula-tierc-broker only.
 *
 * Private keys are written 0600 under fixed, ULA-prefixed names that the
 * /etc snapshot excludes (ssl/private/, wireguard/, any .key file), so they
 * never reach UID ula, the LLM, task logs or config-history.git:
 *   wireguard  <etc>/wireguard/<iface>.key (+ .pub)
 *   tls        <etc>/ssl/private/ula-<name>.key, <etc>/ssl/certs/ula-<name>.crt|.csr
 *   ssh        <etc>/ssh/ula_<name>.key (+ .key.pub)
 * System host keys (ssh_host_*) and other files are unreachable by
 * construction. An existing key is never replaced unless --rotate is given,
 * which first renames it to <name>.old-<time>.key.
 *
 * Child tools run with stdout and stderr discarded unless their output is
 * public (fingerprints), and every line this helper prints is checked for
 * private key material before it is written.
 */
#define _GNU_SOURCE
#include "ula_sandbox.h"
#include "ula_pkg.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

static char etc_root[PATH_MAX] = "/etc";
static const char *openssl_bin = "/usr/bin/openssl";
static const char *sshkeygen_bin = "/usr/bin/ssh-keygen";

/* Everything printed goes through out_buf and is checked before release. */
static char out_buf[16384];
static size_t out_len;
static char secret_guard[128]; /* a private key string that must not appear */

static void outf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void outf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out_buf + out_len, sizeof(out_buf) - out_len, fmt, ap);
    va_end(ap);
    if (n > 0) out_len += (size_t)n < sizeof(out_buf) - out_len ? (size_t)n : sizeof(out_buf) - out_len - 1;
}

static int release_output(void) {
    out_buf[out_len] = '\0';
    if (strstr(out_buf, "PRIVATE KEY") || (secret_guard[0] && strstr(out_buf, secret_guard))) {
        explicit_bzero(out_buf, sizeof(out_buf));
        fprintf(stderr, "internal error: output contained private key material; nothing printed\n");
        return ULA_EXIT_ERR;
    }
    fputs(out_buf, stdout);
    return ULA_EXIT_OK;
}

static void usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-cert-op wireguard-gen --iface <name> [--rotate]\n"
        "  ula-cert-op tls-selfsigned --name <slug> --cn <hostname> [--days <1..3650>] [--rotate]\n"
        "  ula-cert-op tls-csr --name <slug> --cn <hostname> [--rotate]\n"
        "  ula-cert-op ssh-keygen --name <slug> [--type ed25519|rsa] [--rotate]\n"
        "  ula-cert-op pubinfo --type wireguard|tls|ssh --name <slug-or-iface>\n"
        "<slug>: [A-Za-z0-9_-]{1,32}; <iface>: [A-Za-z0-9_-]{1,15}; <hostname>: DNS name, may start with *.\n"
        "Prints only public keys, certificate paths and fingerprints.\n");
}

static int valid_slug(const char *s, size_t max) {
    size_t n = strlen(s);
    if (n == 0 || n > max) return 0;
    for (size_t i = 0; i < n; i++) {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-')) return 0;
    }
    return 1;
}

/* DNS name (optionally "*."-prefixed). No '/', '=' or ',' so it cannot add
 * fields to the -subj string or the subjectAltName extension. */
static int valid_cn(const char *s) {
    if (strncmp(s, "*.", 2) == 0) s += 2;
    size_t n = strlen(s);
    if (n == 0 || n > 253 || s[0] == '.' || s[0] == '-' || s[n - 1] == '.') return 0;
    for (size_t i = 0; i < n; i++) {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '.' || s[i] == '-')) return 0;
        if (s[i] == '.' && s[i + 1] == '.') return 0;
    }
    return 1;
}

/* Runs bin with stdout and stderr discarded; returns its exit status. */
static int run_quiet(const char *bin, char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (null >= 0) {
            dup2(null, STDIN_FILENO);
            dup2(null, STDOUT_FILENO);
            dup2(null, STDERR_FILENO);
        }
        execv(bin, argv);
        _exit(127);
    }
    int st;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int ensure_dir(const char *path, mode_t mode) {
    struct stat st;
    if (lstat(path, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            fprintf(stderr, "%s exists and is not a directory\n", path);
            return -1;
        }
        return 0;
    }
    /* chmod: the process umask (077, for key files) also applies to mkdir. */
    if (mkdir(path, mode) != 0 || chmod(path, mode) != 0) {
        fprintf(stderr, "cannot create %s: %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

static int exists(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0;
}

/* The path must not be a symlink (we write it as root). */
static int is_symlink(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}

/* Renames <dir>/<stem>.key (and companions) to <stem>.old-<time>.key etc. */
static int rotate_out(const char *key, const char *const companions[]) {
    char stamp[32];
    time_t now = time(NULL);
    strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%S", gmtime(&now));
    const char *paths[4] = { key, companions ? companions[0] : NULL, companions ? companions[1] : NULL, NULL };
    for (int i = 0; i < 3 && paths[i]; i++) {
        if (!exists(paths[i])) continue;
        char dst[PATH_MAX];
        const char *dot = strrchr(paths[i], '.');
        const char *slash = strrchr(paths[i], '/');
        if (!dot || (slash && dot < slash)) dot = paths[i] + strlen(paths[i]);
        if (!FMT_OK(dst, sizeof(dst), "%.*s.old-%s%s", (int)(dot - paths[i]), paths[i], stamp, dot) ||
            rename(paths[i], dst) != 0) {
            fprintf(stderr, "cannot move %s aside for --rotate\n", paths[i]);
            return -1;
        }
    }
    return 0;
}

static int check_target(const char *key, int rotate, const char *const companions[]) {
    if (is_symlink(key) || (companions && ((companions[0] && is_symlink(companions[0])) ||
                                           (companions[1] && is_symlink(companions[1]))))) {
        fprintf(stderr, "SECURITY_DENY: refusing to write through a symlink at %s\n", key);
        return ULA_EXIT_POLICY;
    }
    if (exists(key)) {
        if (!rotate) {
            fprintf(stderr, "SECURITY_DENY: %s already exists; read it with pubinfo, or pass --rotate to replace it "
                            "(the old key is kept as *.old-<time>.key)\n", key);
            return ULA_EXIT_POLICY;
        }
        if (rotate_out(key, companions) != 0) return ULA_EXIT_ERR;
    }
    return ULA_EXIT_OK;
}

static int fingerprint_cert(const char *crt, char *fp, size_t fp_sz) {
    char buf[512];
    char *argv[] = { "openssl", "x509", "-noout", "-fingerprint", "-sha256", "-in", (char *)crt, NULL };
    if (ula_exec_capture(openssl_bin, argv, buf, sizeof(buf), -1) != 0) return -1;
    char *eq = strchr(buf, '=');
    if (!eq) return -1;
    eq++;
    eq[strcspn(eq, "\r\n")] = '\0';
    snprintf(fp, fp_sz, "%s", eq);
    return 0;
}

/* ---- WireGuard ------------------------------------------------------------
 * An X25519 key from openssl is the same as `wg genkey`: 32 raw bytes, the
 * last 32 of the PKCS#8 / SPKI DER encodings, base64-encoded. */

static void b64(const unsigned char *in, size_t n, char *out) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = t[(v >> 18) & 63];
        out[o++] = t[(v >> 12) & 63];
        out[o++] = i + 1 < n ? t[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = '\0';
}

static int read_tail32(const char *path, unsigned char out[32]) {
    unsigned char der[128];
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, der, sizeof(der));
    close(fd);
    if (n < 32) {
        explicit_bzero(der, sizeof(der));
        return -1;
    }
    memcpy(out, der + n - 32, 32);
    explicit_bzero(der, sizeof(der));
    return 0;
}

static int write_file(const char *path, const char *data, mode_t mode) {
    char tmp[PATH_MAX];
    if (!FMT_OK(tmp, sizeof(tmp), "%s.ula-tmp-%ld.key", path, (long)getpid())) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    size_t len = strlen(data);
    int ok = write(fd, data, len) == (ssize_t)len && fchmod(fd, mode) == 0 && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) unlink(tmp);
    return ok ? 0 : -1;
}

static int wireguard_gen(const char *iface, int rotate) {
    char dir[PATH_MAX], key[PATH_MAX], pub[PATH_MAX], der[PATH_MAX], pubder[PATH_MAX];
    if (!FMT_OK(dir, sizeof(dir), "%s/wireguard", etc_root) || !FMT_OK(key, sizeof(key), "%s/%s.key", dir, iface) ||
        !FMT_OK(pub, sizeof(pub), "%s/%s.pub", dir, iface) ||
        !FMT_OK(der, sizeof(der), "%s/.ula-tmp-%ld-priv.key", dir, (long)getpid()) ||
        !FMT_OK(pubder, sizeof(pubder), "%s/.ula-tmp-%ld-pub.der", dir, (long)getpid()))
        return ULA_EXIT_USAGE;
    if (ensure_dir(dir, 0700) != 0) return ULA_EXIT_ERR;
    const char *comp[] = { pub, NULL };
    int rc = check_target(key, rotate, comp);
    if (rc != ULA_EXIT_OK) return rc;

    char *gen[] = { "openssl", "genpkey", "-algorithm", "X25519", "-outform", "DER", "-out", der, NULL };
    char *pk[] = { "openssl", "pkey", "-inform", "DER", "-in", der, "-pubout", "-outform", "DER", "-out", pubder, NULL };
    unsigned char priv[32], pubraw[32];
    char priv_b64[64], pub_b64[64], line[80];
    rc = ULA_EXIT_ERR;
    if (run_quiet(openssl_bin, gen) == 0 && run_quiet(openssl_bin, pk) == 0 && read_tail32(der, priv) == 0 &&
        read_tail32(pubder, pubraw) == 0) {
        b64(priv, 32, priv_b64);
        b64(pubraw, 32, pub_b64);
        snprintf(secret_guard, sizeof(secret_guard), "%s", priv_b64);
        snprintf(line, sizeof(line), "%s\n", priv_b64);
        int ok = write_file(key, line, 0600) == 0;
        snprintf(line, sizeof(line), "%s\n", pub_b64);
        ok = ok && write_file(pub, line, 0644) == 0;
        if (ok) {
            outf("CERT_OK type=wireguard iface=%s pubkey=%s key_path=%s pub_path=%s\n", iface, pub_b64, key, pub);
            outf("HINT use it from %s/%s.conf without copying it: PostUp = wg set %%i private-key %s\n", dir, iface, key);
            rc = ULA_EXIT_OK;
        } else {
            fprintf(stderr, "writing %s failed\n", key);
        }
    } else {
        fprintf(stderr, "openssl could not generate an X25519 key\n");
    }
    explicit_bzero(priv, sizeof(priv));
    explicit_bzero(priv_b64, sizeof(priv_b64));
    explicit_bzero(line, sizeof(line));
    unlink(der);
    unlink(pubder);
    return rc;
}

/* ---- TLS ---------------------------------------------------------------- */

static int tls_paths(const char *name, char *key, char *crt, char *csr) {
    char d[PATH_MAX];
    if (!FMT_OK(d, sizeof(d), "%s/ssl", etc_root) || ensure_dir(d, 0755) != 0) return -1;
    if (!FMT_OK(d, sizeof(d), "%s/ssl/private", etc_root) || ensure_dir(d, 0700) != 0) return -1;
    if (!FMT_OK(d, sizeof(d), "%s/ssl/certs", etc_root) || ensure_dir(d, 0755) != 0) return -1;
    if (!FMT_OK(key, PATH_MAX, "%s/ssl/private/ula-%s.key", etc_root, name) ||
        !FMT_OK(crt, PATH_MAX, "%s/ssl/certs/ula-%s.crt", etc_root, name) ||
        !FMT_OK(csr, PATH_MAX, "%s/ssl/certs/ula-%s.csr", etc_root, name))
        return -1;
    return 0;
}

static int tls_gen(const char *name, const char *cn, int days, int csr_only, int rotate) {
    char key[PATH_MAX], crt[PATH_MAX], csr[PATH_MAX];
    if (tls_paths(name, key, crt, csr) != 0) return ULA_EXIT_ERR;
    const char *comp[] = { crt, csr };
    int rc = check_target(key, rotate, comp);
    if (rc != ULA_EXIT_OK) return rc;
    char tkey[PATH_MAX], tout[PATH_MAX], subj[300], san[300], dstr[16];
    const char *out_path = csr_only ? csr : crt;
    if (!FMT_OK(tkey, sizeof(tkey), "%s.ula-tmp-%ld.key", key, (long)getpid()) ||
        !FMT_OK(tout, sizeof(tout), "%s.ula-tmp-%ld", out_path, (long)getpid()) ||
        !FMT_OK(subj, sizeof(subj), "/CN=%s", cn) || !FMT_OK(san, sizeof(san), "subjectAltName=DNS:%s", cn))
        return ULA_EXIT_USAGE;
    snprintf(dstr, sizeof(dstr), "%d", days);
    char *x509[] = { "openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                     "-nodes", "-keyout", tkey, "-out", tout, "-days", dstr, "-subj", subj, "-addext", san, NULL };
    char *req[] = { "openssl", "req", "-new", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                    "-nodes", "-keyout", tkey, "-out", tout, "-subj", subj, "-addext", san, NULL };
    if (run_quiet(openssl_bin, csr_only ? req : x509) != 0) {
        unlink(tkey);
        unlink(tout);
        fprintf(stderr, "openssl could not create the key and %s\n", csr_only ? "CSR" : "certificate");
        return ULA_EXIT_ERR;
    }
    if (chmod(tkey, 0600) != 0 || chmod(tout, 0644) != 0 || rename(tkey, key) != 0 || rename(tout, out_path) != 0) {
        unlink(tkey);
        unlink(tout);
        fprintf(stderr, "installing %s failed\n", key);
        return ULA_EXIT_ERR;
    }
    if (csr_only) {
        outf("CERT_OK type=tls-csr name=%s cn=%s csr=%s key_path=%s\n", name, cn, csr, key);
        FILE *f = fopen(csr, "r");
        char line[256];
        while (f && fgets(line, sizeof(line), f)) outf("%s", line);
        if (f) fclose(f);
        return ULA_EXIT_OK;
    }
    char fp[160] = "?";
    (void)fingerprint_cert(crt, fp, sizeof(fp));
    outf("CERT_OK type=tls name=%s cn=%s days=%d cert=%s sha256=%s key_path=%s\n", name, cn, days, crt, fp, key);
    return ULA_EXIT_OK;
}

/* ---- SSH ---------------------------------------------------------------- */

static int ssh_gen(const char *name, const char *type, int rotate) {
    char dir[PATH_MAX], key[PATH_MAX], pub[PATH_MAX], tkey[PATH_MAX], tpub[PATH_MAX], comment[64];
    if (!FMT_OK(dir, sizeof(dir), "%s/ssh", etc_root) || !FMT_OK(key, sizeof(key), "%s/ula_%s.key", dir, name) ||
        !FMT_OK(pub, sizeof(pub), "%s.pub", key) ||
        !FMT_OK(tkey, sizeof(tkey), "%s/.ula-tmp-%ld.key", dir, (long)getpid()) ||
        !FMT_OK(tpub, sizeof(tpub), "%s.pub", tkey))
        return ULA_EXIT_USAGE;
    if (ensure_dir(dir, 0755) != 0) return ULA_EXIT_ERR;
    const char *comp[] = { pub, NULL };
    int rc = check_target(key, rotate, comp);
    if (rc != ULA_EXIT_OK) return rc;
    snprintf(comment, sizeof(comment), "ula-%s", name);
    char *rsa[] = { "ssh-keygen", "-q", "-t", "rsa", "-b", "3072", "-N", "", "-C", comment, "-f", tkey, NULL };
    char *ed[] = { "ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", comment, "-f", tkey, NULL };
    if (run_quiet(sshkeygen_bin, strcmp(type, "rsa") == 0 ? rsa : ed) != 0 || chmod(tkey, 0600) != 0 ||
        chmod(tpub, 0644) != 0 || rename(tkey, key) != 0 || rename(tpub, pub) != 0) {
        unlink(tkey);
        unlink(tpub);
        fprintf(stderr, "ssh-keygen could not create the key\n");
        return ULA_EXIT_ERR;
    }
    char fp[256] = "?", pubtxt[1024] = "";
    char *lf[] = { "ssh-keygen", "-l", "-f", pub, NULL };
    if (ula_exec_capture(sshkeygen_bin, lf, fp, sizeof(fp), -1) == 0) fp[strcspn(fp, "\n")] = '\0';
    FILE *f = fopen(pub, "r");
    if (f) {
        if (!fgets(pubtxt, sizeof(pubtxt), f)) pubtxt[0] = '\0';
        fclose(f);
    }
    pubtxt[strcspn(pubtxt, "\n")] = '\0';
    outf("CERT_OK type=ssh name=%s key_type=%s fingerprint=\"%s\" key_path=%s pub_path=%s\n", name, type, fp, key, pub);
    outf("PUBKEY %s\n", pubtxt);
    return ULA_EXIT_OK;
}

/* ---- pubinfo -------------------------------------------------------------- */

static int print_public_file(const char *label, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1024];
    while (fgets(line, sizeof(line), f)) outf("%s %s", label, line);
    fclose(f);
    if (out_len && out_buf[out_len - 1] != '\n') outf("\n");
    return 0;
}

static int pubinfo(const char *type, const char *name) {
    char key[PATH_MAX], pub[PATH_MAX], csr[PATH_MAX];
    if (strcmp(type, "wireguard") == 0) {
        if (!FMT_OK(key, sizeof(key), "%s/wireguard/%s.key", etc_root, name) ||
            !FMT_OK(pub, sizeof(pub), "%s/wireguard/%s.pub", etc_root, name))
            return ULA_EXIT_USAGE;
        outf("CERT_INFO type=wireguard iface=%s key_present=%s pub_path=%s\n", name, exists(key) ? "yes" : "no", pub);
        return print_public_file("PUBKEY", pub) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    if (strcmp(type, "ssh") == 0) {
        if (!FMT_OK(key, sizeof(key), "%s/ssh/ula_%s.key", etc_root, name) || !FMT_OK(pub, sizeof(pub), "%s.pub", key))
            return ULA_EXIT_USAGE;
        outf("CERT_INFO type=ssh name=%s key_present=%s pub_path=%s\n", name, exists(key) ? "yes" : "no", pub);
        return print_public_file("PUBKEY", pub) == 0 ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    if (strcmp(type, "tls") == 0) {
        if (!FMT_OK(key, sizeof(key), "%s/ssl/private/ula-%s.key", etc_root, name) ||
            !FMT_OK(pub, sizeof(pub), "%s/ssl/certs/ula-%s.crt", etc_root, name) ||
            !FMT_OK(csr, sizeof(csr), "%s/ssl/certs/ula-%s.csr", etc_root, name))
            return ULA_EXIT_USAGE;
        char fp[160] = "none";
        if (exists(pub)) (void)fingerprint_cert(pub, fp, sizeof(fp));
        outf("CERT_INFO type=tls name=%s key_present=%s cert=%s sha256=%s csr=%s\n", name, exists(key) ? "yes" : "no",
             exists(pub) ? pub : "none", fp, exists(csr) ? csr : "none");
        return exists(key) || exists(pub) ? ULA_EXIT_OK : ULA_EXIT_ERR;
    }
    return ULA_EXIT_USAGE;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) return ULA_EXIT_ERR;
    umask(077); /* anything a tool creates is private until chmod'ed public */
    if (argc < 2) {
        usage();
        return ULA_EXIT_USAGE;
    }
    const char *sub = argv[1];
    const char *iface = NULL, *name = NULL, *cn = NULL, *type = NULL, *days_s = NULL;
    int rotate = 0;
    for (int i = 2; i < argc; i++) {
        const char **slot = strcmp(argv[i], "--iface") == 0 ? &iface
                          : strcmp(argv[i], "--name") == 0  ? &name
                          : strcmp(argv[i], "--cn") == 0    ? &cn
                          : strcmp(argv[i], "--type") == 0  ? &type
                          : strcmp(argv[i], "--days") == 0  ? &days_s
                                                            : NULL;
        if (slot && i + 1 < argc && !*slot) {
            *slot = argv[++i];
        } else if (strcmp(argv[i], "--rotate") == 0) {
            rotate = 1;
        } else {
            usage();
            return ULA_EXIT_USAGE;
        }
    }

    if (geteuid() != 0) {
        const char *t = getenv("ULA_TEST_CERT_ETC");
        if (!t) {
            fprintf(stderr, "ula-cert-op runs as root via ula-tierc-broker (tests: set ULA_TEST_CERT_ETC)\n");
            return ULA_EXIT_UNAVAIL;
        }
        snprintf(etc_root, sizeof(etc_root), "%s", t);
    }

    int rc;
    if (strcmp(sub, "pubinfo") == 0) {
        const char *n = name ? name : iface;
        if (!type || !n || cn || days_s || rotate || !valid_slug(n, 32)) {
            usage();
            return ULA_EXIT_USAGE;
        }
        rc = pubinfo(type, n);
        int orc = release_output();
        return rc != ULA_EXIT_OK ? rc : orc;
    }

    int needs_openssl = strcmp(sub, "ssh-keygen") != 0;
    if (access(needs_openssl ? openssl_bin : sshkeygen_bin, X_OK) != 0) {
        fprintf(stderr, "%s not installed\n", needs_openssl ? "openssl" : "ssh-keygen");
        return ULA_EXIT_UNAVAIL;
    }
    if (strcmp(sub, "wireguard-gen") == 0) {
        if (!iface || name || cn || type || days_s || !valid_slug(iface, 15)) {
            usage();
            return ULA_EXIT_USAGE;
        }
        rc = wireguard_gen(iface, rotate);
    } else if (strcmp(sub, "tls-selfsigned") == 0 || strcmp(sub, "tls-csr") == 0) {
        int csr = strcmp(sub, "tls-csr") == 0;
        long days = 365;
        if (days_s) {
            char *end = NULL;
            days = strtol(days_s, &end, 10);
            if (!end || *end || days < 1 || days > 3650 || csr) {
                usage();
                return ULA_EXIT_USAGE;
            }
        }
        if (!name || !cn || iface || type || !valid_slug(name, 32) || !valid_cn(cn)) {
            usage();
            return ULA_EXIT_USAGE;
        }
        rc = tls_gen(name, cn, (int)days, csr, rotate);
    } else if (strcmp(sub, "ssh-keygen") == 0) {
        const char *t = type ? type : "ed25519";
        if (!name || iface || cn || days_s || !valid_slug(name, 32) || (strcmp(t, "ed25519") != 0 && strcmp(t, "rsa") != 0)) {
            usage();
            return ULA_EXIT_USAGE;
        }
        rc = ssh_gen(name, t, rotate);
    } else {
        usage();
        return ULA_EXIT_USAGE;
    }
    int orc = release_output();
    explicit_bzero(secret_guard, sizeof(secret_guard));
    return rc != ULA_EXIT_OK ? rc : orc;
}
