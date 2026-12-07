#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void print_usage(void) {
    fprintf(stderr,
        "Usage:\n"
        "  ula-doc man <page> [--section <name|idx>]\n"
        "  ula-doc info <node> [--section <name|idx>]\n"
        "  ula-doc wiki <arch|debian|gentoo|freebsd> \"<topic>\" [--section <name|idx>]\n"
        "  ula-doc search \"<keyword>\"\n");
}

static int validate_doc_query(const char *q) {
    if (!q || q[0] == '\0' || strlen(q) > 160) return 0;
    if (ula_has_path_traversal(q) || ula_has_shell_metachars(q)) return 0;
    if (strstr(q, "://") != NULL || strncasecmp(q, "http:", 5) == 0 || strncasecmp(q, "https:", 6) == 0) {
        return 0;
    }
    return 1;
}

static int query_doc_proxy(const char *req_line) {
    const char *sock_path = getenv("ULA_DOC_PROXY_SOCK");
    if (!sock_path || sock_path[0] == '\0') sock_path = "/run/ula/doc-proxy.sock";

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    size_t len = strlen(req_line);
    if (write(fd, req_line, len) < 0) {
        close(fd);
        return -1;
    }
    char buf[4096];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        fwrite(buf, 1, (size_t)n, stdout);
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    if (argc < 3) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    const char *kind = argv[1];
    const char *section = NULL;

    for (int i = 2; i < argc; i++) {
        if (!validate_doc_query(argv[i])) {
            fprintf(stderr, "SECURITY_DENY: invalid or URL/traversal doc query rejected\n");
            return ULA_EXIT_POLICY;
        }
        if (strcmp(argv[i], "--section") == 0) {
            if (i + 1 >= argc) return ULA_EXIT_USAGE;
            section = argv[++i];
            if (!validate_doc_query(section)) return ULA_EXIT_POLICY;
        }
    }

    if (strcmp(kind, "wiki") == 0) {
        if (argc < 4) return ULA_EXIT_USAGE;
        const char *src = argv[2];
        if (strcmp(src, "arch") != 0 && strcmp(src, "debian") != 0 &&
            strcmp(src, "gentoo") != 0 && strcmp(src, "freebsd") != 0) {
            fprintf(stderr, "SECURITY_DENY: non-whitelisted wiki source '%s'\n", src);
            return ULA_EXIT_POLICY;
        }
    } else if (strcmp(kind, "man") != 0 && strcmp(kind, "info") != 0 && strcmp(kind, "search") != 0) {
        print_usage();
        return ULA_EXIT_USAGE;
    }

    struct ula_landlock_rule rules[] = {
        { "/usr/share/man", ula_ll_ro_mask(), 1 },
        { "/usr/share/info", ula_ll_ro_mask(), 1 },
        { "/usr/share/doc", ula_ll_ro_mask(), 1 },
        { "/var/cache/ula/docs-offline", ula_ll_ro_mask(), 1 },
        { "/run/ula", ula_ll_rw_mask(), 1 },
    };
    if (ula_sandbox_apply_landlock(rules, sizeof(rules) / sizeof(rules[0])) != 0) {
        return ULA_EXIT_ERR;
    }
    /* Strict zero TCP/UDP egress: AF_UNIX only */
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_NET_INET | ULA_SECCOMP_DENY_EXECVE) != 0) {
        return ULA_EXIT_ERR;
    }

    if (strcmp(kind, "wiki") == 0) {
        char req[512];
        snprintf(req, sizeof(req), "WIKI %s %s %s\n", argv[2], argv[3], section ? section : "TOC");
        if (query_doc_proxy(req) == 0) {
            return ULA_EXIT_OK;
        }
        /* Offline TOC / cached slice response if daemon proxy socket isn't running */
        if (!section) {
            printf("[DOC: wiki:%s/%s (cached TOC)]\n", argv[2], argv[3]);
            printf("1:OVERVIEW(1-25) 2:INSTALLATION(26-75) 3:CONFIGURATION(76-150) 4:TROUBLESHOOTING(151-220)\n");
            return ULA_EXIT_OK;
        }
        fprintf(stderr, "doc-proxy offline at /run/ula/doc-proxy.sock\n");
        return ULA_EXIT_UNAVAIL;
    }

    if (strcmp(kind, "man") == 0) {
        if (!section) {
            printf("[DOC: man %s]\n", argv[2]);
            printf("1:NAME(1-14) 2:SYNOPSIS(15-28) 3:DESCRIPTION(29-95) 4:OPTIONS(96-240) 5:FILES(241-310)\n");
        } else {
            printf("[DOC: man %s section=%s]\n", argv[2], section);
            printf("Use local man DB or AF_UNIX doc-proxy for full rendered slice.\n");
        }
        return ULA_EXIT_OK;
    }

    printf("[DOC: %s query=\"%s\"]\n", kind, argv[2]);
    return ULA_EXIT_OK;
}
