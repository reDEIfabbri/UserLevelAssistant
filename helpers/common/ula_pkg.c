#define _GNU_SOURCE
#include "ula_pkg.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <grp.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

void ula_drop_proxy_env(void) {
    static const char *const vars[] = {
        "http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ftp_proxy", "FTP_PROXY",
        "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY", NULL
    };
    for (size_t i = 0; vars[i]; i++) unsetenv(vars[i]);
}

static int wait_status(pid_t pid) {
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int ula_exec_status(const char *bin, char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execv(bin, argv);
        _exit(127);
    }
    return wait_status(pid);
}

int ula_exec_offline(const char *bin, char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        ula_drop_proxy_env();
        if (unshare(CLONE_NEWNET) != 0) {
            fprintf(stderr, "UNAVAILABLE: cannot isolate package scripts from the network (unshare: %s); refusing to install\n",
                    strerror(errno));
            _exit(126);
        }
        execv(bin, argv);
        _exit(127);
    }
    return wait_status(pid);
}

int ula_exec_capture(const char *bin, char *const argv[], char *buf, size_t buf_sz, long drop_uid) {
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        close(pipefd[1]);
        if (drop_uid >= 0 && geteuid() == 0) {
            if (setgroups(0, NULL) != 0 || setresgid((gid_t)drop_uid, (gid_t)drop_uid, (gid_t)drop_uid) != 0 ||
                setresuid((uid_t)drop_uid, (uid_t)drop_uid, (uid_t)drop_uid) != 0) {
                _exit(126);
            }
        }
        execv(bin, argv);
        _exit(127);
    }
    close(pipefd[1]);
    size_t total = 0;
    if (buf && buf_sz > 0) {
        ssize_t r;
        while (total + 1 < buf_sz && (r = read(pipefd[0], buf + total, buf_sz - 1 - total)) > 0) {
            total += (size_t)r;
        }
        buf[total] = '\0';
    }
    close(pipefd[0]); /* a child with more output gets SIGPIPE */
    return wait_status(pid);
}

int ula_pkg_plan_removes_essential(const char *plan_text) {
    if (!plan_text) return 0;
    static const char *const essentials[] = {
        "systemd", "linux-image", "linux ", "sudo", "openssh-server",
        "network-manager", "nftables", "libc6", "glibc", NULL
    };
    const char *p = plan_text;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (strncmp(line, "Remv ", 5) == 0 || strstr(line, "REMOVE ") != NULL ||
            strstr(line, "will be REMOVED:") != NULL || strstr(line, "removing ") != NULL) {
            for (size_t i = 0; essentials[i] != NULL; i++) {
                if (strstr(line, essentials[i]) != NULL) return 1;
            }
        }
        p = nl ? (nl + 1) : (p + len);
    }
    return 0;
}

#define STAGE_FMT_OK(buf, sz, ...) (snprintf((buf), (sz), __VA_ARGS__) < (int)(sz))

static int under_any_root(const char *const *roots, const char *real) {
    for (size_t i = 0; roots[i]; i++) {
        char rr[PATH_MAX];
        if (!realpath(roots[i], rr)) continue;
        size_t n = strlen(rr);
        if (strncmp(real, rr, n) == 0 && real[n] == '/') return 1;
    }
    return 0;
}

int ula_stage_copy(const struct ula_stage_req *rq, const char *arg, char *staged, size_t staged_sz, char sha[65],
                   char *base, size_t base_sz) {
    char real[PATH_MAX];
    if (!realpath(arg, real) || !under_any_root(rq->roots, real)) {
        fprintf(stderr, "%s must be under an allowed directory\n", arg);
        return 2;
    }
    /* O_PATH first: nothing is really opened (no FIFO hang, no device
     * open side effects) until the inode is known to be a regular file
     * owned by the build user. A directory component swapped for a symlink
     * after realpath() can only point at another file that user owns. */
    int pfd = open(real, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if (pfd < 0) {
        fprintf(stderr, "cannot open %s: %s\n", real, strerror(errno));
        return 2;
    }
    struct stat st;
    if (fstat(pfd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_nlink != 1 || (st.st_uid != rq->owner_uid && !(rq->has_alt_owner && st.st_uid == rq->alt_owner_uid)) ||
        st.st_size <= 0 || st.st_size > rq->max_bytes) {
        fprintf(stderr, "source must be a regular single-link file owned by ula (or ulad, for downloads), 1 byte..%lld bytes\n", rq->max_bytes);
        close(pfd);
        return 2;
    }
    char fdpath[64];
    snprintf(fdpath, sizeof(fdpath), "/proc/self/fd/%d", pfd);
    int in = open(fdpath, O_RDONLY | O_CLOEXEC);
    close(pfd);
    if (in < 0) {
        fprintf(stderr, "cannot open %s: %s\n", real, strerror(errno));
        return 2;
    }
    const char *slash = strrchr(real, '/');
    if (!STAGE_FMT_OK(base, base_sz, "%s", slash ? slash + 1 : real)) base[base_sz - 1] = '\0';
    for (char *p = base; *p; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '.' || *p == '_' || *p == '-' || *p == '+' || *p == ':')) *p = '_';
    }

    (void)mkdir(rq->stage_dir, 0711);
    struct stat sd;
    if (lstat(rq->stage_dir, &sd) != 0 || !S_ISDIR(sd.st_mode) || (sd.st_mode & 022) ||
        (rq->stage_must_be_root && sd.st_uid != 0)) {
        fprintf(stderr, "staging directory %s must be a root-owned directory not writable by others\n", rq->stage_dir);
        close(in);
        return 4;
    }
    char tmp[PATH_MAX];
    if (!STAGE_FMT_OK(tmp, sizeof(tmp), "%s/.incoming-XXXXXX", rq->stage_dir)) {
        close(in);
        return 2;
    }
    int out = mkstemp(tmp);
    if (out < 0) {
        fprintf(stderr, "cannot create staging file in %s: %s\n", rq->stage_dir, strerror(errno));
        close(in);
        return 1;
    }
    char buf[65536];
    ssize_t n;
    long long total = 0;
    int ok = 1;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        total += n;
        if (total > rq->max_bytes || write(out, buf, (size_t)n) != n) {
            ok = 0;
            break;
        }
    }
    if (n < 0) ok = 0;
    close(in);
    if (fchmod(out, 0644) != 0 || close(out) != 0) ok = 0;
    if (!ok) {
        unlink(tmp);
        fprintf(stderr, "copy failed\n");
        return 1;
    }

    char sum_out[256];
    char *sum_argv[] = { "sha256sum", tmp, NULL };
    if (ula_exec_capture("/usr/bin/sha256sum", sum_argv, sum_out, sizeof(sum_out), -1) != 0 ||
        strlen(sum_out) < 64) {
        unlink(tmp);
        fprintf(stderr, "sha256sum failed\n");
        return 4;
    }
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)sum_out[i])) {
            unlink(tmp);
            return 1;
        }
        sha[i] = (char)tolower((unsigned char)sum_out[i]);
    }
    sha[64] = '\0';
    if (!STAGE_FMT_OK(staged, staged_sz, "%s/%s%s", rq->stage_dir, sha, rq->ext) || rename(tmp, staged) != 0) {
        unlink(tmp);
        return 1;
    }
    return 0;
}

