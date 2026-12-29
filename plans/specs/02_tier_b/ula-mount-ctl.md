# Binary Specification: `ula-mount-ctl` (Scoped Read-Only Diagnostic Mount Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-mount-ctl` |
| **Privilege Tier** | **Tier C — root, run only by `ula-tierc-broker` for `ulad`** (listed under Tier B domain B5 for discoverability) |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700` (like every Tier C helper; `ula` cannot execute it) |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Temporarily mounts vendor driver `.iso` images, disk images or rescue USB media under `/run/ula/mounts/<name>` with strict `ro,nosuid,nodev,noexec` flags so `ula` can extract firmware blobs or driver files without becoming `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Privilege Mechanism**: A Tier C helper. `ulad` sends `ula-mount-ctl` jobs to `ula-tierc-broker`, which runs it as root inside `ula-worker.slice`. `mount` follows the approval policy (`tier_c_all` asks the operator, `tier_c_pkg` and `auto` do not); `ulad` runs `mount --dry-run` first, so the operator sees the plan and a refused source is never asked. `list`, `umount` and `--dry-run` expose nothing new and do not ask.
- **Two processes.** Measured on Linux 6.12: a process under Landlock may create a mount (`fsopen`, `fsconfig`, `fsmount`) but gets `EPERM` for `mount(2)` and `move_mount(2)`; the Landlock documentation lists `umount2(2)` as refused as well. So:

| | Worker | Attacher |
| :--- | :--- | :--- |
| Does | checks the source, reads its type, creates the detached mount | attaches the mount it is handed to `/run/ula/mounts/<name>`, detaches from there |
| Capabilities | `CAP_SYS_ADMIN`, `CAP_CHOWN`, `CAP_FOWNER`, `CAP_DAC_READ_SEARCH` (dropped once the source is open); only the last for `list` and `--dry-run` | `CAP_SYS_ADMIN` |
| Landlock | yes | **no** (the kernel forbids its job under Landlock) |
| `seccomp-bpf` | no `execve`, no sockets, no `move_mount` | allowlist: `recvmsg`, `write`, `close`, `move_mount`, `umount2`, `wait4`, `exit_group`, `rt_sigreturn`, `restart_syscall` |

  The attacher checks the name again, holds a handle to `/run/ula/mounts` from before the start, and has no system call that opens a file. The mount's flags are set by the worker and read back from `/proc/self/mountinfo` before success is reported.
- **`PR_SET_NO_NEW_PRIVS`** in both. If the broker stops the helper, the worker finishes in its own session, so that no image stays locked and no mount half done.
- **Why not udisks2 + polkit**: polkit authorizes the user, not the helper, so a `filesystem-mount`/`loop-setup` grant would let `UID ula` run `udisksctl mount` directly (read-write by default, outside `/run/ula/mounts/`); polkit cannot force `ro`. `90-ula.rules` therefore denies all `udisks2.*` actions for `ula`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-mount-ctl mount [--dry-run] <image|/dev/disk> <mount-name>
ula-mount-ctl umount <mount-name>
ula-mount-ctl list
```

- `<mount-name>` matches `^[a-zA-Z0-9_-]{1,32}$` (not starting with `-`) and resolves strictly to `/run/ula/mounts/<mount-name>`. There are no mount options.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mandatory Mount Flags**: always `ro,nosuid,nodev,noexec`; ext4 also `noload`, so that not even the journal is replayed.
- **Target Mountpoint Confinement**: only `/run/ula/mounts/<name>` (`0750 root:ula`), at most 8 at a time.
- **Images**: a regular file (`.iso`/`.img`) with one name, below `/var/lib/ula/workspace/`, owned by `ula` or (downloads) `ulad`, opened without following symbolic links and checked by file descriptor. ISO 9660, UDF and FAT only.
- **An image cannot change while the kernel reads it**: the file becomes `root:ula 0440` until `umount`, and a file that somebody still has open for writing is refused. The loop device is read-only and disappears with the mount.
- **Disks**: a whole removable disk (`/sys/block/<dev>/removable` = `1`, USB/MMC bus) **or one of its partitions**, because most sticks have a partition table. ISO 9660, UDF, FAT, exFAT, NTFS and ext4. Fixed disks, loop, device-mapper and LVM devices are refused (exit `3`).
- **Not Already in Use**: the whole disk is claimed with `O_EXCL`, which also finds mounts in other namespaces, swap, RAID and device-mapper.
- **Private files stay private**: the permissions on the medium apply to `ula`. FAT, exFAT and NTFS have none, so everything on them is readable; the approval request is the protection there.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `MOUNT_PLAN src=… target=… type=… label="…" size_kib=… flags=…` (dry run), `MOUNT_OK …`, `MOUNT target=… src=… type=… flags=…` and `MOUNTS count=… max=8` (list).
- **Exit Codes**: `0` OK, `1` mount/umount failed, `2` invalid name/source path, `3` source refused, `4` mount backend unavailable.
- **`reproduce.sh`**: not replayed. A look at a disk changes nothing, and the disk is not there on another machine.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-mount-ctl` (Tier C via `ula-tierc-broker`; enforced `ro,nosuid,nodev,noexec`, no udisks polkit grant) |
| **FreeBSD / OpenBSD** | **Tier C**: `ula-mount-ctl` via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, after approval); it runs `mount -o ro,nosuid,noexec` strictly into `/var/run/ula/mounts/*`. No `doas` rule (a raw `mount` rule could mount over `/etc`) |
| **macOS** | Broker verb `mount-ctl` (`ula-tierc-broker`, root; Tier C as on Linux): `hdiutil attach -readonly -nobrowse -noautoopen -mountpoint /var/run/ula/mounts/<name>`, then the mount must be `nosuid,nodev,noexec` (checked with `mount`; verify the exact flags on a Mac) |
| **Windows** | `ulad-svc` verb `mount-ctl` (LocalSystem; Tier C as on Linux, `Mount-DiskImage` needs administrator rights): `Mount-DiskImage -Access ReadOnly` for ISO/VHD images only |

## 8. Verification & Security Test Cases

1. **Read-Write & Over-Mount Block Test**: Verify `ula-mount-ctl mount /dev/loop0 /etc` fails with exit `2`, that a fixed disk partition and a symbolic link in the workspace are refused with exit `3`, and verify `/proc/mounts` confirms `ro,nosuid,nodev,noexec` on valid mounts.
2. **Direct-Call Denial Test**: As `UID ula`, executing `/usr/local/libexec/ula/ula-mount-ctl` fails with `EACCES`; through `ulad` the job waits for `ula approve` under `tier_c_all`.
3. **udisks Denial Test**: Confirm `udisksctl mount`, `udisksctl loop-setup` and `udisks2.format-volume` over System D-Bus as `UID ula` are all denied by `/etc/polkit-1/rules.d/90-ula.rules`.
