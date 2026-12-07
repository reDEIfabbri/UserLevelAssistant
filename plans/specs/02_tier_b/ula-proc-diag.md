# Binary Specification: `ula-proc-diag` (Process Locks, `D`-State Stack & PSI Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-proc-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Identifies which PID holds a blocking file lock (e.g., `/var/lib/dpkg/lock-frontend`, `/var/lib/pacman/db.lck`, `/dev/snd/*`), inspects kernel wait-channels/stacks (`/proc/<pid>/wchan`, `/proc/<pid>/stack`) for tasks wedged in uninterruptible `D` state, and reads cgroupv2 Pressure Stall Information (`PSI`).

## 3. Privilege & Kernel Self-Confinement Contract

- **Capabilities**: `cap_dac_read_search=ep,cap_sys_ptrace=ep` (required strictly to traverse `/proc/<pid>/fd/*` symlinks and read `/proc/<pid>/stack` across UIDs; drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)`.
- **Landlock LSM**: Permits read-only access **strictly** to `/proc` (filtering paths in-binary to `wchan`, `stack`, `stat`, `comm`, `cgroup`, `oom_score`, `fd/` `readlink`, and `/proc/pressure/*`) plus whitelisted lock-target directories (`/var/lib/dpkg/`, `/var/lib/pacman/`, `/var/lock/`, `/run/lock/`, `/dev/snd/`, `/dev/dri/`).
- **`seccomp-bpf` Policy**: Explicitly **blocks** `SYS_ptrace`, `SYS_process_vm_readv`, `SYS_process_vm_writev`, `SYS_kill`/`tgkill`, `execve`, and all network sockets—making memory/process attachment impossible despite `CAP_SYS_PTRACE`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-proc-diag --locks <whitelisted-path>
ula-proc-diag --stack <pid>
ula-proc-diag --psi [<cgroup-path>]
```

- `--locks` validates `<path>` against the whitelisted lock-file/device prefixes and rejects `/etc/*`, `/home/*`, or `/var/lib/ula-net/*`.

## 5. Hardcoded Safety Denylists & Boundaries

- **No Process Memory / Env Inspection**: Explicitly refuses opening `/proc/<pid>/mem`, `/proc/<pid>/environ`, `/proc/<pid>/maps`, `/proc/<pid>/auxv`, `/proc/<pid>/cmdline` (for `ulad`/human processes), and `/proc/<pid>/fd/*` targets (only calls `readlink()` on `fd` entries to match target inode/path).
- **No `ptrace()` Attachment**: `seccomp-bpf` terminates the process if `ptrace(2)` is invoked.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `LOCK path=/var/lib/dpkg/lock-frontend pid=1842 comm=unattended-upgr mode=W`
  - `STACK pid=412 state=D wchan=iwl_pcie_enqueue_hcmd stack=[...]`
- **Exit Codes**: `0` OK, `1` PID/lock not found, `2` invalid arguments, `3` non-whitelisted path or blocked `/proc` file, `4` `/proc` PSI/stack unsupported.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-proc-diag` (`CAP_DAC_READ_SEARCH` + `CAP_SYS_PTRACE` with `SYS_ptrace` blocked) |
| **FreeBSD / OpenBSD** | `fstat <whitelisted-lock>` + `procstat -k <pid>` (narrow `doas` or Capsicum wrapper) |
| **macOS** | Narrow XPC helper running `lsof <whitelisted-path>` / `spindump` kernel-stack summary |
| **Windows** | Restart Manager API (`RmGetList` on locked files/devices without `PROCESS_VM_READ`) |

## 8. Verification & Security Test Cases

1. **`ulad` Memory Protection Test**: Attempt to inspect `$(pidof ulad)` or access `/proc/$(pidof ulad)/environ`; verify hard block (exit `3`) and zero credential/env exposure.
2. **`ptrace` Block Test**: Verify `seccomp-bpf` kills any attempted `ptrace(PTRACE_ATTACH, ...)` call inside `ula-proc-diag`.
3. **Lock Owner Resolution Test**: Hold an `flock` on `/var/lock/ula-test.lock` from another UID and confirm `ula-proc-diag --locks /var/lock/ula-test.lock` returns the exact PID and `comm`.
