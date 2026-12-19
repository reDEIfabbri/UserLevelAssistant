#define _GNU_SOURCE
#include "ula_pkg.h"

#include <errno.h>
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
