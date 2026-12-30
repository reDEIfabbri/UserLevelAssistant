# Binary Specification: `ula-fsck` (File System Check & Repair with Stock Tools)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fsck` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`)* |
| **Network Egress Policy** | None (socket creation denied) |
| **Tools** | `e2fsck` (e2fsprogs), `xfs_repair` (xfsprogs), `fsck.fat` (dosfstools), `btrfs` (btrfs-progs, check only) |
| **Status** | Implemented (2026-12-29) |

## 2. Purpose & Single Responsibility

Checks an unmounted ext2/3/4, XFS, FAT or Btrfs file system, and repairs ext, XFS and FAT. The repair logic stays in the distribution's tool. The helper picks the command, confines the tool and shortens its output. It is the first helper of this kind; others share `helpers/common/ula_tool.c`.

## 3. CLI

```bash
ula-fsck check <block-dev>
ula-fsck repair --uuid <uuid> [--dry-run] <block-dev>
```

| Command | ext | XFS | FAT | Btrfs |
| :--- | :--- | :--- | :--- | :--- |
| `check` | `e2fsck -fn` | `xfs_repair -n` | `fsck.fat -n` | `btrfs check --readonly` |
| `repair` | `e2fsck -fy -z <undo file>` | `xfs_repair` | `fsck.fat -a -w` | refused: its manual lists repair as dangerous |

`xfs_repair -L` (discard the log) is never used. No option from the AI reaches a tool.

| Exit | Meaning |
| :--- | :--- |
| `0` | `check` finished (`state=clean`, `errors`, `log_not_replayed` or `main_superblock_lost`); `repair`: a second check found it clean |
| `1` | Mounted or in use, no known file system, no room for the undo data, the tool failed, timeout, or not clean after the repair |
| `2` | Usage, or not a block device |
| `3` | Wrong UUID, RAID member, LUKS, LVM, ZFS or BitLocker, signatures of several formats, external journal, failing disk, Btrfs repair |
| `4` | No such device, or `TOOL_MISSING ... package=<name>`: the AI then follows the missing-tool rule ([ula-pkg-install §4.1](ula-pkg-install.md)) |

A tool that could not do its work is reported as `FSCK_FAILED`, never as a damaged file system.

## 4. Security Model

- **Confinement** (`ula_tool.c`, survives `exec`): UID 0 with no capability and an empty bounding set, `no_new_privs`, no sockets, no `ptrace`, mounts or modules, fixed environment. Landlock allows the system's programs and libraries, the one device, and for an ext repair the undo directory. Other disks, `/etc` and home directories are out of reach, so a bug in a tool that parses a hostile file system stays contained.
- **Keeper process**: `xfs_repair` must flush the device with `ioctl(BLKFLSBUF)`, which needs `CAP_SYS_ADMIN` (measured in the VM: without it the repair fails). The tool does not get it. Its seccomp filter hands that one ioctl to a small parent process, which holds only this capability, flushes the device it has open itself, and uses nothing the tool passed.
- **The right device**: `repair` needs the UUID that `check` printed. If another disk took over the device name after the approval, the UUID differs and nothing happens.
- **Not in use**: `O_EXCL` on the block device fails if it is mounted in any namespace, is swap, or belongs to RAID, LVM or dm-crypt. RAID members with the superblock at the end (0.90, 1.0) look like the file system itself and are recognised even when the array is stopped.
- **The right format**: a leftover superblock of an earlier format can look valid, and a BitLocker To Go drive looks like FAT32. `check` and `repair` both refuse (exit 3) if the first 256 KiB carry the signature of LUKS, LVM, ZFS or BitLocker, or of more than one format (`helpers/common/ula_signatures.h`). The operator decides which one is right.
- **Failing disks**: `ula-smart-diag --health` is asked about every disk below the device. `FAILED` refuses the repair and adds a warning to `check`. `unknown` (USB bridges, virtual disks) is shown, not refused.
- **Approval**: `repair` asks under every `approval_policy`. `ulad` runs `repair --dry-run` first and shows the plan; if that fails, the operator is not asked. `check` changes nothing and never asks.

## 5. Undo

Saved in `/var/lib/ula-fsck` (`0700 root`) before the repair writes:

| File system | Saved | Space required |
| :--- | :--- | :--- |
| ext | e2fsck undo file: every block the repair overwrites (`e2undo <file> <dev>`) | 256 MiB + 0.1 % of the device |
| XFS, FAT up to 2 GiB | Full copy of the device (sparse) | Device size + 256 MiB |
| XFS, FAT above 2 GiB | Nothing: the plan says `UNDO none` | - |

Undo is an operator action; the output has the command. An undo is not a backup.

**Cleanup**: a repair first deletes saved files that are more than 30 days old; by then the file system has been in use and an undo would destroy it. The plan that the operator approves announces it (`CLEANUP`). `check` and `--dry-run` delete nothing. Files dated before September 2026 stay, because the clock was wrong when they were made.

## 5a. Lost ext superblock

If the first 256 KiB carry no known signature, boot sector or partition table, `check` looks for a backup superblock in block groups 1, 3, 5, 7 and 9 for block sizes of 1, 2 and 4 KiB (the default layout). A copy can also be left over from an earlier format below data without a signature, such as plain dm-crypt. So it counts only if its own fields fit its place and the device, and the root directory is where its group descriptors say, with its `.` and `..` entries. (The inode's type alone is not enough: one in 16 random blocks looks like a directory.) Otherwise the device stays `type=unknown`.

`check` then reports `state=main_superblock_lost` with a `WARN`, which is also in the plan that the operator approves. The repair runs `e2fsck -b <block> -B <size>`, writes the main superblock back, and is verified without the backup copy. The undo file restores every byte.

## 6. Time limits

The helper answers within 14 minutes (`ulad` waits 15). A check is stopped then. A repair is **never killed** by the helper, by a timeout or by an `ulad` restart: it goes on in its own session (`REPAIR_RUNNING`), and holds a `flock` on the device, so a later run reports `FSCK_BUSY` until it ends. Stopping `ula-tierc-broker` itself still ends it, because systemd stops the whole service.

## 7. Limits

- The root file system of the running system needs a rescue system.
- Backup superblocks are not found with a non-default number of blocks per group, `meta_bg`, 64 KiB blocks, with a root directory stored inside its inode (`inline_data`), or if the root directory is destroyed too.
- Btrfs file systems on several devices are not checked.
- `exfat`, NTFS and F2FS are not supported.

## 8. Tests

`tests/c/tool_run.c` (confinement, timeouts), `tests/milestone1_helpers_test.sh` (image files; `ULA_TEST_FSCK_DIR`, only without root), `cmd/ulad/approval_test.go` and `denial_test.go`.
