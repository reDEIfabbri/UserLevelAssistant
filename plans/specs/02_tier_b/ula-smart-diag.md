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

- **Capabilities**: `cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep`. The first version of this spec had only `cap_sys_rawio`, which cannot work (measured 2026-12-28 on Linux 6.12, emulated SATA and NVMe disks):

  | Step | Needs | Without it |
  | :--- | :--- | :--- |
  | Open the node (`root:disk 0660`, NVMe controller `root:root 0600`) | `cap_dac_read_search` | `EACCES` |
  | `SG_IO` with ATA PASS-THROUGH | `cap_sys_rawio` | `EPERM` |
  | `NVME_IOCTL_ADMIN_CMD` Get Log Page | `cap_sys_admin` | `EACCES` (only Identify is open to others) |

  No capability is effective except in the step that needs it. `cap_dac_read_search` is effective for the one `open()` only, under Landlock; the command child then keeps exactly one capability (`cap_sys_rawio` for SATA, `cap_sys_admin` for NVMe); the parent drops all.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only rule for `/sys` and a single-file rule (read, ioctl) for the one validated device node; never `/dev` as a whole.
- **Device check**: `O_NOFOLLOW`, block or character device, and its number must equal `/sys/block/<name>/dev` (or `/sys/class/nvme/<name>/dev`), so a misnamed node cannot select another device.
- **What the kernel can and cannot check**: seccomp sees the `ioctl` request number but not the ATA command / NVMe opcode inside the struct it points to, and these capabilities would also permit writes, `ATA SECURITY ERASE` and `NVMe Format`. The opcode allowlist is therefore enforced by structure, not by seccomp:
  - A **command child** forked right after the device was opened sends only commands built from an enum: ATA `IDENTIFY DEVICE`, `SMART RETURN STATUS / READ DATA / READ THRESHOLDS / READ LOG 01h`; NVMe `Identify Controller`, `Get Log Page 01h / 02h`. It copies raw answers into a pipe and does not decode them; the one exception is a single byte (NVMe error log size), clamped to 1–8. Its seccomp filter allows only that disk type's one `ioctl` request on the device fd, `write` to the pipe fd, and `exit_group`; anything else kills it.
  - The **parent** drops all capabilities and closes the device fd before it reads the pipe and decodes the answers (device-controlled data, the realistic exploit surface).
- **`seccomp-bpf` Policy (parent)**: allowlist for reading the pipe, printing and exiting; no `open`, `ioctl`, sockets or `execve`.
- **Timeouts**: 10 s per command, 50 s in total.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-smart-diag --device </dev/sdX|/dev/nvmeN|/dev/nvmeNnM> [--health] [--attributes] [--error-log]
```

- Device path strictly matches `^/dev/(sd[a-z]{1,2}|hd[a-z]|nvme[0-9]{1,4}(n[0-9]{1,4})?)$` (whole disks; no partitions, virtio, MMC, `dm-*` or `sg*`). Names come from `ula-fs ls /sys/block`.
- Without a report option, `--health` is used.

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Raw Sector Reads or Disk Writes**: The command child cannot call `read`/`pread64` (seccomp) and has no code that builds a write, format, erase, self-test or firmware command. Options that suggest one (`--test`, `--erase`, `--format`, `--set`, ...) exit 3.
- **Zero Serial Exposure**: The serial number is never copied out of the answer. The model name, text chosen by the device, is reduced to letters, digits and `._-/+` before it can reach the prompt.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `SMART dev=/dev/sda model=Example_SSD health=PASSED temp=38C reallocated=0 pending=0 power_on_hrs=14210`, then `WARN ...`, `ATTR ...`, `ERRLOG total=N` and `ERR ...` lines.
- **Health**: the disk's own verdict; also `FAILED` if a pre-failure attribute is at or below its threshold, or for any NVMe critical warning. Tables with a wrong checksum are ignored.
- **Exit Codes**: `0` health passed, `1` failing, unknown, or SMART not available (SAS disk, USB bridge or RAID controller without ATA pass-through), `2` invalid device path or option, `3` blocked option or a node that is not the named disk, `4` no such disk, missing capability, or no answer.
- **`reproduce.sh`**: nothing; the helper changes nothing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-smart-diag` (`cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep`, split into command child and decoder) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-smart-diag` helper (`cmd /usr/local/libexec/ula/ula-smart-diag`), which validates the device node and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `smartctl -H -A` / `nvmecontrol logpage` |
| **macOS** | As `ula`, no privilege: `diskutil info` (SMART status only). Attribute tables are not offered (verify on a Mac whether `IOATASMARTInterface` is reachable without root) |
| **Windows** | `ulad-svc` verb `smart` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): `DeviceIoControl` with `IOCTL_STORAGE_QUERY_PROPERTY` / `SMART_RCV_DRIVE_DATA` only, on a disk named by number (opening `\\.\PhysicalDriveN` needs administrator rights) |

## 8. Verification & Security Test Cases

1. **Disk Group Exclusion Test**: Verify `id ula` lacks `disk`, `dd if=/dev/sda bs=512 count=1` fails with `EACCES`, while `ula-smart-diag --device /dev/sda --health` succeeds.
2. **Child Filter & Decoder Test** (`tests/c/smart_diag.c`, run by `tests/security_boundary_test.sh`): `read`, `pread64`, `open`, `execve`, another `ioctl` request or fd kills the command child; healthy, failing, corrupt and random answers are decoded correctly.
3. **Emulated Disks**: QEMU's SATA and NVMe disks answer SMART; compare with `smartctl`. A failing NVMe disk: set the QEMU property `smart_critical_warning`.
