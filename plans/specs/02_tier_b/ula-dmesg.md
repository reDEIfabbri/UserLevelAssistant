# Binary Specification: `ula-dmesg` (Kernel Ring Buffer Reader)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-dmesg` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads kernel ring-buffer diagnostics (`syslog(2)` / `/dev/kmsg`) for missing firmware, PCIe link faults, driver panics, and USB enumeration errors even when `kernel.dmesg_restrict = 1`—without granting `UID 0` or `adm` group membership.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_syslog=ep` (`CAP_SYSLOG` only; drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)`, clears ambient/bounding cap sets except `CAP_SYSLOG`.
- **Landlock LSM**: Read-only access limited strictly to `/dev/kmsg` (if opened) and `/etc/localtime` (for timestamps); all other VFS paths denied.
- **`seccomp-bpf` Policy**: Permits `syslog(2)` **only** for read actions (`SYSLOG_ACTION_READ_ALL = 3`, `SYSLOG_ACTION_SIZE_BUFFER = 10`); **kills** process on `SYSLOG_ACTION_CLEAR (5)`, `SYSLOG_ACTION_READ_CLEAR (4)`, or console-level actions (`6..8`), and blocks `execve` and all network socket syscalls.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-dmesg [--level err,warn,notice,info] [--facility kern,daemon] [--since "<iso|rel>"] [--tail <1..500>] [--follow --timeout <1..30>]
```

- Rejects `--clear` (`-C`), `--read-clear` (`-c`), `--console-off` (`-D`), `--console-on` (`-E`), `--console-level` (`-n`), and `--raw` kernel address flags.

## 5. Hardcoded Safety Denylists & Boundaries

- **Anti-Tamper**: Cannot clear or suppress kernel ring buffer audit history.
- **Pointer & DLP Scrubbing**: Automatically masks hexadecimal kernel pointer addresses (`0xffff...` / `%pK`) and streams output through `ulad` Layer 3 DLP Scrubber.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: Compact `[+<secs>] <level>: <msg>` lines (auto-sliced by `ulad` if `> 30` lines into `step-N.log`).
- **Exit Codes**: `0` OK, `1` ring buffer read failure, `2` invalid flags, `3` blocked clear/console argument or `seccomp` policy violation, `4` missing `cap_syslog`.
- Diagnostic read-only tool; never modifies `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-dmesg` (`cap_syslog=ep` + `seccomp-bpf`) |
| **FreeBSD / OpenBSD** | `doas` rule `permit nopass ula as root cmd /sbin/dmesg args` (empty `args`: no arguments allowed, so no `-c`) or a Capsicum wrapper |
| **macOS** | As `ula`, no privilege: `log show --predicate 'sender == "kernel"' --last 1h` |
| **Windows** | As `ula`, no privilege: Event Log reader scoped to the `System` channel's kernel/driver providers (`Kernel-PnP`, `WHEA`) |

## 8. Verification & Security Test Cases

1. **Restricted Ring Buffer Test**: Set `sysctl kernel.dmesg_restrict=1`; verify `dmesg` fails as `UID ula` while `ula-dmesg --level=err,warn` succeeds with exit `0`.
2. **Clear-Attempt Block Test**: Run `ula-dmesg -C` and `ula-dmesg -c`; confirm immediate exit `3` and untouched kernel ring buffer.
3. **Pointer Scrubbing Test**: Verify raw `0xffff...` pointer addresses in oops lines are masked as `[kptr]`.
