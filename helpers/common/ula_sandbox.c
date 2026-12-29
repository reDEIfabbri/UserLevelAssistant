#define _GNU_SOURCE
#include "ula_sandbox.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/prctl.h>
#include <linux/seccomp.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#if defined(__x86_64__)
#define ULA_AUDIT_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define ULA_AUDIT_ARCH AUDIT_ARCH_AARCH64
#elif defined(__i386__)
#define ULA_AUDIT_ARCH AUDIT_ARCH_I386
#elif defined(__arm__)
#define ULA_AUDIT_ARCH AUDIT_ARCH_ARM
#elif defined(__riscv) && (__riscv_xlen == 64)
#define ULA_AUDIT_ARCH AUDIT_ARCH_RISCV64
#else
#error "Unsupported CPU architecture for seccomp-bpf audit arch check"
#endif

#ifndef PR_SET_NO_NEW_PRIVS
#define PR_SET_NO_NEW_PRIVS 38
#endif

#ifndef PR_CAP_AMBIENT
#define PR_CAP_AMBIENT 47
#define PR_CAP_AMBIENT_CLEAR_ALL 4
#endif

#ifndef LANDLOCK_ACCESS_FS_REFER
#define LANDLOCK_ACCESS_FS_REFER (1ULL << 13)
#endif
#ifndef LANDLOCK_ACCESS_FS_TRUNCATE
#define LANDLOCK_ACCESS_FS_TRUNCATE (1ULL << 14)
#endif
#ifndef LANDLOCK_ACCESS_FS_IOCTL_DEV
#define LANDLOCK_ACCESS_FS_IOCTL_DEV (1ULL << 15)
#endif

int ula_sandbox_init_no_new_privs(void) {
    static const char *const dangerous_env[] = {
        "LD_PRELOAD", "LD_LIBRARY_PATH", "LD_AUDIT",
        "BASH_ENV", "ENV", "CDPATH", "IFS",
        "GIT_SSH_COMMAND", "GIT_EXEC_PATH", "GIT_TEMPLATE_DIR",
        "APT_CONFIG", NULL
    };
    for (size_t i = 0; dangerous_env[i] != NULL; i++) {
        unsetenv(dangerous_env[i]);
    }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        return -1;
    }
    return 0;
}

int ula_sandbox_keep_only_caps(uint64_t keep_mask) {
    struct __user_cap_header_struct hdr;
    struct __user_cap_data_struct data[2];

    memset(&hdr, 0, sizeof(hdr));
    memset(data, 0, sizeof(data));
    hdr.version = _LINUX_CAPABILITY_VERSION_3;
    hdr.pid = 0;

    if (syscall(SYS_capget, &hdr, data) != 0) {
        return -1;
    }

    /* Clear ambient caps if supported */
    (void)prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);

    uint64_t permitted = ((uint64_t)data[1].permitted << 32) | (uint64_t)data[0].permitted;
    uint64_t effective = ((uint64_t)data[1].effective << 32) | (uint64_t)data[0].effective;

    /* Drop bounding set bits only if CAP_SETPCAP (bit 8) is held */
    if ((effective & (1ULL << 8)) != 0) {
        for (int cap = 0; cap <= 40; cap++) {
            if ((keep_mask & (1ULL << cap)) == 0) {
                (void)prctl(PR_CAPBSET_DROP, cap, 0, 0, 0);
            }
        }
    }

    uint64_t new_perm = permitted & keep_mask;
    uint64_t new_eff  = effective & keep_mask;

    data[0].permitted   = (uint32_t)(new_perm & 0xFFFFFFFFULL);
    data[1].permitted   = (uint32_t)(new_perm >> 32);
    data[0].effective   = (uint32_t)(new_eff & 0xFFFFFFFFULL);
    data[1].effective   = (uint32_t)(new_eff >> 32);
    data[0].inheritable = 0;
    data[1].inheritable = 0;

    if (syscall(SYS_capset, &hdr, data) != 0) {
        return -1;
    }
    return 0;
}

