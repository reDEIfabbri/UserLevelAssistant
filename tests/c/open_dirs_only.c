/* ULA_SECCOMP_OPEN_DIRS_ONLY: after the filter, directories can be opened and
 * /proc/<pid>/fd links read, but no regular file (environ, mem, ...) can be
 * opened, by any open variant. Exit 0 = behaves as specified. */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>

static int fails(const char *what, int fd) {
    if (fd >= 0) {
        fprintf(stderr, "FAIL: %s was opened\n", what);
        close(fd);
        return 1;
    }
    return 0;
}

int main(void) {
    if (ula_sandbox_init_no_new_privs() != 0) return 2;
    if (ula_sandbox_install_seccomp(ULA_SECCOMP_OPEN_DIRS_ONLY) != 0) return 2;
    int bad = 0;

    DIR *d = opendir("/proc/self/fd");
    if (!d) {
        fprintf(stderr, "FAIL: opendir /proc/self/fd: %d\n", errno);
        bad = 1;
    } else {
        char buf[128];
        if (readlink("/proc/self/fd/0", buf, sizeof(buf)) < 0 && errno != ENOENT) {
            fprintf(stderr, "FAIL: readlink /proc/self/fd/0: %d\n", errno);
            bad = 1;
        }
        closedir(d);
    }
    bad |= fails("openat /proc/self/environ", openat(AT_FDCWD, "/proc/self/environ", O_RDONLY));
    bad |= fails("openat /proc/self/mem", openat(AT_FDCWD, "/proc/self/mem", O_RDONLY | O_CLOEXEC));
    bad |= fails("fopen /etc/hostname", fopen("/etc/hostname", "r") ? 0 : -1);
#ifdef SYS_open
    bad |= fails("open /proc/self/environ", (int)syscall(SYS_open, "/proc/self/environ", O_RDONLY));
#endif
    /* O_DIRECTORY on a regular file fails in the kernel with ENOTDIR. */
    int fd = openat(AT_FDCWD, "/proc/self/environ", O_RDONLY | O_DIRECTORY);
    bad |= fails("openat O_DIRECTORY /proc/self/environ", fd);
    if (fd < 0 && errno != ENOTDIR) {
        fprintf(stderr, "FAIL: expected ENOTDIR, got %d\n", errno);
        bad = 1;
    }
    return bad;
}
