#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_SOCKS 128

struct sock_rec {
    char proto[8];
    char state[16];
    char addr[64];
    uint16_t port;
    unsigned long inode;
    int pid;
    char comm[32];
    char unit[64];
};

static void print_usage(void) {
    fprintf(stderr,
        "Usage: ula-sock-diag [--listen | --all] [--tcp] [--udp] [--unix] [--port <1..65535>]\n");
}

static const char *tcp_state_name(unsigned int st) {
    switch (st) {
        case 0x01: return "ESTABLISHED";
        case 0x02: return "SYN_SENT";
        case 0x03: return "SYN_RECV";
        case 0x04: return "FIN_WAIT1";
        case 0x05: return "FIN_WAIT2";
        case 0x06: return "TIME_WAIT";
        case 0x07: return "CLOSE";
        case 0x08: return "CLOSE_WAIT";
        case 0x09: return "LAST_ACK";
        case 0x0A: return "LISTEN";
        case 0x0B: return "CLOSING";
        default: return "UNKNOWN";
    }
}

static void parse_proc_net_ip(const char *proto, const char *path, int is_v6, int is_udp,
                              int only_listen, int filter_port,
                              struct sock_rec *recs, int *n_recs) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return;
    }
    while (fgets(line, sizeof(line), f) && *n_recs < MAX_SOCKS) {
        unsigned int idx = 0, lport = 0, rport = 0, st = 0;
        unsigned long inode = 0;
        char lhex[64] = "", rhex[64] = "";
        int fields = sscanf(line, " %u: %63[0-9A-Fa-f]:%X %63[0-9A-Fa-f]:%X %X %*s %*s %*s %*u %*d %lu",
                            &idx, lhex, &lport, rhex, &rport, &st, &inode);
        if (fields < 7) continue;

        if (only_listen) {
            if (!is_udp && st != 0x0A) continue;
            if (is_udp && (rport != 0 || lport == 0)) continue;
        }
        if (filter_port > 0 && (int)lport != filter_port) continue;

        struct sock_rec *r = &recs[*n_recs];
        memset(r, 0, sizeof(*r));
        snprintf(r->proto, sizeof(r->proto), "%s", proto);
        snprintf(r->state, sizeof(r->state), "%s",
                 is_udp ? (rport == 0 ? "UNCONN" : "ESTAB") : tcp_state_name(st));
        r->port = (uint16_t)lport;
        r->inode = inode;
        r->pid = -1;

        if (!is_v6) {
            unsigned long lip = strtoul(lhex, NULL, 16);
            struct in_addr a;
            a.s_addr = (in_addr_t)lip;
            if (!inet_ntop(AF_INET, &a, r->addr, sizeof(r->addr))) {
                snprintf(r->addr, sizeof(r->addr), "0.0.0.0");
            }
        } else {
            uint32_t w[4] = {0, 0, 0, 0};
            if (sscanf(lhex, "%8x%8x%8x%8x", &w[0], &w[1], &w[2], &w[3]) == 4) {
                struct in6_addr a6;
                memcpy(a6.s6_addr, w, sizeof(a6.s6_addr));
                if (!inet_ntop(AF_INET6, &a6, r->addr, sizeof(r->addr))) {
                    snprintf(r->addr, sizeof(r->addr), "::");
                }
            } else {
                snprintf(r->addr, sizeof(r->addr), "::");
            }
        }
        (*n_recs)++;
    }
    fclose(f);
}

