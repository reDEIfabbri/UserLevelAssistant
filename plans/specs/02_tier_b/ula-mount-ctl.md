# Binary Specification: `ula-mount-ctl` (Scoped Read-Only Diagnostic Mount Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-mount-ctl` |
| **Privilege Tier** | **Tier B front-end — mount performed root-side (design open)** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Temporarily mounts vendor driver `.iso` images, rescue USB media, or read-only diagnostic disk images under `/run/ula/mounts/<name>` with strict `ro,nosuid,nodev,noexec` flags so `ula` can extract firmware blobs or driver files without becoming `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Privilege Mechanism** *(open design, not implemented)*: Must **not** rely on `udisks2` + polkit. Polkit authorizes the user, not the helper, so a `filesystem-mount`/`loop-setup` grant would let `UID ula` run `udisksctl mount` directly (read-write by default, outside `/run/ula/mounts/`); polkit cannot force `ro`. `90-ula.rules` therefore denies all `udisks2.*` actions for `ula`. The mount must be performed by a component that enforces `ro,nosuid,nodev,noexec` and the target path itself, e.g. a dedicated `ula-tierc-broker` verb requested through `ulad`.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits RW connect on `/run/dbus/system_bus_socket`, RO on `/proc/mounts` and validated source `.iso`/image paths, and bind/lookup under `/run/ula/mounts/`.
- **`seccomp-bpf` Policy**: Allows `AF_UNIX` only; blocks `AF_INET`/`AF_INET6`/`AF_NETLINK` and `execve`.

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
- **Zero Human Partition Inspection**: Refuses mounting partitions belonging to another user's `/home` or root OS backup volumes if flagged sensitive, and refuses formatting/modifying devices.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `MOUNT_OK src=/tmp/driver.iso target=/run/ula/mounts/drv flags=ro,nosuid,nodev,noexec`
- **Exit Codes**: `0` OK, `1` mount/umount failed, `2` invalid name/source path, `3` attempted `rw`/system-path mount blocked, `4` mount backend unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-mount-ctl` (root-side mount with enforced `ro,nosuid,nodev,noexec` (no udisks polkit grant)) |
| **FreeBSD / OpenBSD** | Narrow `doas` wrapper for `mount -o ro,nosuid,noexec` strictly into `/var/run/ula/mounts/*` |
| **macOS** | Unprivileged `hdiutil attach -readonly -noexec -mountpoint /var/run/ula/mounts/<name>` |
| **Windows** | `Mount-DiskImage -Access ReadOnly` (read-only ISO attachment) |

## 8. Verification & Security Test Cases

1. **Read-Write & Over-Mount Block Test**: Verify `ula-mount-ctl mount /dev/loop0 /etc` fails with exit `2`/`3`, and verify `/proc/mounts` confirms `ro,nosuid,nodev,noexec` on valid mounts.
2. **udisks Denial Test**: Confirm `udisksctl mount`, `udisksctl loop-setup` and `udisks2.format-volume` over System D-Bus as `UID ula` are all denied by `/etc/polkit-1/rules.d/90-ula.rules`.