int ula_sandbox_set_effective_caps(uint64_t eff_mask) {
    struct __user_cap_header_struct hdr;
    struct __user_cap_data_struct data[2];
    memset(&hdr, 0, sizeof(hdr));
    memset(data, 0, sizeof(data));
    hdr.version = _LINUX_CAPABILITY_VERSION_3;
    if (syscall(SYS_capget, &hdr, data) != 0) return -1;
    uint64_t permitted = ((uint64_t)data[1].permitted << 32) | (uint64_t)data[0].permitted;
    uint64_t eff = permitted & eff_mask;
    data[0].effective = (uint32_t)(eff & 0xFFFFFFFFULL);
    data[1].effective = (uint32_t)(eff >> 32);
    return syscall(SYS_capset, &hdr, data) == 0 ? 0 : -1;
}

uint64_t ula_ll_ro_mask(void) {
    return LANDLOCK_ACCESS_FS_READ_FILE |
           LANDLOCK_ACCESS_FS_READ_DIR;
}

uint64_t ula_ll_ro_dev_mask(void) {
    return ula_ll_ro_mask() | LANDLOCK_ACCESS_FS_IOCTL_DEV;
}

uint64_t ula_ll_rw_mask(void) {
    return LANDLOCK_ACCESS_FS_READ_FILE |
           LANDLOCK_ACCESS_FS_READ_DIR |
           LANDLOCK_ACCESS_FS_WRITE_FILE |
           LANDLOCK_ACCESS_FS_REMOVE_FILE |
           LANDLOCK_ACCESS_FS_REMOVE_DIR |
           LANDLOCK_ACCESS_FS_MAKE_REG |
           LANDLOCK_ACCESS_FS_MAKE_DIR |
           LANDLOCK_ACCESS_FS_TRUNCATE |
           LANDLOCK_ACCESS_FS_IOCTL_DEV;
}

uint64_t ula_ll_exec_ro_mask(void) {
    return LANDLOCK_ACCESS_FS_READ_FILE |
           LANDLOCK_ACCESS_FS_READ_DIR |
           LANDLOCK_ACCESS_FS_EXECUTE;
}

static uint64_t landlock_supported_fs_mask(long abi) {
    uint64_t mask =
        LANDLOCK_ACCESS_FS_EXECUTE |
        LANDLOCK_ACCESS_FS_WRITE_FILE |
        LANDLOCK_ACCESS_FS_READ_FILE |
        LANDLOCK_ACCESS_FS_READ_DIR |
        LANDLOCK_ACCESS_FS_REMOVE_DIR |
        LANDLOCK_ACCESS_FS_REMOVE_FILE |
        LANDLOCK_ACCESS_FS_MAKE_CHAR |
        LANDLOCK_ACCESS_FS_MAKE_DIR |
        LANDLOCK_ACCESS_FS_MAKE_REG |
        LANDLOCK_ACCESS_FS_MAKE_SOCK |
        LANDLOCK_ACCESS_FS_MAKE_FIFO |
        LANDLOCK_ACCESS_FS_MAKE_BLOCK |
        LANDLOCK_ACCESS_FS_MAKE_SYM;
    if (abi >= 2) {
        mask |= LANDLOCK_ACCESS_FS_REFER;
    }
    if (abi >= 3) {
        mask |= LANDLOCK_ACCESS_FS_TRUNCATE;
    }
    if (abi >= 5) {
        mask |= LANDLOCK_ACCESS_FS_IOCTL_DEV;
    }
    return mask;
}

/*
 * A process is "privileged" if it holds any capability, runs as root, or was
 * started through a setuid/setgid/file-capability binary (AT_SECURE). Such
 * helpers must never run without Landlock, because their extra privileges
 * (cap_dac_read_search, cap_dac_override, setgid input/journal, ...) are only
 * safe when confined to the helper's single target subtree.
 */
int ula_sandbox_process_is_privileged(void) {
    if (getuid() == 0 || geteuid() == 0 || getauxval(AT_SECURE) != 0) {
        return 1;
    }
    struct __user_cap_header_struct hdr;
    struct __user_cap_data_struct data[2];
    memset(&hdr, 0, sizeof(hdr));
    memset(data, 0, sizeof(data));
    hdr.version = _LINUX_CAPABILITY_VERSION_3;
    if (syscall(SYS_capget, &hdr, data) != 0) {
        return 1; /* cannot prove we are unprivileged: treat as privileged */
    }
    return (data[0].permitted | data[1].permitted |
            data[0].effective | data[1].effective) != 0;
}