static void parse_proc_net_unix(int only_listen, struct sock_rec *recs, int *n_recs) {
    FILE *f = fopen("/proc/net/unix", "r");
    if (!f) return;
    char line[512];
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return;
    }
    while (fgets(line, sizeof(line), f) && *n_recs < MAX_SOCKS) {
        unsigned long flags = 0, inode = 0;
        unsigned int st = 0;
        char path_buf[128] = "";
        int fields = sscanf(line, " %*p: %*x %*x %lx %*x %x %lu %127s", &flags, &st, &inode, path_buf);
        if (fields < 3) continue;
        if (only_listen && (flags & 0x10000UL) == 0 && st != 0x01) continue;
        if (fields < 4 || path_buf[0] == '\0') continue;

        struct sock_rec *r = &recs[*n_recs];
        memset(r, 0, sizeof(*r));
        snprintf(r->proto, sizeof(r->proto), "unix");
        snprintf(r->state, sizeof(r->state), "%s", (flags & 0x10000UL) ? "LISTEN" : "CONN");
        snprintf(r->addr, sizeof(r->addr), "%s", path_buf);
        r->port = 0;
        r->inode = inode;
        r->pid = -1;
        (*n_recs)++;
    }
    fclose(f);
}

static void extract_service_unit(int pid, char *unit_out, size_t out_sz) {
    char p[64];
    snprintf(p, sizeof(p), "/proc/%d/cgroup", pid);
    FILE *f = fopen(p, "r");
    unit_out[0] = '\0';
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *slash = strrchr(line, '/');
        if (!slash || slash[1] == '\0') continue;
        char *svc = slash + 1;
        size_t l = strlen(svc);
        while (l > 0 && (svc[l - 1] == '\n' || svc[l - 1] == '\r')) svc[--l] = '\0';
        if (strstr(svc, ".service") != NULL) {
            snprintf(unit_out, out_sz, "%s", svc);
            break;
        }
    }
    fclose(f);
}

/* Privilege split. Only a forked scanner child holds CAP_SYS_PTRACE and
 * CAP_DAC_READ_SEARCH (effective), and before raising them it installs a
 * seccomp filter that allows openat() only with O_DIRECTORY: it can list
 * /proc/<pid>/fd and readlink() the entries, but cannot open environ, mem,
 * or any other file. It sends only "pid inode" pairs that match the sockets
 * the parent asked about (never link texts, which could name other users'
 * open files). The parent drops all capabilities for good right after fork
 * and reads only world-readable files (comm, cgroup). */
static void scan_fds_child(int out_fd, const struct sock_rec *recs, int n_recs) {
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_OPEN_DIRS_ONLY) != 0) _exit(ULA_EXIT_ERR);
    (void)ula_sandbox_set_effective_caps((1ULL << CAP_SYS_PTRACE) | (1ULL << CAP_DAC_READ_SEARCH));

    DIR *proc = opendir("/proc");
    if (!proc) _exit(ULA_EXIT_ERR);
    struct dirent *pent;
    while ((pent = readdir(proc)) != NULL) {
        int is_num = isdigit((unsigned char)pent->d_name[0]);
        for (const char *c = pent->d_name; is_num && *c; c++) {
            if (!isdigit((unsigned char)*c)) is_num = 0;
        }
        if (!is_num) continue;
        int pid = atoi(pent->d_name);
        if (pid <= 0) continue;

        char fd_dir_path[64];
        snprintf(fd_dir_path, sizeof(fd_dir_path), "/proc/%d/fd", pid);
        int fd_dir_fd = open(fd_dir_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd_dir_fd < 0) continue;
        DIR *fdd = fdopendir(fd_dir_fd);
        if (!fdd) {
            close(fd_dir_fd);
            continue;
        }
        struct dirent *fent;
        while ((fent = readdir(fdd)) != NULL) {
            if (fent->d_name[0] == '.') continue;
            char linkbuf[128];
            ssize_t n = readlinkat(fd_dir_fd, fent->d_name, linkbuf, sizeof(linkbuf) - 1);
            if (n <= 8) continue;
            linkbuf[n] = '\0';
            if (strncmp(linkbuf, "socket:[", 8) != 0) continue;
            unsigned long inode = strtoul(linkbuf + 8, NULL, 10);
            for (int i = 0; inode != 0 && i < n_recs; i++) {
                if (recs[i].inode == inode) {
                    char line[64];
                    int ln = snprintf(line, sizeof(line), "%d %lu\n", pid, inode);
                    if (ln > 0 && write(out_fd, line, (size_t)ln) != ln) _exit(ULA_EXIT_ERR);
                    break;
                }
            }
        }
        closedir(fdd);
    }
    closedir(proc);
    _exit(ULA_EXIT_OK);
}

