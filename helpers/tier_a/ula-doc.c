#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

/* ula-doc sends one JSON request to ulad's documentation proxy and prints the
 * answer. ulad finds, decompresses and renders the manual (internal/docindex),
 * so this process needs no file access besides the socket. For wiki pages ulad
 * contacts one of five fixed sites, or none when it is set to work offline. */

#define DEFAULT_SOCK "/run/ula/doc-proxy.sock"

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-doc man <page> [1-9] [--section <n|name>] [--match <pat>] [--lines <A:B>]\n"
        "  ula-doc info <file> [--section <n|name>] [--match <pat>] [--lines <A:B>]\n"
        "  ula-doc doc <pkg> [--section <n|name>] [--match <pat>] [--lines <A:B>]\n"
        "  ula-doc search <name-pattern>\n"
        "  ula-doc wiki <arch|debian|gentoo|freebsd|debian-man> <topic> [--section <n|name>] [--match <pat>] [--lines <A:B>]\n");
}

static int has_url_scheme(const char *q) {
    return strstr(q, "://") != NULL || strncasecmp(q, "http:", 5) == 0 || strncasecmp(q, "https:", 6) == 0;
}

static int printable(const char *q, size_t max) {
    size_t len = q ? strlen(q) : 0;
    if (len == 0 || len > max) return 0;
    for (const char *p = q; *p; p++) {
        if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7e) return 0;
    }
    return 1;
}

/* Page, file, package and section names. */
static int validate_doc_slug(const char *q) {
    if (!printable(q, 160) || ula_has_path_traversal(q) || ula_has_shell_metachars(q)) return 0;
    return !has_url_scheme(q) && strpbrk(q, "\"\\") == NULL;
}

/* Regular expressions for --match and search. Nothing is executed or sent off
 * the host with them; the set only excludes quoting and control characters. */
static int validate_doc_pattern(const char *q) {
    if (!printable(q, 128) || has_url_scheme(q)) return 0;
    for (const char *p = q; *p; p++) {
        if (!isalnum((unsigned char)*p) && strchr("_.*+?^|()[] -=/,:@%#$", *p) == NULL) return 0;
    }
    return 1;
}

static int valid_lines(const char *s) {
    char *end = NULL;
    if (!isdigit((unsigned char)s[0])) return 0;
    long a = strtol(s, &end, 10);
    if (*end != ':' || !isdigit((unsigned char)end[1])) return 0;
    long b = strtol(end + 1, &end, 10);
    return *end == '\0' && a >= 1 && b >= a && b < 100000000L;
}

static int valid_man_section(const char *s) {
    size_t len = strlen(s);
    if (len == 0 || len > 9 || !(isdigit((unsigned char)s[0]) || strcmp(s, "n") == 0)) return 0;
    for (const char *p = s; *p; p++) {
        if (!isdigit((unsigned char)*p) && !islower((unsigned char)*p)) return 0;
    }
    return 1;
}

static int deny(const char *what) {
    fprintf(stderr, "SECURITY_DENY: %s rejected (no URLs, paths or shell characters)\n", what);
    return ULA_EXIT_POLICY;
}

/* Connect, send the request and return the answer, or NULL. */
static char *ask_proxy(const char *sock_path, const char *req, size_t *out_len) {
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) return NULL;
    memcpy(addr.sun_path, sock_path, strlen(sock_path) + 1);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return NULL;
    struct timeval tv = { .tv_sec = 20, .tv_usec = 0 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return NULL;
    }
    size_t len = strlen(req), off = 0;
    while (off < len) {
        ssize_t n = send(fd, req + off, len - off, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            close(fd);
            return NULL;
        }
        off += (size_t)n;
    }
    size_t cap = 65536, used = 0; /* answers are at most 28 lines */
    char *buf = malloc(cap + 1);
    while (buf && used < cap) {
        ssize_t n = read(fd, buf + used, cap - used);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            free(buf);
            buf = NULL;
        }
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd);
    if (buf) {
        buf[used] = '\0';
        *out_len = used;
    }
    return buf;
}

