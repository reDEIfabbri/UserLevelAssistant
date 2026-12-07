/* Simulates a kernel without Landlock (landlock_create_ruleset -> ENOSYS) and
 * checks that ula_sandbox_apply_landlock() fails closed for privileged
 * processes and degrades only for unprivileged ones.
 * Usage: landlock_failclosed <expect: deny|allow>
 */
#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

static int fake_no_landlock(void) {
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_landlock_create_ruleset, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (ENOSYS & SECCOMP_RET_DATA)),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = { .len = sizeof(f) / sizeof(f[0]), .filter = f };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) return -1;
    return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (fake_no_landlock() != 0) { perror("seccomp"); return 2; }
    struct ula_landlock_rule rules[] = { { "/tmp", ula_ll_ro_mask(), 0 } };
    int rc = ula_sandbox_apply_landlock(rules, 1);
    int want_deny = strcmp(argv[1], "deny") == 0;
    if ((rc != 0) == want_deny) { printf("OK rc=%d expect=%s\n", rc, argv[1]); return 0; }
    printf("FAIL rc=%d expect=%s\n", rc, argv[1]);
    return 1;
}
