# Binary Specification: `ula-kmod` (Kernel Module Loader & Parameter Tester)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-kmod` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Loads, unloads, or reloads already-installed kernel modules (`finit_module(2)` / `delete_module(2)`) with runtime module parameters (e.g., `ula-kmod reload iwlwifi power_save=0`) so `ula` can diagnose and test driver quirks without becoming `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_module=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only opens strictly under `/lib/modules/<uname-r>` (and `/usr/lib/modules/<uname-r>`), `/proc/modules`, `/proc/mounts`, and `/sys/module`. Landlock blocks opening `.ko` binaries anywhere in `/tmp`, `/home/*`, `/var/*`, or `/run/*`.
- **`seccomp-bpf` Policy**: Allows `finit_module` (fd-based only) and `delete_module`; **blocks** legacy `init_module` (raw memory buffer loading bypassing file provenance), `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-kmod load <module-name> [param=val ...]
ula-kmod unload <module-name>
ula-kmod reload <module-name> [param=val ...]
```

- `<module-name>` matches `^[A-Za-z0-9_-]{1,64}$`; parameter keys/values match `^[A-Za-z0-9_=-]{1,64}$` (rejects spaces/shell metacharacters).

## 5. Hardcoded Safety Denylists & Boundaries

- **Strict `root:root` Module Path Ownership Check**: Before calling `finit_module(fd, ...)`, verifies `fstat(fd)` and parent directories inside `/lib/modules/$(uname -r)/` are owned by `uid=0, gid=0` and lack group/world write bits (`!(mode & 0022)`). Refuses arbitrary or symlink-escaped `.ko` files.
- **Root-Filesystem Module Guard**: Cross-checks `/proc/mounts` and `/sys/block` so `unload`/`reload` refuses unloading storage, NVMe, AHCI, RAID, crypt, or filesystem modules (`ext4`, `btrfs`, `xfs`, `nvme`, `ahci`, `dm_mod`) backing `/`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `KMOD_OK action=reload module=iwlwifi params="power_save=0"`
- **Replay Integration**: Verified `load`/`reload` parameters emit `modprobe -r <mod>; modprobe <mod> <params>` (and prompt `ula-etc-patch` to persist `/etc/modprobe.d/*.conf`) into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` kernel rejected module/param (`ENOENT`/`EINVAL`), `2` invalid module/param syntax, `3` untrusted path ownership or `/` storage module unload blocked, `4` missing `cap_sys_module`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-kmod` (`cap_sys_module=ep` + `finit_module` + Landlock `/lib/modules`) |
| **FreeBSD / OpenBSD** | Narrow `doas` entry for `kldload` strictly matching `/boot/kernel/*.ko` / `/boot/modules/*.ko` |
| **macOS** | Unprivileged inspection (`kextstat`); third-party kext loading handled via Tier C `kmutil` / signed system extension |
| **Windows** | (Always operator-approved, like Linux `ula-kmod`, under every `approval_policy`) Scoped `SeLoadDriverPrivilege` / PnP driver enable-disable for signed drivers in DriverStore |

## 8. Verification & Security Test Cases

1. **Untrusted `.ko` Rejection Test**: Copy a `.ko` into `/tmp/evil.ko` and run `ula-kmod load /tmp/evil.ko`; verify exit `2`/`3` and zero `finit_module` call.
2. **Root Filesystem Protection Test**: Run `ula-kmod unload ext4` (or `nvme`); verify immediate exit `3`.
3. **Parameter Reload Test**: Run `ula-kmod reload dummy numdummies=2`; confirm `/sys/module/dummy/parameters/numdummies` equals `2` and `reproduce.sh` records the command.