/* All strings were validated: no quotes, backslashes or control characters. */
static void json_field(char *req, size_t size, const char *key, const char *val) {
    size_t used = strlen(req);
    if (val && used < size) {
        snprintf(req + used, size - used, "%s\"%s\":\"%s\"", used > 1 ? "," : "", key, val);
    }
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(0) != 0) {
        return ULA_EXIT_ERR;
    }

    const char *sock_path = getenv("ULA_DOC_PROXY_SOCK");
    if (!sock_path || sock_path[0] == '\0' || geteuid() == 0) sock_path = DEFAULT_SOCK;

    struct ula_landlock_rule rules[] = {
        { sock_path, ula_ll_rw_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_ERR;
    }
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_PTRACE |
                                    ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_ALLOW_UNIX) != 0) {
        return ULA_EXIT_ERR;
    }

    if (argc < 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    const char *kind = argv[1];
    const char *src = NULL, *topic = NULL, *sec = NULL;
    const char *section = NULL, *match = NULL, *lines = NULL;
    int is_wiki = strcmp(kind, "wiki") == 0, is_man = strcmp(kind, "man") == 0, is_search = strcmp(kind, "search") == 0;
    if (!is_wiki && !is_man && !is_search && strcmp(kind, "info") != 0 && strcmp(kind, "doc") != 0) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    int i = 2;
    if (is_wiki) {
        src = argv[i++];
        if (strcmp(src, "arch") != 0 && strcmp(src, "debian") != 0 &&
            strcmp(src, "gentoo") != 0 && strcmp(src, "freebsd") != 0 &&
            strcmp(src, "debian-man") != 0) {
            fprintf(stderr, "SECURITY_DENY: non-whitelisted wiki source\n");
            return ULA_EXIT_POLICY;
        }
    } else if (is_man && argc > 3 && valid_man_section(argv[2]) && strncmp(argv[3], "--", 2) != 0 && !valid_man_section(argv[3])) {
        sec = argv[i++]; /* "man 5 sshd_config", as with man(1) */
    }
    if (i >= argc) {
        print_usage();
        return ULA_EXIT_USAGE;
    }
    topic = argv[i++];
    if (is_search ? !validate_doc_pattern(topic) : !validate_doc_slug(topic)) return deny("documentation name");
    if (is_man && !sec && i < argc && valid_man_section(argv[i])) sec = argv[i++];

    for (; i < argc; i++) {
        const char **dst = NULL;
        if (!is_search && strcmp(argv[i], "--section") == 0) dst = &section;
        else if (!is_search && strcmp(argv[i], "--match") == 0) dst = &match;
        else if (!is_search && strcmp(argv[i], "--lines") == 0) dst = &lines;
        if (!dst || i + 1 >= argc || *dst) {
            if (!dst && !validate_doc_slug(argv[i])) return deny("argument");
            print_usage();
            return ULA_EXIT_USAGE;
        }
        *dst = argv[++i];
    }
    if (section && !validate_doc_slug(section)) return deny("section name");
    if (match && !validate_doc_pattern(match)) return deny("pattern");
    if (lines && !valid_lines(lines)) {
        fprintf(stderr, "ERROR: --lines needs A:B with 1 <= A <= B\n");
        return ULA_EXIT_USAGE;
    }

    char req[1024] = "{";
    json_field(req, sizeof(req), "op", kind);
    json_field(req, sizeof(req), "src", src);
    json_field(req, sizeof(req), "topic", topic);
    json_field(req, sizeof(req), "sec", sec);
    json_field(req, sizeof(req), "section", section);
    json_field(req, sizeof(req), "match", match);
    json_field(req, sizeof(req), "lines", lines);
    if (strlen(req) + 3 > sizeof(req)) return ULA_EXIT_USAGE;
    strcat(req, "}\n");

    size_t len = 0;
    char *resp = ask_proxy(sock_path, req, &len);
    /* "DOC <0-4>\n" and the text */
    if (!resp || len < 6 || memcmp(resp, "DOC ", 4) != 0 || resp[4] < '0' || resp[4] > '4' || resp[5] != '\n') {
        free(resp);
        fprintf(stderr, "UNAVAILABLE: no answer from the documentation proxy at %s\n", sock_path);
        return ULA_EXIT_UNAVAIL;
    }
    int rc = resp[4] - '0';
    fwrite(resp + 6, 1, len - 6, rc == 0 ? stdout : stderr);
    free(resp);
    return rc;
}
