# Binary Specification: `ula-hw-probe` (Unprivileged Hardware & Kernel Advisor)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-hw-probe` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Aggregates unprivileged hardware, bus, ISA, and kernel build configuration facts (`lspci -nnk`, `lsusb`, `lsmod`, `modinfo`, `/proc/cpuinfo`, `/boot/config-$(uname -r)`, `/proc/config.gz`) and advises the **ideal kernel branch** (mainline vs. `linux-lts` vs. legacy `6.1`/`5.15`/`4.19`) for older or odd hardware—powering both `ulad`'s `hw_static.kv` cache and on-demand diagnostics.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula` (Tier A membership in `rfkill` only; everything it reads under `/sys` and `/proc` is world-readable).
- **Startup Hardening**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only access strictly to `/proc`, `/sys`, `/boot`, `/lib/modules`, `/etc/os-release`, and `/dev/rfkill`; blocks `/home/*`, `/etc/ula/*`, `/etc/shadow*`.
- **`seccomp-bpf` Policy**: Blocks all network socket creation (`AF_INET`/`AF_INET6`) and blocks write syscalls (`openat` write flags).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-hw-probe [--summary | --kv | --pci | --usb | --kernel-advisor] [--json]
```

- `--kv`: Emits the ~80-token compact `hw_static.kv` format used by `ulad`'s prompt prefix.
- `--kernel-advisor`: Inspects CPU ISA (`SSE2`/`SSE4.2`/`AVX`/`PAE`, 32-bit vs 64-bit), GPU vendor/generation, Wi-Fi/NIC PCI IDs, and installed/available kernels to detect dropped legacy driver support or DKMS build issues.

## 5. Hardcoded Safety Denylists & Boundaries

- **Strictly Read-Only**: Never modifies sysfs, bootloader files, or kernel modules.
- **Serial/UUID Privacy**: Masks unique hardware serials/MAC suffixes when emitting `--kv` so host fingerprints aren't leaked to cloud LLMs unnecessarily.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **`--kv` Output Example**:
  `ARCH=x86_64 CPU="Intel i5-3570 (IvyBridge,DDR3,SSE4.2,AVX)" RAM=7920MB BOOT=BIOS PCI=[8086:2723(Net:AX200,drv=none)] USB=[8086:0029(BT,drv=btusb)]`
- **Exit Codes**: `0` OK, `1` partial probe warning, `2` invalid flag, `3` policy violation, `4` `/proc` or `/sys` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Unprivileged Hardware & Kernel/OS Probe Sources |
| :--- | :--- |
| **Linux** | `/sys/bus/{pci,usb}`, `/proc/cpuinfo`, `/boot/config-*`, `lsmod`, `modinfo`, `rfkill` |
| **FreeBSD / OpenBSD** | `pciconf -lv`, `usbconfig`, `sysctl hw.*`, `kldstat`, `uname -a` |
| **macOS** | `system_profiler`, `ioreg -l`, `sysctl machdep.cpu.*`, `kextstat` |
| **Windows** | Read-only WMI/CIM (`Win32_PnPEntity`, `Win32_Processor`, `Win32_OperatingSystem`), `driverquery` |

## 8. Verification & Security Test Cases

1. **Zero-Root & Unprivileged Isolation Test**: Execute `ula-hw-probe --kv --kernel-advisor` as `UID ula`; confirm exit `0` and accurate detection of unbound `drv=none` PCI devices.
2. **DLP / Home-Block Test**: Verify `strace` shows zero opens outside `/proc`, `/sys`, `/boot`, `/lib/modules`, and `/etc/os-release`.
