# Binary Specification: `ula-fs-diag` (Filesystem Superblock, UUID, RAID & LVM Metadata Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fs-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads partition UUIDs/labels (`blkid`-style probing), ext4/XFS/Btrfs superblock health and mount-error counters, MD-RAID array sync states, and LVM PV/VG/LV headers without granting `UID ula` the `disk` group or allowing raw user data reads.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=ep`, enough to open a `root:disk 0660` node (checked in the VM, Linux 6.12). It is effective only for that one `open()`; `--raid` and `--lvm` drop it at once and read `/sys`.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only rule for `/sys` and a **single-file rule for the one validated block node**. Never a rule for `/dev` as a whole: with `CAP_DAC_READ_SEARCH` that would make `/dev/input/event*` (keystrokes), `/dev/tty*` and `/dev/snd/*` readable.
- **Device check**: `O_NOFOLLOW`, block device, and its number must equal `/sys/class/block/<name>/dev`, so a misnamed node cannot select another device. The only link followed is `/dev/mapper/NAME` to `../dm-N`.
- **Reader and decoder are separate processes**, both without capabilities:
  - The **reader child** has the open device. Its seccomp filter allows `pread64` on that fd with `offset + count <= 1 MiB` (64-bit compare), `write` to its pipe and `exit_group`; anything else kills it. The 1 MiB cap is therefore kernel-enforced, not just a code convention.
  - The **parent** closes the device and restricts itself to `/sys` before it decodes the headers, which whoever wrote the disk controls.
- **`seccomp-bpf` Policy (both)**: no `execve`, network sockets, `ptrace` or administrative system calls.
- **Timeout**: 30 s in total.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-fs-diag --probe <block-dev>
ula-fs-diag --superblock <block-dev>
ula-fs-diag --raid
ula-fs-diag --lvm
```

- `<block-dev>` is `/dev/` followed by `sdXN`, `vdXN`, `hdXN`, `nvmeNnM[pK]`, `mmcblkN[pK]`, `loopN[pK]`, `mdN[pK]`, `dm-N` or `mapper/NAME` (letters, digits, `._+-`, no leading dot). Whole disks are accepted and reported as a partition table.
- `--probe` prints type, UUID, label and size; `--superblock` adds the recorded state, errors and checksum result.

## 5. Hardcoded Safety Denylists & Boundaries

- **Header-Only Offset Cap (`<= 1 MiB`)**: Emits decoded fields only, never raw bytes, and never reads files or directories inside the file system. Labels, names and paths are text chosen by whoever wrote the disk; they are reduced to letters, digits and `._-+/:` before they can reach the prompt.
- MD superblocks v0.90/v1.0 sit at the end of the device and are not found on a member; active arrays are reported by `--raid`.
- **Zero Partition/Filesystem Writes**: Never repairs, resizes or formats. Options that suggest it, or another read offset, exit 3.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `FS_PROBE` / `FS_SUPER dev=/dev/sda2 type=ext4 uuid=a1b2... label=root size=20351MiB state=clean errors=0 last_mount=/`, `LVM_VG`, `LVM_LV`, `BTRFS_DEV`, `RAID`, `RAID_MEMBER`, `LVM_ACTIVE`, then `WARN ...` and `NOTE ...` lines.
- **State**: ext2/3/4 record errors and a clean flag; FAT and exFAT a dirty flag; XFS only "needs repair". Btrfs, NTFS and a healthy XFS record nothing: `state=not_recorded` is not a clean bill of health.
- **Mounted file systems**: error counters come from `/sys/fs/ext4` and `/sys/fs/btrfs`; stale header values (free space, clean flag, checksum) are left out.
- **Types**: ext2/3/4, XFS, Btrfs, F2FS, NILFS2, JFS, EROFS, SquashFS, ISO 9660, UDF, NTFS, exFAT, FAT, swap, LUKS, LVM, MD RAID, ZFS (pool name, ID and state) and BitLocker, including BitLocker To Go, which looks like FAT32 to tools that do not know it. The NTFS and exFAT label and the UDF label are not in the headers and are not shown.
- **Several signatures**: formatting does not always erase the previous format (a ZFS pool on a former ext4 disk keeps a valid ext4 superblock). An unmounted device then gets `type=ambiguous candidates=zfs_member,ext` and a `WARN` not to repair, mount or format it before the operator has decided. The signatures are in `helpers/common/ula_signatures.h`, shared with `ula-fsck`.
- **Exit Codes**: `0` recognized (also if damaged: see `state=` and `WARN`), `1` nothing recognized or a read error, `2` invalid device name or option, `3` blocked option or a node that is not the named device, `4` no such device, or missing capability.
- **`reproduce.sh`**: nothing; the helper changes nothing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-fs-diag` (`cap_dac_read_search=ep` for one `open()`, 1 MiB `pread64` filter in a capless reader) |
| **FreeBSD / OpenBSD** | `gpart show` / `zpool status` + `doas` rule pinned to the `ula-fs-diag` helper (`cmd /usr/local/libexec/ula/ula-fs-diag`), which validates the unmounted device and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `dumpfs -m` (superblock header summary only) |
| **macOS** | As `ula`, no privilege: `diskutil info` / `diskutil apfs list` |
| **Windows** | As `ula`, no privilege: `Get-Volume` / `Get-Partition` / `Get-PhysicalDisk` storage queries; properties that need administrator rights are left out |

## 8. Verification & Security Test Cases

1. **Reader Filter & Decoder Test** (`tests/c/fs_diag.c`, run by `tests/security_boundary_test.sh`): reads past 1 MiB, another fd, `read`, `write`, `lseek`, `open`, `ioctl` and `execve` kill the reader; synthetic, damaged and random headers are decoded without errors.
2. **Images**: build the harness with sanitizers; `--image FILE` must agree with `blkid -p`, `--mutate N FILE` must not crash. Checked 2026-12-30 with images of NTFS (512 and 4096 byte sectors), exFAT, F2FS, NILFS2, JFS, EROFS, SquashFS, ISO 9660, UDF, ZFS and 18 BitLocker images of the cryptsetup project; ZFS images came from zfs-fuse (pool version 23), not from OpenZFS.
3. **Real Devices (VM)**: ext4, XFS, Btrfs, LUKS, LVM and RAID on a spare disk, mounted and not; an ext4 error (`/sys/fs/ext4/<dev>/trigger_fs_error`) before and after `e2fsck`; a failed RAID member; a canary at 4 MiB that must never appear.