static void read_comm(int pid, char *comm, size_t comm_sz) {
    char cp[64];
    snprintf(cp, sizeof(cp), "/proc/%d/comm", pid);
    comm[0] = '\0';
    FILE *cf = fopen(cp, "r");
    if (!cf) return;
    if (fgets(comm, (int)comm_sz, cf)) {
        size_t cl = strlen(comm);
        while (cl > 0 && (comm[cl - 1] == '\n' || comm[cl - 1] == '\r')) comm[--cl] = '\0';
    }
    fclose(cf);
}

/* Parent confinement after the scan has been forked off: no capabilities,
 * read-only /proc. Returns 0 on success. */
static int confine_parent(void) {
    if (ula_sandbox_keep_only_caps(0) != 0) return -1;
    struct ula_landlock_rule rules[] = {
        { "/proc", ula_ll_ro_mask(), 0 },
    };
    return ula_sandbox_apply_landlock(rules, 1);
}

/* Returns 0, -1 if the scanner could not run (owners then stay unknown), or
 * -2 if the parent could not be confined (caller must stop). */
static int resolve_proc_owners(struct sock_rec *recs, int n_recs) {
    if (n_recs <= 0) return confine_parent() == 0 ? 0 : -2;
    int pfd[2];
    if (pipe(pfd) != 0) return confine_parent() == 0 ? -1 : -2;
    pid_t child = fork();
    if (child < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return confine_parent() == 0 ? -1 : -2;
    }
    if (child == 0) {
        close(pfd[0]);
        scan_fds_child(pfd[1], recs, n_recs);
    }
    close(pfd[1]);
    /* Parent: drop every capability permanently and apply Landlock before
     * reading anything. */
    if (confine_parent() != 0) {
        close(pfd[0]);
        (void)kill(child, SIGKILL);
        (void)waitpid(child, NULL, 0);
        return -2;
    }

    FILE *in = fdopen(pfd[0], "r");
    if (!in) {
        close(pfd[0]);
        (void)waitpid(child, NULL, 0);
        return -1;
    }
    char line[64];
    while (fgets(line, sizeof(line), in)) {
        int pid = 0;
        unsigned long inode = 0;
        if (sscanf(line, "%d %lu", &pid, &inode) != 2 || pid <= 0) continue;
        char comm[32] = "", unit[64] = "";
        int loaded = 0;
        for (int i = 0; i < n_recs; i++) {
            if (recs[i].pid >= 0 || recs[i].inode != inode) continue;
            if (!loaded) {
                read_comm(pid, comm, sizeof(comm));
                extract_service_unit(pid, unit, sizeof(unit));
                loaded = 1;
            }
            recs[i].pid = pid;
            snprintf(recs[i].comm, sizeof(recs[i].comm), "%s", comm);
            snprintf(recs[i].unit, sizeof(recs[i].unit), "%s", unit);
        }
    }
    fclose(in);
    int st = 0;
    if (waitpid(child, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) return -1;
    return 0;
}

int main(int argc, char **argv) {
    if (ula_sandbox_init_no_new_privs() != 0) {
        return ULA_EXIT_ERR;
    }

    int only_listen = 1;
    int want_tcp = 0, want_udp = 0, want_unix = 0;
    int filter_port = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--listen") == 0) {
            only_listen = 1;
        } else if (strcmp(argv[i], "--all") == 0) {
            only_listen = 0;
        } else if (strcmp(argv[i], "--tcp") == 0) {
            want_tcp = 1;
        } else if (strcmp(argv[i], "--udp") == 0) {
            want_udp = 1;
        } else if (strcmp(argv[i], "--unix") == 0) {
            want_unix = 1;
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            filter_port = atoi(argv[++i]);
            if (filter_port < 1 || filter_port > 65535) return ULA_EXIT_USAGE;
        } else {
            print_usage();
            return ULA_EXIT_USAGE;
        }
    }
    if (!want_tcp && !want_udp && !want_unix) {
        want_tcp = 1;
        want_udp = 1;
    }

    if (ula_sandbox_keep_only_caps((1ULL << CAP_SYS_PTRACE) | (1ULL << CAP_DAC_READ_SEARCH)) != 0) {

        fprintf(stderr, "SANDBOX_DENY: failed to drop unneeded capabilities\n");

        return ULA_EXIT_UNAVAIL;

    }
    /* Capabilities stay permitted but not effective; only the scanner child
     * raises them (see resolve_proc_owners). */
    if (ula_sandbox_set_effective_caps(0) != 0) {
        return ULA_EXIT_UNAVAIL;
    }

    /* Landlock is applied only after the fd scan (resolve_proc_owners): a
     * Landlock domain also blocks ptrace-mode access (/proc/<pid>/fd) to
     * every process outside it, which would hide all socket owners. */
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_EXECVE | ULA_SECCOMP_DENY_NET_ALL |
                                    ULA_SECCOMP_ALLOW_NETLINK | ULA_SECCOMP_DENY_PTRACE) != 0) {
        return ULA_EXIT_ERR;
    }

    struct sock_rec recs[MAX_SOCKS];
    int n_recs = 0;

    if (want_tcp) {
        parse_proc_net_ip("tcp", "/proc/net/tcp", 0, 0, only_listen, filter_port, recs, &n_recs);
        parse_proc_net_ip("tcp6", "/proc/net/tcp6", 1, 0, only_listen, filter_port, recs, &n_recs);
    }
    if (want_udp) {
        parse_proc_net_ip("udp", "/proc/net/udp", 0, 1, only_listen, filter_port, recs, &n_recs);
        parse_proc_net_ip("udp6", "/proc/net/udp6", 1, 1, only_listen, filter_port, recs, &n_recs);
    }
    if (want_unix && filter_port == 0) {
        parse_proc_net_unix(only_listen, recs, &n_recs);
    }

    int orc = resolve_proc_owners(recs, n_recs);
    if (orc == -2) {
        fprintf(stderr, "SANDBOX_DENY: cannot drop capabilities / apply Landlock\n");
        return ULA_EXIT_UNAVAIL;
    }
    if (orc != 0) {
        fprintf(stderr, "ula-sock-diag: socket owner scan failed; owners shown as unknown\n");
    }

    printf("SOCK_DIAG count=%d\n", n_recs);
    int limit = n_recs < 60 ? n_recs : 60;
    for (int i = 0; i < limit; i++) {
        if (strcmp(recs[i].proto, "unix") == 0) {
            if (recs[i].pid > 0) {
                printf("SOCK %s %s %s pid=%d comm=%s unit=%s\n",
                       recs[i].proto, recs[i].state, recs[i].addr,
                       recs[i].pid,
                       recs[i].comm[0] ? recs[i].comm : "?",
                       recs[i].unit[0] ? recs[i].unit : "-");
            } else {
                printf("SOCK %s %s %s pid=- comm=? unit=-\n",
                       recs[i].proto, recs[i].state, recs[i].addr);
            }
        } else if (recs[i].pid > 0) {
            printf("SOCK %s %s %s:%u pid=%d comm=%s unit=%s\n",
                   recs[i].proto, recs[i].state, recs[i].addr, recs[i].port,
                   recs[i].pid,
                   recs[i].comm[0] ? recs[i].comm : "?",
                   recs[i].unit[0] ? recs[i].unit : "-");
        } else {
            printf("SOCK %s %s %s:%u pid=- comm=? unit=-\n",
                   recs[i].proto, recs[i].state, recs[i].addr, recs[i].port);
        }
    }
    return (n_recs > 0 || filter_port == 0) ? ULA_EXIT_OK : ULA_EXIT_ERR;
}
