# Binary Specification: `ula-crash-irq-diag` (Kernel Crash, ECC Memory & IRQ Storm Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-crash-irq-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Status** | Implemented (2026-12-29) |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Inspects previous-boot kernel panic/oops/MCE logs in `pstore` (`0700 root:root`), DIMM hardware ECC correctable/uncorrectable error counters (`edac`), and per-CPU IRQ / MSI-X interrupt storm states without granting `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=p` (permitted, not effective). Measured on Debian 13: `/sys/fs/pstore` is `0750 root` and the records that `systemd-pstore` moves to `/var/lib/systemd/pstore` are `0600 root`. Only `--pstore` raises it, after Landlock and seccomp are active, copies the records into memory, and drops it for good before parsing.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: read-only. `--pstore`: `/sys/fs/pstore`, `/var/lib/systemd/pstore`, `/sys/module/pstore/parameters`. `--edac` and `--irq` (no capability): `/sys/devices/system/edac/mc`, `/proc/interrupts`, `/proc/irq`.
- **`seccomp-bpf` Policy**: `ula_sandbox_files_read_only()` (`openat` for reading only; no `unlink`, `rename`, `truncate`), no `execve`, sockets, `ptrace` or administration calls.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-crash-irq-diag --pstore [--latest | --id <entry>]
ula-crash-irq-diag --edac
ula-crash-irq-diag --irq [<irq-num> | --storms]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **No Crash Deletion**: Never deletes or unlinks `/sys/fs/pstore/*` entries.
- **No Arbitrary Path Access**: Landlock prevents opening any file outside the 5 diagnostic kernel/pstore trees.
- **Left out**: register dumps, code bytes, the kernel command line, guessed stack frames; kernel addresses become `[addr]` (offsets near zero stay: they show a NULL pointer access). Stdout passes through Layer 3 DLP.
- `<entry>` is the name of a record (`[A-Za-z0-9._-]`, at most three path parts), never a path outside.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `CRASH id=dmesg-ramoops-1 saved=2026-12-29T13:41Z size=77115 cause="BUG: kernel NULL pointer dereference, address: 0x8"`; `--latest` continues with the log from shortly before the cause (60 lines), `--id` with its end (150 lines). `CRASH none` comes with a note if the kernel has no pstore backend.
  - `MCE exceptions=0`, `EDAC_mc0 controller= size_mb= ce= ue= counted_for=`, `EDAC_DIMM mc0/dimm0 label= location= ... ce= ue=`
  - `IRQ 19 drv="ehci_hcd:usb1" chip=IO-APIC total= rate=48210/s busiest_cpu=1(100%) (STORM)`; measured over 500 ms, a storm is 10,000 per second or 1000 unhandled interrupts
- **Exit Codes**: `0` OK (also with no crash), `1` no such record or interrupt, `2` invalid argument, `3` not a record name, `4` records not readable, or no EDAC counters.
- Read-only diagnostic tool; never writes `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-crash-irq-diag` (`cap_dac_read_search=p` + Landlock) |
| **FreeBSD / OpenBSD** | Read-only `/var/crash/info.*`, `vmstat -i`, `devinfo -r` |
| **macOS** | As `ula`, no privilege: `ioreg` interrupt summary. Panic reports (`/Library/Logs/DiagnosticReports`, not readable by every user): Broker verb `crash-list` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): headers of `*.panic` files only (time, panic string first line, kext list), never the full report |
| **Windows** | As `ula`, no privilege: `Kernel-Power` / `WHEA-Logger` events from the `System` channel (readable by local users). Minidumps (`C:\Windows\Minidump`, administrators only): `ulad-svc` verb `minidump-headers` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): bug-check code, parameters and faulting module from the dump header; never memory contents |

## 8. Verification & Security Test Cases

1. `tests/c/crash_irq_diag.c`: made-up crash log, interrupt and EDAC data; no address, register or command line in the output; 3000 damaged logs; writing and deleting blocked.
2. `tests/milestone1_helpers_test.sh`: paths instead of record names are refused (exit `3`).
3. In the VM, with `ramoops` on reserved memory (`memmap=1M$0x17ff00000`): a `sysrq` panic and a NULL pointer access in a test module; cause, function and module were named.