int ula_sandbox_apply_landlock(const struct ula_landlock_rule *rules, size_t count) {
    long abi = syscall(SYS_landlock_create_ruleset, NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (abi < 0) {
        if (errno == ENOSYS || errno == EOPNOTSUPP) {
            /*
             * Landlock is not compiled in or not enabled (lsm= boot parameter).
             * Fail closed for privileged helpers; unprivileged Tier A helpers
             * may continue, since Landlock is only defense in depth for them.
             */
            if (ula_sandbox_process_is_privileged()) {
                fprintf(stderr, "SANDBOX_DENY: Landlock unavailable (%s); refusing to run a privileged helper "
                                "without filesystem confinement. Enable Landlock in the kernel (lsm=...,landlock).\n",
                        errno == ENOSYS ? "not compiled in" : "disabled at boot");
                return -1;
            }
            return 0;
        }
        return -1;
    }

    uint64_t supported = landlock_supported_fs_mask(abi);
    struct landlock_ruleset_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.handled_access_fs = supported;

    /* Pass v1 size (8 bytes = sizeof(__u64)) for universal kernel compatibility */
    int ruleset_fd = (int)syscall(SYS_landlock_create_ruleset, &attr, sizeof(attr.handled_access_fs), 0);
    if (ruleset_fd < 0) {
        return -1;
    }

    const uint64_t file_only_rights =
        LANDLOCK_ACCESS_FS_EXECUTE |
        LANDLOCK_ACCESS_FS_WRITE_FILE |
        LANDLOCK_ACCESS_FS_READ_FILE |
        LANDLOCK_ACCESS_FS_TRUNCATE |
        LANDLOCK_ACCESS_FS_IOCTL_DEV;

    for (size_t i = 0; i < count; i++) {
        if (!rules[i].path) {
            continue;
        }
        int fd = open(rules[i].path, O_PATH | O_CLOEXEC);
        if (fd < 0) {
            if (rules[i].optional && (errno == ENOENT || errno == ENOTDIR)) {
                continue;
            }
            close(ruleset_fd);
            return -1;
        }
        struct stat st;
        if (fstat(fd, &st) != 0) {
            close(fd);
            close(ruleset_fd);
            return -1;
        }
        uint64_t allowed = rules[i].access & supported;
        if (!S_ISDIR(st.st_mode)) {
            allowed &= file_only_rights;
        }
        if (allowed != 0) {
            struct landlock_path_beneath_attr pb;
            memset(&pb, 0, sizeof(pb));
            pb.allowed_access = allowed;
            pb.parent_fd = fd;
            if (syscall(SYS_landlock_add_rule, ruleset_fd, LANDLOCK_RULE_PATH_BENEATH, &pb, 0) != 0) {
                close(fd);
                close(ruleset_fd);
                return -1;
            }
        }
        close(fd);
    }

    if (syscall(SYS_landlock_restrict_self, ruleset_fd, 0) != 0) {
        close(ruleset_fd);
        return -1;
    }
    close(ruleset_fd);
    return 0;
}

int ula_sandbox_install_seccomp(uint32_t flags) {
    struct sock_filter insns[192];
    size_t n = 0;

    /* 1. Validate CPU architecture */
    insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
    insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ULA_AUDIT_ARCH, 1, 0);
    insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);

    /* 2. Load syscall number */
    insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));

    if (flags & ULA_SECCOMP_DENY_EXECVE) {
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_execve, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_execveat, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
    }

    if (flags & ULA_SECCOMP_DENY_ADMIN) {
        static const int admin_nrs[] = {
            __NR_mount, __NR_umount2, __NR_pivot_root, __NR_chroot, __NR_setns, __NR_unshare,
            __NR_bpf, __NR_perf_event_open, __NR_init_module, __NR_finit_module, __NR_delete_module,
            __NR_kexec_load, __NR_reboot, __NR_swapon, __NR_swapoff, __NR_sethostname,
            __NR_setdomainname, __NR_name_to_handle_at, __NR_open_by_handle_at, __NR_quotactl,
            __NR_settimeofday, __NR_clock_settime, __NR_acct, __NR_keyctl, __NR_add_key,
#ifdef __NR_kexec_file_load
            __NR_kexec_file_load,
#endif
#ifdef __NR_iopl
            __NR_iopl,
#endif
#ifdef __NR_ioperm
            __NR_ioperm,
#endif
#ifdef __NR_fsopen
            __NR_fsopen, __NR_fsmount, __NR_fsconfig, __NR_move_mount, __NR_open_tree,
#endif
#ifdef __NR_mount_setattr
            __NR_mount_setattr,
#endif
        };
        for (size_t i = 0; i < sizeof(admin_nrs) / sizeof(admin_nrs[0]); i++) {
            insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)admin_nrs[i], 0, 1);
            insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        }
    }

    if (flags & ULA_SECCOMP_DENY_PTRACE) {
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ptrace, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_process_vm_readv, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_process_vm_writev, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
    }

    if (flags & ULA_SECCOMP_OPEN_DIRS_ONLY) {
#ifdef __NR_open
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_open, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
#endif
#ifdef __NR_creat
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_creat, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
#endif
#ifdef __NR_openat2
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_openat2, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS);
#endif
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_open_by_handle_at, 0, 1);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        /* openat: allow only if (flags & O_DIRECTORY) */
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_openat, 0, 5);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2]));
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, O_DIRECTORY, 1, 0);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    }

    if (flags & ULA_SECCOMP_SYSLOG_READ_ONLY) {
        /* If nr == syslog, allow only action 3 (READ_ALL) or 10 (SIZE_BUFFER) */
        size_t skip_idx = n;
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_syslog, 0, 0);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]));
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 3, 2, 0);
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 10, 1, 0);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
        insns[skip_idx].jf = (uint8_t)(n - skip_idx - 2);
    }

    if (flags & (ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_DENY_NET_INET)) {
        size_t jmp_idx = n;
        insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 0, 0);
        insns[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]));
        if (flags & ULA_SECCOMP_DENY_NET_ALL) {
            if (flags & ULA_SECCOMP_ALLOW_UNIX) {
                insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 0, 1);
                insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
            }
            if (flags & ULA_SECCOMP_ALLOW_NETLINK) {
                insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_NETLINK, 0, 1);
                insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
            }
            if (flags & ULA_SECCOMP_ALLOW_BLUETOOTH) {
                insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_BLUETOOTH, 0, 1);
                insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
            }
            insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
        } else {
            /* ULA_SECCOMP_DENY_NET_INET: block AF_INET, AF_INET6, AF_PACKET */
            insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 2, 0);
            insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 1, 0);
            insns[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_PACKET, 0, 1);
            insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
            insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
        }
        insns[jmp_idx].jf = (uint8_t)(n - jmp_idx - 1);
    }

    insns[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);

    struct sock_fprog prog = {
        .len = (unsigned short)n,
        .filter = insns,
    };

    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) {
        return -1;
    }
    return 0;
}

