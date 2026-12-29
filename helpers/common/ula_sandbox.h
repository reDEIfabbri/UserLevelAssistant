#ifndef ULA_SANDBOX_H
#define ULA_SANDBOX_H

#include <stddef.h>
#include <stdint.h>

/* Standard ULA helper exit codes (0..4) */
#define ULA_EXIT_OK      0
#define ULA_EXIT_ERR     1
#define ULA_EXIT_USAGE   2
#define ULA_EXIT_POLICY  3
#define ULA_EXIT_UNAVAIL 4

/* Seccomp-BPF policy flags */
#define ULA_SECCOMP_DENY_EXECVE      (1U << 0)
#define ULA_SECCOMP_DENY_NET_INET    (1U << 1)
#define ULA_SECCOMP_DENY_NET_ALL     (1U << 2)
#define ULA_SECCOMP_ALLOW_UNIX       (1U << 3)
#define ULA_SECCOMP_ALLOW_NETLINK    (1U << 4)
#define ULA_SECCOMP_DENY_PTRACE      (1U << 5)
#define ULA_SECCOMP_SYSLOG_READ_ONLY (1U << 6)
#define ULA_SECCOMP_ALLOW_BLUETOOTH  (1U << 7)
/* openat() only with O_DIRECTORY (open/creat/openat2/open_by_handle_at
 * denied): a process holding CAP_SYS_PTRACE / CAP_DAC_READ_SEARCH can list
 * /proc/<pid>/fd and readlink() entries but cannot open environ, mem, or any
 * other regular file (ENOTDIR). */
#define ULA_SECCOMP_OPEN_DIRS_ONLY   (1U << 8)
/* Deny what CAP_SYS_ADMIN (and similar) would unlock: mount/namespace,
 * bpf/perf, module and kexec loading, reboot/swap, port I/O, handle opens.
 * For helpers that hold such a capability for a narrow step only. */
#define ULA_SECCOMP_DENY_ADMIN       (1U << 9)

/* Landlock rule descriptor */
struct ula_landlock_rule {
    const char *path;
    uint64_t    access;
    int         optional; /* 1 = ignore ENOENT when path does not exist on host */
};

/* Human-kinematics pointer trajectory sample */
struct ula_curve_point {
    int x;
    int y;
    int dt_ms;
};

/* 1. Startup self-confinement */
int  ula_sandbox_init_no_new_privs(void);
int  ula_sandbox_keep_only_caps(uint64_t keep_mask);
/* Set the effective set to permitted & eff_mask (permitted is unchanged). */
int  ula_sandbox_set_effective_caps(uint64_t eff_mask);
int  ula_sandbox_process_is_privileged(void);
int  ula_sandbox_apply_landlock(const struct ula_landlock_rule *rules, size_t count);
int  ula_sandbox_install_seccomp(uint32_t flags);
/* Stack one more seccomp filter. The architecture check and the load of the
 * syscall number are prepended: `body` starts with A = seccomp_data.nr and
 * must end every path with a BPF_RET. Needs no_new_privs (set by
 * ula_sandbox_init_no_new_privs). At most 200 instructions. */
struct sock_filter;
int  ula_sandbox_install_seccomp_prog(const struct sock_filter *body, size_t n);
/* From here on files can be opened with openat() for reading only (open, creat
 * and openat2 are denied), and none can be deleted, renamed or cut. */
int  ula_sandbox_files_read_only(void);

/* Landlock convenience access masks */
uint64_t ula_ll_ro_mask(void);
uint64_t ula_ll_ro_dev_mask(void); /* a device: read, and ioctl() */
uint64_t ula_ll_rw_mask(void);
uint64_t ula_ll_exec_ro_mask(void);

/* 2. Shared input/path/security validators */
int  ula_has_path_traversal(const char *path);
int  ula_has_shell_metachars(const char *s);
int  ula_validate_bdf(const char *s);
int  ula_validate_iface(const char *s);
int  ula_validate_pkg_name(const char *s);
int  ula_validate_unit_name(const char *s);
int  ula_validate_secret_name(const char *s);
int  ula_is_protected_unit(const char *unit);
int  ula_is_protected_etc_path(const char *path);
void ula_scrub_kptr_line(const char *in, char *out, size_t out_sz);

/* 3. Human-kinematics pointer trajectory generator (Cubic Bezier/WindMouse + Fitts + Min-Jerk) */
size_t ula_generate_human_curve(
    int x0, int y0, int x1, int y1, int target_w, uint32_t seed,
    struct ula_curve_point *pts, size_t max_pts,
    int *total_ms_out, double *max_perp_dev_out);

/* Pick randomized human landing point inside inner 60% of bounding box */
void ula_pick_inner_target(int bx, int by, int bw, int bh, uint32_t seed, int *ox, int *oy);

#endif /* ULA_SANDBOX_H */
