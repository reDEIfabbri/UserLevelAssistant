#define _GNU_SOURCE
#include "ula_tool.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/fs.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int ula_tool_find(const char *name, char *out, size_t sz) {
    static const char *const dirs[] = { "/usr/sbin", "/usr/bin", "/sbin", "/bin" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        struct stat st;
        if (snprintf(out, sz, "%s/%s", dirs[i], name) >= (int)sz) continue;
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & 022) == 0 &&
            (st.st_mode & 0111) != 0) return 0;
    }
    out[0] = '\0';
    return -1;
}

/* ---- BLKFLSBUF ----------------------------------------------------------
 * xfs_repair must flush a block device with ioctl(BLKFLSBUF), which needs
 * CAP_SYS_ADMIN. The tool does not get that: its seccomp filter hands this one
 * ioctl to the keeper process, which flushes the device it holds itself and
 * uses nothing the tool passed. */

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "seccomp argument offsets assume little endian"
#endif

/* Installs the filter in the tool and sends its listener to the keeper. */
static int forward_flush(int sock) {
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ioctl, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[1])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, BLKFLSBUF, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = { .len = sizeof(f) / sizeof(f[0]), .filter = f };
    int fd = (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &prog);
    if (fd < 0) return -1;
    char byte = 0, ctl[CMSG_SPACE(sizeof(int))] = { 0 };
    struct iovec iov = { &byte, 1 };
    struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof(ctl) };
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &fd, sizeof(int));
    int ok = sendmsg(sock, &m, MSG_NOSIGNAL) == 1;
    close(fd);
    return ok ? 0 : -1;
}

static int receive_fd(int sock) {
    char byte, ctl[CMSG_SPACE(sizeof(int))];
    struct iovec iov = { &byte, 1 };
    struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof(ctl) };
    if (recvmsg(sock, &m, MSG_CMSG_CLOEXEC) != 1) return -1;
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    int fd = -1;
    if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) memcpy(&fd, CMSG_DATA(c), sizeof(int));
    return fd;
}

static void serve_flush(int listener, int dev_fd) {
    for (;;) {
        struct pollfd pf = { .fd = listener, .events = POLLIN };
        if (poll(&pf, 1, -1) < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (!(pf.revents & POLLIN)) return; /* the tool has ended */
        struct seccomp_notif rq;
        memset(&rq, 0, sizeof(rq));
        if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, &rq) != 0) continue;
        struct seccomp_notif_resp rs = { .id = rq.id };
        /* fsync also empties the disk's own write cache. */
        if (fsync(dev_fd) != 0 || ioctl(dev_fd, BLKFLSBUF, 0) != 0) rs.error = -errno;
        (void)ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &rs);
    }
}

static void tool_child(const struct ula_tool *t, int out_fd, int sock, pid_t keeper) {
    static char *const env[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "LC_ALL=C", "HOME=/", NULL };
    struct ula_landlock_rule rules[ULA_TOOL_MAX_RULES + 12] = {
        { "/usr", ula_ll_exec_ro_mask(), 0 },   { "/bin", ula_ll_exec_ro_mask(), 1 },
        { "/sbin", ula_ll_exec_ro_mask(), 1 },  { "/lib", ula_ll_exec_ro_mask(), 1 },
        { "/lib64", ula_ll_exec_ro_mask(), 1 }, { "/etc/ld.so.cache", ula_ll_ro_mask(), 1 },
        { "/dev/null", ula_ll_rw_mask(), 0 },   { "/dev/urandom", ula_ll_ro_mask(), 1 },
        { "/proc/meminfo", ula_ll_ro_mask(), 1 }, { "/proc/self/mounts", ula_ll_ro_mask(), 1 },
        { "/proc/swaps", ula_ll_ro_mask(), 1 },
    };
    size_t n = 11;
    if (t->n_rules > ULA_TOOL_MAX_RULES) _exit(126);
    for (size_t i = 0; i < t->n_rules; i++) rules[n++] = t->rules[i];

    if (dup2(out_fd, 1) < 0 || dup2(out_fd, 2) < 0) _exit(126);
    if (t->hold_fd >= 0 && fcntl(t->hold_fd, F_SETFD, 0) != 0) _exit(126);
    if (chdir(t->cwd ? t->cwd : "/") != 0) _exit(126);
    /* Stopping a repair half way is the worst outcome: a closed pipe must not. */
    if (t->must_finish) signal(SIGPIPE, SIG_IGN);
    else if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != keeper) _exit(126);
    if (ula_sandbox_init_no_new_privs() != 0 || ula_sandbox_keep_only_caps(0) != 0 ||
        ula_sandbox_apply_landlock(rules, n) != 0 ||
        ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_PTRACE | ULA_SECCOMP_DENY_ADMIN) != 0 ||
        forward_flush(sock) != 0) {
        static const char msg[] = "SANDBOX_DENY: could not confine the tool; not started\n";
        (void)!write(2, msg, sizeof(msg) - 1);
        _exit(126);
    }
    execve(t->bin, t->argv, env);
    _exit(127);
}