int ula_has_path_traversal(const char *path) {
    if (!path || path[0] == '\0') {
        return 1;
    }
    if (strcmp(path, "..") == 0 || strncmp(path, "../", 3) == 0 ||
        strstr(path, "/../") != NULL) {
        return 1;
    }
    size_t len = strlen(path);
    if (len >= 3 && strcmp(path + len - 3, "/..") == 0) {
        return 1;
    }
    return 0;
}

int ula_has_shell_metachars(const char *s) {
    if (!s) {
        return 1;
    }
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case ';': case '&': case '|': case '$': case '`':
            case '>': case '<': case '(': case ')': case '{':
            case '}': case '\n': case '\r':
                return 1;
            default:
                break;
        }
    }
    return 0;
}

int ula_validate_bdf(const char *s) {
    /* Strict NNNN:NN:NN.N */
    if (!s || strlen(s) != 12) {
        return 0;
    }
    for (int i = 0; i < 12; i++) {
        if (i == 4 || i == 7) {
            if (s[i] != ':') return 0;
        } else if (i == 10) {
            if (s[i] != '.') return 0;
        } else if (i == 11) {
            if (s[i] < '0' || s[i] > '7') return 0;
        } else {
            if (!isxdigit((unsigned char)s[i])) return 0;
        }
    }
    return 1;
}

