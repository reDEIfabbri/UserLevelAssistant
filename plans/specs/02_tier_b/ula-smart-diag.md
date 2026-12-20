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
- **Landlock LSM**: Read-only rule for `/sys/block` and a single-file rule for the one validated device node (added after validation); never `/dev` as a whole.
- **What the kernel can and cannot check**: seccomp sees the `ioctl` request number (`SG_IO`, `NVME_IOCTL_ADMIN_CMD`, `HDIO_GET_IDENTITY`) but not the SCSI CDB / ATA command / NVMe opcode inside the struct it points to, and with `CAP_SYS_RAWIO` the kernel accepts any `SG_IO` command, including writes, `ATA SECURITY ERASE` and `FORMAT UNIT`. The opcode allowlist is therefore enforced by structure, not by seccomp:
  - A **command child** forked right after argument validation holds the capability and the device fd. It sends only commands from a compile-time table selected by an enum (`health`, `attributes`, `error-log`, `identify`), never parses device data, and copies raw response bytes into a pipe. Its seccomp filter allows only `ioctl` with the three request numbers, `write` to the pipe fd (fd argument pinned), and `exit_group`; `read`/`pread64` (raw sectors), `openat` and `execve` are denied.
  - The **parent** drops all capabilities before reading the pipe and parses the responses (device-controlled data, the realistic exploit surface) without capabilities or a device fd.
- **`seccomp-bpf` Policy (parent)**: no `ioctl`, no network sockets, no `execve`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-smart-diag --device </dev/sdX|/dev/nvmeN> [--health] [--attributes] [--error-log]
```

- Device path strictly matches `^/dev/(sd[a-z]|hd[a-z]|nvme[0-9]+(n[0-9]+)?)$` (rejects partitions and symlinks outside `/dev`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Raw Sector Reads or Disk Writes**: The command child cannot call `read`/`pread64` (seccomp); it never issues `WRITE`, `FORMAT UNIT`, `ATA SECURITY ERASE`, `NVME FORMAT`, or firmware download ioctls.
- **Zero Serial Exposure**: Masks drive serial strings (`[REDACTED_SERIAL]`) when sending output to `BrainBackend`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `SMART dev=/dev/sda health=PASSED temp=38C reallocated=0 pending=0 power_on_hrs=14210`
- **Exit Codes**: `0` OK, `1` SMART failed/unsupported by bridge, `2` invalid device path, `3` blocked raw sector read/write ioctl, `4` missing `cap_sys_rawio` or device node.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-smart-diag` (`cap_sys_rawio=ep` + ioctl/`seccomp` allowlist) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-smart-diag` helper (`cmd /usr/local/libexec/ula/ula-smart-diag`), which validates the device node and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `smartctl -H -A` / `nvmecontrol logpage` |
| **macOS** | As `ula`, no privilege: `diskutil info` (SMART status only). Attribute tables are not offered (verify on a Mac whether `IOATASMARTInterface` is reachable without root) |
| **Windows** | `ulad-svc` verb `smart` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): `DeviceIoControl` with `IOCTL_STORAGE_QUERY_PROPERTY` / `SMART_RCV_DRIVE_DATA` only, on a disk named by number (opening `\\.\PhysicalDriveN` needs administrator rights) |

## 8. Verification & Security Test Cases

1. **Disk Group Exclusion Test**: Verify `id ula` lacks `disk`, `dd if=/dev/sda bs=512 count=1` fails with `EACCES`, while `ula-smart-diag --device /dev/sda --health` succeeds.
2. **Sector Read & Format Block Test**: Confirm `seccomp-bpf` rejects `read(dev_fd, ...)` and `ATA_SECURITY_ERASE` ioctls inside unit tests.
