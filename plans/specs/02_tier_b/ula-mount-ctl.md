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

Temporarily mounts vendor driver `.iso` images, rescue USB media, or read-only diagnostic disk images under `/run/ula/mounts/<name>` with strict `ro,nosuid,nodev,noexec` flags so `ula` can extract firmware blobs or driver files without becoming `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Privilege Mechanism**: A Tier C helper. `ulad` sends `ula-mount-ctl` jobs to `ula-tierc-broker`, which runs it as root inside `ula-worker.slice`; the approval policy applies as for every Tier C helper (`tier_c_all` asks the operator, `tier_c_pkg` and `auto` do not). The helper itself performs `mount(2)` with `MS_RDONLY|MS_NOSUID|MS_NODEV|MS_NOEXEC` and attaches images to a loop device with `LO_FLAGS_READ_ONLY`, so the flags do not depend on the caller.
- **Why not udisks2 + polkit**: polkit authorizes the user, not the helper, so a `filesystem-mount`/`loop-setup` grant would let `UID ula` run `udisksctl mount` directly (read-write by default, outside `/run/ula/mounts/`); polkit cannot force `ro`. `90-ula.rules` therefore denies all `udisks2.*` actions for `ula`.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: RO on `/proc/mounts`, `/sys/block`, `/dev/loop-control`, `/dev/loop*` and the validated source; create/remove directories only under `/run/ula/mounts/`.
- **`seccomp-bpf` Policy**: No sockets at all; blocks `execve`. `mount(2)` is only reached after the checks below.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-mount-ctl mount <block-dev-or-iso> <mount-name>
ula-mount-ctl umount <mount-name>
ula-mount-ctl list
```

- `<mount-name>` matches `^[a-zA-Z0-9_-]{1,32}$` and resolves strictly to `/run/ula/mounts/<mount-name>`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mandatory Mount Flags**: Every mount passes `options=["ro", "nosuid", "nodev", "noexec"]`—rejecting `rw`, `suid`, `exec`, `dev`, or `bind` flags.
- **Target Mountpoint Confinement**: Never mounts over `/etc`, `/usr`, `/bin`, `/var`, `/home`, or outside `/run/ula/mounts/<name>`.
- **Accepted Sources**: a regular file (`.iso`/`.img`) under `/var/lib/ula/workspace/` that `ula` owns, opened with `O_NOFOLLOW` and checked by file descriptor; or a whole removable block device (`/sys/block/<dev>/removable` = `1`, USB/MMC bus). Fixed disks, device-mapper and LVM volumes are refused (exit `3`).
- **Not Already in Use**: refuses a source that is mounted anywhere, is a swap device, or backs `/`.
- **Zero Human Partition Inspection**: Refuses mounting partitions belonging to another user's `/home` or root OS backup volumes if flagged sensitive, and refuses formatting/modifying devices.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `MOUNT_OK src=/tmp/driver.iso target=/run/ula/mounts/drv flags=ro,nosuid,nodev,noexec`
- **Exit Codes**: `0` OK, `1` mount/umount failed, `2` invalid name/source path, `3` attempted `rw`/system-path mount blocked, `4` mount backend unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-mount-ctl` (Tier C via `ula-tierc-broker`; enforced `ro,nosuid,nodev,noexec`, no udisks polkit grant) |
| **FreeBSD / OpenBSD** | **Tier C**: `ula-mount-ctl` via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, after approval); it runs `mount -o ro,nosuid,noexec` strictly into `/var/run/ula/mounts/*`. No `doas` rule (a raw `mount` rule could mount over `/etc`) |
| **macOS** | Broker verb `mount-ctl` (`ula-tierc-broker`, root; Tier C as on Linux): `hdiutil attach -readonly -nobrowse -noautoopen -mountpoint /var/run/ula/mounts/<name>`, then the mount must be `nosuid,nodev,noexec` (checked with `mount`; verify the exact flags on a Mac) |
| **Windows** | `ulad-svc` verb `mount-ctl` (LocalSystem; Tier C as on Linux, `Mount-DiskImage` needs administrator rights): `Mount-DiskImage -Access ReadOnly` for ISO/VHD images only |

## 8. Verification & Security Test Cases

1. **Read-Write & Over-Mount Block Test**: Verify `ula-mount-ctl mount /dev/loop0 /etc` fails with exit `2`/`3`, that a fixed disk partition and a symlink to `/dev/sda` are refused with exit `3`, and verify `/proc/mounts` confirms `ro,nosuid,nodev,noexec` on valid mounts.
2. **Direct-Call Denial Test**: As `UID ula`, executing `/usr/local/libexec/ula/ula-mount-ctl` fails with `EACCES`; through `ulad` the job waits for `ula approve` under `tier_c_all`.
3. **udisks Denial Test**: Confirm `udisksctl mount`, `udisksctl loop-setup` and `udisks2.format-volume` over System D-Bus as `UID ula` are all denied by `/etc/polkit-1/rules.d/90-ula.rules`.