int ula_sandbox_install_seccomp_prog(const struct sock_filter *body, size_t n) {
    struct sock_filter insns[208];
    if (!body || n == 0 || n > 200) {
        errno = EINVAL;
        return -1;
    }
    size_t k = 0;
    insns[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
    insns[k++] = (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ULA_AUDIT_ARCH, 1, 0);
    insns[k++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
    insns[k++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
    memcpy(insns + k, body, n * sizeof(*body));
    struct sock_fprog prog = { .len = (unsigned short)(k + n), .filter = insns };
    return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) == 0 ? 0 : -1;
}

#define ULA_DENY_NR(nr) \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), \
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)

int ula_sandbox_files_read_only(void) {
    const struct sock_filter body[] = {
#ifdef __NR_open
        ULA_DENY_NR(__NR_open), ULA_DENY_NR(__NR_creat), ULA_DENY_NR(__NR_unlink), ULA_DENY_NR(__NR_rename), ULA_DENY_NR(__NR_rmdir),
#endif
#ifdef __NR_renameat
        ULA_DENY_NR(__NR_renameat),
#endif
        ULA_DENY_NR(__NR_openat2), ULA_DENY_NR(__NR_unlinkat), ULA_DENY_NR(__NR_renameat2),
        ULA_DENY_NR(__NR_truncate), ULA_DENY_NR(__NR_ftruncate),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_openat, 0, 3),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2])),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, O_WRONLY | O_RDWR | O_CREAT | O_TRUNC, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    return ula_sandbox_install_seccomp_prog(body, sizeof(body) / sizeof(body[0]));
}

int ula_validate_iface(const char *s) {
    if (!s || s[0] == '\0' || strlen(s) > 15) {
        return 0;
    }
    for (const char *p = s; *p; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '-' || *p == '.')) {
            return 0;
        }
    }
    return 1;
}

int ula_validate_pkg_name(const char *s) {
    if (!s || s[0] == '\0' || strlen(s) > 128) {
        return 0;
    }
    if (!isalnum((unsigned char)s[0])) {
        return 0;
    }
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(islower(c) || isdigit(c) || c == '+' || c == '.' || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

int ula_validate_unit_name(const char *s) {
    if (!s || s[0] == '\0' || strlen(s) > 128) {
        return 0;
    }
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '@' || c == '.' || c == '_' || c == '-' || c == ':')) {
            return 0;
        }
    }
    return 1;
}

int ula_validate_secret_name(const char *s) {
    if (!s || strlen(s) < 2 || strlen(s) > 48) {
        return 0;
    }
    if (!islower((unsigned char)s[0])) {
        return 0;
    }
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(islower(c) || isdigit(c) || c == '_')) {
            return 0;
        }
    }
    return 1;
}

int ula_is_protected_unit(const char *unit) {
    if (!unit || unit[0] == '\0') {
        return 1;
    }
    static const char *const protected_list[] = {
        "ulad", "ulad.service",
        "nftables", "nftables.service",
        "iptables", "iptables.service",
        "ip6tables", "ip6tables.service",
        "ufw", "ufw.service",
        "firewalld", "firewalld.service",
        "sshd", "sshd.service", "ssh", "ssh.service",
        "polkit", "polkit.service",
        "dbus", "dbus.service", "dbus-broker", "dbus-broker.service",
        "systemd-logind", "systemd-logind.service",
        "display-manager", "display-manager.service",
        "gdm", "gdm.service", "gdm3", "gdm3.service",
        "lightdm", "lightdm.service", "sddm", "sddm.service",
        NULL
    };
    for (size_t i = 0; protected_list[i] != NULL; i++) {
        if (strcmp(unit, protected_list[i]) == 0) {
            return 1;
        }
    }
    if (strncmp(unit, "getty@", 6) == 0 ||
        strncmp(unit, "serial-getty@", 13) == 0 ||
        strncmp(unit, "ula-x11@", 8) == 0) {
        return 1;
    }
    return 0;
}