/* Starts the tool, serves its flushes and ends with its status. It outlives
 * this helper if the tool must finish. */
static void keeper(const struct ula_tool *t, int out_fd, pid_t parent) {
    int sv[2], null = open("/dev/null", O_RDWR | O_CLOEXEC);
    /* Not our caller's output: it would wait for a repair that goes on. */
    if (null < 0 || dup2(null, 0) < 0 || dup2(null, 1) < 0 || dup2(null, 2) < 0) _exit(126);
    if (t->must_finish) setsid();
    else if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent) _exit(126);
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) _exit(126);
    pid_t self = getpid(), pid = fork();
    if (pid < 0) _exit(126);
    if (pid == 0) {
        close(sv[0]);
        tool_child(t, out_fd, sv[1], self);
    }
    close(sv[1]);
    close(out_fd);
    int listener = receive_fd(sv[0]);
    if (listener >= 0 && ula_sandbox_init_no_new_privs() == 0 && ula_sandbox_keep_only_caps(1ULL << CAP_SYS_ADMIN) == 0) {
        serve_flush(listener, t->hold_fd);
    }
    if (listener >= 0) close(listener);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) _exit(126);
    }
    _exit(WIFEXITED(st) ? WEXITSTATUS(st) : 126);
}

static void keep(struct ula_tool_result *r, size_t *head, size_t *tail, const char *p, size_t n) {
    r->total += n;
    size_t k = ULA_TOOL_KEEP - *head;
    if (k > n) k = n;
    memcpy(r->head + *head, p, k);
    *head += k;
    p += k;
    n -= k;
    if (n > ULA_TOOL_KEEP) p += n - ULA_TOOL_KEEP, n = ULA_TOOL_KEEP;
    if (*tail + n > ULA_TOOL_KEEP) {
        size_t drop = *tail + n - ULA_TOOL_KEEP;
        memmove(r->tail, r->tail + drop, *tail - drop);
        *tail -= drop;
    }
    memcpy(r->tail + *tail, p, n);
    *tail += n;
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int ula_tool_run(const struct ula_tool *t, struct ula_tool_result *r) {
    memset(r, 0, sizeof(*r));
    r->status = -1;
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) return -1;
    fflush(NULL);
    pid_t self = getpid(), pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) keeper(t, p[1], self);
    close(p[1]);

    size_t head = 0, tail = 0;
    long end = now_ms() + t->timeout_s * 1000L;
    for (;;) {
        long left = end - now_ms();
        struct pollfd pf = { .fd = p[0], .events = POLLIN };
        int e = left > 0 ? poll(&pf, 1, (int)left) : 0;
        if (e < 0 && errno == EINTR) continue;
        if (e <= 0) {
            r->running = 1;
            break;
        }
        char buf[4096];
        ssize_t n = read(p[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        keep(r, &head, &tail, buf, (size_t)n);
    }
    close(p[0]);
    if (r->running) {
        if (t->must_finish) return 0;
        kill(pid, SIGKILL);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (WIFEXITED(st) && WEXITSTATUS(st) < 126) r->status = WEXITSTATUS(st);
    return 0;
}

/* Progress and prompts that say nothing about the result. */
static int is_noise(const char *s, const char *e) {
    static const char *const skip[] = { "- ", "Pass ", "Phase ", "Fix? ", NULL };
    for (int i = 0; skip[i]; i++) {
        size_t n = strlen(skip[i]);
        if ((size_t)(e - s) >= n && memcmp(s, skip[i], n) == 0) return 1;
    }
    return s == e;
}

void ula_tool_print(const struct ula_tool_result *r, const char *prefix, int lines) {
    static char all[2 * ULA_TOOL_KEEP + 1];
    static struct {
        const char *s, *e;
    } line[ULA_TOOL_KEEP];
    size_t h = strnlen(r->head, ULA_TOOL_KEEP), t = strnlen(r->tail, ULA_TOOL_KEEP);
    memcpy(all, r->head, h);
    memcpy(all + h, r->tail, t);
    const char *end = all + h + t;
    int n = 0, cut = r->total > h + t;
    for (const char *s = all; s < end && n < ULA_TOOL_KEEP;) {
        const char *nl = memchr(s, '\n', (size_t)(end - s)), *e = nl ? nl : end;
        const char *next = nl ? nl + 1 : end;
        while (s < e && (*s == ' ' || *s == '\t' || *s == '\r')) s++;
        if (!is_noise(s, e)) line[n].s = s, line[n++].e = e;
        s = next;
    }
    for (int i = 0; i < n; i++) {
        if (n > 2 * lines && i == lines) {
            printf("%s ... (%s%d lines left out)\n", prefix, cut ? "more than " : "", n - 2 * lines);
            i = n - lines;
        }
        printf("%s ", prefix);
        const char *s = line[i].s;
        for (int k = 0; s < line[i].e && k < 160; s++, k++) putchar(*s >= 32 && *s < 127 ? *s : '?');
        putchar('\n');
    }
}
