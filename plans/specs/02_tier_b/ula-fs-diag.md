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

- **Capability**: `cap_dac_read_search=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only rules for `/sys/block`, `/sys/fs`, `/proc/mdstat`, `/run/lvm`, `/run/udev/data`, and a **single-file rule for the one validated block node** (added at runtime after the regex check and `S_ISBLK` + major-number check). Never a rule for `/dev` as a whole: with `CAP_DAC_READ_SEARCH` that would make `/dev/input/event*` (keystrokes), `/dev/tty*` and `/dev/snd/*` readable. `/home/*`, `/etc/shadow*`, `/etc/ula/*` stay denied.
- **Header reads in a separate phase**: the block node is opened `O_RDONLY`, then all capabilities are dropped and a second seccomp filter allows on that fd only `pread64` with `offset + count <= 1 MiB` (64-bit argument compare) and the size ioctls `BLKGETSIZE64`/`BLKSSZGET`; `read`, `readv`, `lseek`, `mmap` and every other `ioctl` are denied. The 1 MiB cap is therefore kernel-enforced, not just a code convention.
- **`seccomp-bpf` Policy**: `openat` only with `O_RDONLY`; blocks `execve` and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-fs-diag --probe <block-dev>
ula-fs-diag --superblock <block-dev>
ula-fs-diag --raid
ula-fs-diag --lvm
```

- `<block-dev>` strictly matches `^/dev/(sd[a-z][0-9]*|nvme[0-9]+n[0-9]+(p[0-9]+)?|vd[a-z][0-9]*|md[0-9]+|mapper/[A-Za-z0-9._-]+)$`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Header-Only Offset Cap (`<= 1 MiB`)**: Reads **only** fixed filesystem magic/superblock and LVM/MD metadata header offsets (`offset <= 1048576` bytes) and parses structured metadata fields (`UUID`, `fs_type`, `state`, `errors_count`, `block_size`)—never emits raw disk payload bytes and never reads files or directories inside the filesystem. MD superblocks v0.90/v1.0 sit at the end of the device and are reported from `/proc/mdstat` and `/sys/block/md*/md/` instead.
- **Zero Partition/Filesystem Writes**: Never repairs (`fsck -y`), resizes, or formats (`mkfs`) any block device.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `FS_SUPER dev=/dev/sda2 type=ext4 uuid=a1b2... state=clean errors=0 last_mount=/`
- **Exit Codes**: `0` OK, `1` unknown/corrupt magic header, `2` invalid block device path, `3` blocked read beyond header cap or write attempt, `4` device node absent.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-fs-diag` (`cap_dac_read_search=ep` + `<= 1 MiB` metadata offset filter) |
| **FreeBSD / OpenBSD** | `gpart show` / `zpool status` + `doas` rule pinned to the `ula-fs-diag` helper (`cmd /usr/local/libexec/ula/ula-fs-diag`), which validates the unmounted device and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `dumpfs -m` (superblock header summary only) |
| **macOS** | As `ula`, no privilege: `diskutil info` / `diskutil apfs list` |
| **Windows** | As `ula`, no privilege: `Get-Volume` / `Get-Partition` / `Get-PhysicalDisk` storage queries; properties that need administrator rights are left out |

## 8. Verification & Security Test Cases

1. **Header-Cap Isolation Test**: Place a canary secret string at offset `4 MiB` of a test loopback raw disk file and run `ula-fs-diag --superblock /dev/loop0`; confirm only superblock fields return and the canary string never appears.
2. **Write Block Test**: Confirm `O_RDWR` / `pwrite` attempts fail under `seccomp` + Landlock.