int ula_is_protected_etc_path(const char *path) {
    if (!path || path[0] != '/') {
        return 1;
    }
    if (ula_has_path_traversal(path)) {
        return 1;
    }
    static const char *const protected_prefixes[] = {
        "/etc/shadow",
        "/etc/gshadow",
        "/etc/security/",
        "/etc/sudoers",
        "/etc/polkit-1/",
        "/etc/pam.d/",
        "/etc/ula/",
        "/etc/ssl/private/",
        "/etc/letsencrypt/live/",
        "/etc/letsencrypt/archive/",
        "/etc/wireguard/",
        "/etc/ssh/ssh_host_",
        "/etc/nftables",
        "/etc/udev/rules.d/90-ula.rules",
        "/etc/systemd/system/ulad",
        "/etc/systemd/system/ula-worker.slice",
        NULL
    };
    for (size_t i = 0; protected_prefixes[i] != NULL; i++) {
        size_t len = strlen(protected_prefixes[i]);
        if (strncmp(path, protected_prefixes[i], len) == 0) {
            return 1;
        }
    }
    /* Must reside strictly under /etc/ or /boot/grub/ */
    if (strncmp(path, "/etc/", 5) != 0 && strncmp(path, "/boot/grub/", 11) != 0) {
        return 1;
    }
    return 0;
}

void ula_scrub_kptr_line(const char *in, char *out, size_t out_sz) {
    if (!in || !out || out_sz == 0) {
        return;
    }
    size_t i = 0, o = 0;
    while (in[i] != '\0' && o + 1 < out_sz) {
        /* Scrub 64-bit / 32-bit hex addresses like 0xffff... or ffffffff81... */
        if ((in[i] == '0' && (in[i + 1] == 'x' || in[i + 1] == 'X') &&
             strncmp(&in[i + 2], "ffff", 4) == 0)) {
            size_t j = i + 2;
            while (isxdigit((unsigned char)in[j])) j++;
            if (j - (i + 2) >= 8) {
                int written = snprintf(out + o, out_sz - o, "[kptr]");
                if (written > 0) o += (size_t)written;
                i = j;
                continue;
            }
        }
        out[o++] = in[i++];
    }
    out[o] = '\0';
}

static uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0) x = 0x9E3779B9U;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static double rand_unit(uint32_t *state) {
    return (double)(xorshift32(state) & 0xFFFFFFU) / (double)0xFFFFFFU;
}

void ula_pick_inner_target(int bx, int by, int bw, int bh, uint32_t seed, int *ox, int *oy) {
    uint32_t rng = seed ? seed : 0xA5A5F00DU;
    if (bw <= 4) {
        *ox = bx + bw / 2;
    } else {
        double u = 0.20 + 0.60 * rand_unit(&rng); /* inner 60% */
        *ox = bx + (int)lround(u * (double)bw);
    }
    if (bh <= 4) {
        *oy = by + bh / 2;
    } else {
        double v = 0.20 + 0.60 * rand_unit(&rng);
        *oy = by + (int)lround(v * (double)bh);
    }
}

