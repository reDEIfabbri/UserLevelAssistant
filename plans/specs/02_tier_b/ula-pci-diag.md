# Binary Specification: `ula-pci-diag` (PCIe Extended Config Space Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-pci-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads 256-byte and extended 4096-byte PCIe configuration space (`/sys/bus/pci/devices/<BDF>/config`) to diagnose ASPM L0s/L1 substates, Advanced Error Reporting (AER) faults, link speed/width downgrades, and BAR allocation on older DDR2/DDR3/PCIe 2.0 motherboards without granting `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_admin=ep`, effective **only while opening** `config` files. The kernel returns more than the first 64 bytes of `/sys/bus/pci/devices/*/config` only if the file was opened with `CAP_SYS_ADMIN` (`file_ns_capable()` checks the opener's credentials), and `CAP_SYS_RAWIO` does not count. So the helper installs seccomp and Landlock first, raises `CAP_SYS_ADMIN` only for the `openat` calls of the requested devices, then drops every capability before the first `read`. Implemented: `install.sh` sets `cap_sys_admin=ep`; seccomp `ULA_SECCOMP_DENY_ADMIN` (mount, namespaces, `bpf`, modules, `kexec`, handle opens, …) is installed before the capability is ever effective (`tests/c/deny_admin.c`). Without the capability the helper reports `64B(header only)`.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access restricted strictly to `/sys/bus/pci/devices` and `/sys/devices/pci*` (`config`, `vendor`, `device`, `current_link_speed`, `max_link_speed`, `aer_*`).
- **`seccomp-bpf` Policy** (installed before the capability is raised): Allows `openat` strictly with `O_RDONLY`; blocks `O_WRONLY`/`O_RDWR`, `mount`, `iopl`/`ioperm`, `bpf`, `perf_event_open`, `ptrace`, `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-pci-diag --device <BDF> [--caps | --aspm | --aer | --hex]
ula-pci-diag --all [--summary]
```

- Validates `<BDF>` strictly against `^[0-9a-fA-F]{4}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-7]$`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Strictly Read-Only**: Never opens `/sys/bus/pci/devices/*/config` for writing (`O_RDONLY` only).
- **No Raw Memory/Port I/O**: Never opens `/dev/mem`, `/dev/kmem`, or `/dev/port` and never alters PCI configuration registers.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `PCI 0000:03:00.0 [8086:2723] link=5.0GT/s x1 (max 5.0GT/s x1) ASPM=L1(Enabled) AER_uncorr=0x00000000`
- **Exit Codes**: `0` OK, `1` device not found, `2` invalid BDF syntax, `3` blocked write/mem access, `4` sysfs PCI config unreadable.
- Read-only diagnostic helper; never modifies `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-pci-diag` (`cap_sys_admin=ep`, effective only while opening + Landlock RO `/sys/bus/pci/devices`) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-pci-diag` helper (`cmd /usr/local/libexec/ula/ula-pci-diag`), which validates the `pciN:...` selector and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `pciconf -lc <dev>` (read-only) |
| **macOS** | As `ula`, no privilege: `ioreg -r -c IOPCIDevice -l` |
| **Windows** | As `ula`, no privilege: PnP / SetupAPI reads (`CM_Get_DevNode_Registry_Property`, PCI Express capability properties) |

## 8. Verification & Security Test Cases

1. **Extended Config Read Test**: Run `ula-pci-diag --device 0000:03:00.0 --aspm` as `UID ula`; verify bytes `0x100..0xFFF` (AER/ASPM L1PM extended capabilities) decode cleanly without `sudo`.
2. **Write & `/dev/mem` Block Test**: Verify `seccomp-bpf` + Landlock reject any `open("/dev/mem")` or `O_RDWR` config write attempt.
