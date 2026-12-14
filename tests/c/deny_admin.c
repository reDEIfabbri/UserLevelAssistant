/* ULA_SECCOMP_DENY_ADMIN: after the filter, namespace, mount, bpf, module
 * and handle-open syscalls fail with EPERM while ordinary file I/O works.
 * unshare(CLONE_NEWUSER) is the probe that would otherwise succeed for an
 * unprivileged user on most kernels. Exit 0 = behaves as specified. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <unistd.h>

static int expect_eperm(const char *what, long rc) {
    if (rc == -1 && errno == EPERM) return 0;
    fprintf(stderr, "FAIL: %s returned %ld (errno %d), expected EPERM\n", what, rc, errno);
    return 1;
}

int main(void) {
    if (ula_sandbox_init_no_new_privs() != 0) return 2;
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_ADMIN) != 0) return 2;
    int bad = 0;
    bad |= expect_eperm("unshare(CLONE_NEWUSER)", unshare(CLONE_NEWUSER));
    bad |= expect_eperm("setns", syscall(SYS_setns, -1, 0));
    bad |= expect_eperm("mount", mount("none", "/tmp", "tmpfs", 0, NULL));
    bad |= expect_eperm("bpf", syscall(SYS_bpf, 0, NULL, 0));
    bad |= expect_eperm("finit_module", syscall(SYS_finit_module, -1, "", 0));
    bad |= expect_eperm("open_by_handle_at", syscall(SYS_open_by_handle_at, -1, NULL, 0));
    int fd = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "FAIL: ordinary open blocked\n");
        bad = 1;
    } else {
        close(fd);
    }
    return bad;
}