size_t ula_generate_human_curve(
    int x0, int y0, int x1, int y1, int target_w, uint32_t seed,
    struct ula_curve_point *pts, size_t max_pts,
    int *total_ms_out, double *max_perp_dev_out)
{
    if (!pts || max_pts < 2) {
        return 0;
    }
    uint32_t rng = seed ? seed : 0x517CC1B7U;
    double dx = (double)(x1 - x0);
    double dy = (double)(y1 - y0);
    double dist = hypot(dx, dy);
    if (dist < 1.0) {
        pts[0] = (struct ula_curve_point){ x1, y1, 16 };
        if (total_ms_out) *total_ms_out = 16;
        if (max_perp_dev_out) *max_perp_dev_out = 0.0;
        return 1;
    }

    double w = (target_w > 4) ? (double)target_w : 24.0;
    /* Fitts's Law: T = a + b * log2(1 + D/W), bounded cleanly [120, 480] ms */
    double base_ms = 115.0 + 88.0 * log2(1.0 + dist / w);
    double jitter_scale = 0.92 + 0.16 * rand_unit(&rng);
    int total_ms = (int)lround(base_ms * jitter_scale);
    if (total_ms < 120) total_ms = 120;
    if (total_ms > 480) total_ms = 480;

    /* ~90 Hz sampling (11 ms steps) */
    size_t steps = (size_t)(total_ms / 11);
    if (steps < 12) steps = 12;
    if (steps >= max_pts) steps = max_pts - 1;

    /* Unit chord & perpendicular normal */
    double ux = dx / dist;
    double uy = dy / dist;
    double nx = -uy;
    double ny = ux;

    /* Perpendicular curve bow (6%..14% of distance) for natural arc */
    double side = (rand_unit(&rng) >= 0.5) ? 1.0 : -1.0;
    double amp1 = side * dist * (0.07 + 0.07 * rand_unit(&rng));
    double amp2 = side * dist * (0.04 + 0.06 * rand_unit(&rng));

    /* Subtle overshoot target for long moves (> 300 px) */
    double over_x = (double)x1;
    double over_y = (double)y1;
    if (dist > 300.0) {
        double ov = 6.0 + 8.0 * rand_unit(&rng);
        over_x += ux * ov + nx * (side * 3.0);
        over_y += uy * ov + ny * (side * 3.0);
    }

    double p1x = (double)x0 + dx * 0.30 + nx * amp1;
    double p1y = (double)y0 + dy * 0.30 + ny * amp1;
    double p2x = (double)x0 + dx * 0.72 + nx * amp2;
    double p2y = (double)y0 + dy * 0.72 + ny * amp2;

    double max_dev = 0.0;
    int prev_t = 0;

    for (size_t i = 0; i <= steps; i++) {
        double tau = (double)i / (double)steps;
        /* Minimum-jerk velocity profile: s(tau) = 10*tau^3 - 15*tau^4 + 6*tau^5 */
        double t2 = tau * tau;
        double t3 = t2 * tau;
        double s = 10.0 * t3 - 15.0 * t3 * tau + 6.0 * t3 * t2;
        double oms = 1.0 - s;

        double bx_pt = oms * oms * oms * (double)x0 +
                       3.0 * oms * oms * s * p1x +
                       3.0 * oms * s * s * p2x +
                       s * s * s * over_x;
        double by_pt = oms * oms * oms * (double)y0 +
                       3.0 * oms * oms * s * p1y +
                       3.0 * oms * s * s * p2y +
                       s * s * s * over_y;

        /* Blend overshoot back cleanly into exact (x1, y1) in final 15% */
        if (dist > 300.0 && tau > 0.85) {
            double k = (tau - 0.85) / 0.15;
            bx_pt = bx_pt * (1.0 - k) + (double)x1 * k;
            by_pt = by_pt * (1.0 - k) + (double)y1 * k;
        }

        /* Subtle physiological micro-jitter (+/- 1 px) except endpoints */
        if (i > 0 && i < steps) {
            bx_pt += (rand_unit(&rng) - 0.5) * 2.0;
            by_pt += (rand_unit(&rng) - 0.5) * 2.0;
        }

        int px = (int)lround(bx_pt);
        int py = (int)lround(by_pt);
        if (i == steps) {
            px = x1;
            py = y1;
        }

        /* Compute true perpendicular deviation from straight chord |(p - p0) x u| */
        double vx = (double)(px - x0);
        double vy = (double)(py - y0);
        double perp = fabs(vx * uy - vy * ux);
        if (perp > max_dev) {
            max_dev = perp;
        }

        int cur_t = (int)lround(tau * (double)total_ms);
        int dt = (i == 0) ? 0 : (cur_t - prev_t);
        if (i > 0 && dt < 4) dt = 4;
        prev_t = cur_t;

        pts[i] = (struct ula_curve_point){ px, py, dt };
    }

    if (total_ms_out) *total_ms_out = total_ms;
    if (max_perp_dev_out) *max_perp_dev_out = max_dev;
    return steps + 1;
}
