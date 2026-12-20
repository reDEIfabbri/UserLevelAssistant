# Binary Specification: `ula-crash-irq-diag` (Kernel Crash, ECC Memory & IRQ Storm Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-crash-irq-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Inspects previous-boot kernel panic/oops/MCE logs in `pstore` (`0700 root:root`), DIMM hardware ECC correctable/uncorrectable error counters (`edac`), and per-CPU IRQ / MSI-X interrupt storm states without granting `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only opens **strictly** under `/sys/fs/pstore`, `/var/lib/systemd/pstore`, `/sys/devices/system/edac`, `/sys/kernel/irq`, and `/proc/interrupts`. Even with `CAP_DAC_READ_SEARCH`, Landlock blocks `/etc/shadow`, `/etc/ula/secrets.vault`, and `/home/*`.
- **`seccomp-bpf` Policy**: Read-only file syscalls (`openat` with `O_RDONLY` only); blocks writes, `unlink`/`unlinkat` (cannot wipe pstore dumps), `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-crash-irq-diag --pstore [--latest | --id <entry>]
ula-crash-irq-diag --edac
ula-crash-irq-diag --irq [<irq-num> | --storms]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **No Crash Deletion**: Never deletes or unlinks `/sys/fs/pstore/*` entries.
- **No Arbitrary Path Access**: Landlock prevents opening any file outside the 5 diagnostic kernel/pstore trees.
- **Pointer Masking**: Masks `%pK`/kernel stack pointers and passes stdout through Layer 3 DLP.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: Structured sections (`[PSTORE]`, `[EDAC_MC0] ce=0 ue=0`, `[IRQ_STORMS] irq=19 rate=48210/s drv=ehci_hcd`).
- **Exit Codes**: `0` OK, `1` read error, `2` invalid argument, `3` blocked path/write attempt, `4` pstore/edac sysfs not enabled in kernel.
- Read-only diagnostic tool; never writes `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-crash-irq-diag` (`cap_dac_read_search=ep` + Landlock) |
| **FreeBSD / OpenBSD** | Read-only `/var/crash/info.*`, `vmstat -i`, `devinfo -r` |
| **macOS** | As `ula`, no privilege: `ioreg` interrupt summary. Panic reports (`/Library/Logs/DiagnosticReports`, not readable by every user): Broker verb `crash-list` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): headers of `*.panic` files only (time, panic string first line, kext list), never the full report |
| **Windows** | As `ula`, no privilege: `Kernel-Power` / `WHEA-Logger` events from the `System` channel (readable by local users). Minidumps (`C:\Windows\Minidump`, administrators only): `ulad-svc` verb `minidump-headers` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): bug-check code, parameters and faulting module from the dump header; never memory contents |

## 8. Verification & Security Test Cases

1. **Landlock Shadow Block Test**: Even carrying `cap_dac_read_search=ep`, attempt inside unit test to open `/etc/shadow` or `/etc/ula/secrets.vault` after Landlock lock-in; verify kernel returns `EACCES`.
2. **IRQ Storm Detection Test**: Run `--irq --storms` and verify accurate delta rates per CPU across a 500 ms sampling window.
3. **Unlink Prevention Test**: Verify `seccomp-bpf` rejects `unlinkat` on `/sys/fs/pstore/*`.
