# Binary Specification: `ula-smart-diag` (Read-Only SMART / NVMe Disk Health Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-smart-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Queries drive SMART overall health, temperature, reallocated/pending sector counts, and NVMe error logs (`SMART_READ_VALUES`, `SG_IO` ATA PASS-THROUGH SMART, `NVME_IOCTL_ADMIN_CMD` Get Log Page / Identify) without adding `UID ula` to the `disk` group.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_rawio=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only opens strictly on `/dev/sd[a-z]`, `/dev/nvme[0-9]`, `/dev/nvme[0-9]n[0-9]`, and `/sys/block`.
- **`seccomp-bpf` Policy**: Permits `openat` with `O_RDONLY` only; restricts `ioctl(2)` strictly to whitelisted read-only SMART/NVMe/ATA-Identify opcodes; **blocks** `pread`/`read` on block device fds (prevents reading raw disk sectors), blocks `write`/`pwrite`, `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-smart-diag --device </dev/sdX|/dev/nvmeN> [--health] [--attributes] [--error-log]
```

- Device path strictly matches `^/dev/(sd[a-z]|hd[a-z]|nvme[0-9]+(n[0-9]+)?)$` (rejects partitions and symlinks outside `/dev`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Raw Sector Reads or Disk Writes**: Never calls `pread`/`read` on block sectors, never issues `WRITE`, `FORMAT UNIT`, `ATA SECURITY ERASE`, `NVME FORMAT`, or firmware download ioctls.
- **Zero Serial Exposure**: Masks drive serial strings (`[REDACTED_SERIAL]`) when sending output to `BrainBackend`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `SMART dev=/dev/sda health=PASSED temp=38C reallocated=0 pending=0 power_on_hrs=14210`
- **Exit Codes**: `0` OK, `1` SMART failed/unsupported by bridge, `2` invalid device path, `3` blocked raw sector read/write ioctl, `4` missing `cap_sys_rawio` or device node.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-smart-diag` (`cap_sys_rawio=ep` + ioctl/`seccomp` allowlist) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-smart-diag` helper (`cmd /usr/local/libexec/ula/ula-smart-diag`), which validates the device node and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `smartctl -H -A` / `nvmecontrol logpage` |
| **macOS** | Unprivileged `diskutil info` / `IOATASMARTInterface` read-only status |
| **Windows** | `DeviceIoControl(IOCTL_STORAGE_QUERY_PROPERTY / SMART_RCV_DRIVE_DATA)` read-only |

## 8. Verification & Security Test Cases

1. **Disk Group Exclusion Test**: Verify `id ula` lacks `disk`, `dd if=/dev/sda bs=512 count=1` fails with `EACCES`, while `ula-smart-diag --device /dev/sda --health` succeeds.
2. **Sector Read & Format Block Test**: Confirm `seccomp-bpf` rejects `read(dev_fd, ...)` and `ATA_SECURITY_ERASE` ioctls inside unit tests.
