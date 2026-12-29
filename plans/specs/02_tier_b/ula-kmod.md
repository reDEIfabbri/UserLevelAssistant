# Binary Specification: `ula-kmod` (Kernel Module Loader & Parameter Tester)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-kmod` |
| **Privilege Tier** | **Tier C — root, run only by `ula-tierc-broker` for `ulad`; always asks the operator** (listed under Tier B domain B3 for discoverability) |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700` (like every Tier C helper; `ula` cannot execute it) |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Loads, unloads, or reloads already-installed kernel modules (`finit_module(2)` / `delete_module(2)`) with runtime module parameters (e.g., `ula-kmod reload iwlwifi power_save=0`) so `ula` can diagnose and test driver quirks without becoming `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Privilege Mechanism**: A Tier C helper. `ulad` sends `ula-kmod` jobs to `ula-tierc-broker` (Tier C row in `internal/helpers`), which runs it as root inside `ula-worker.slice`. `ula-kmod` is `Ask: Always` in `internal/helpers`: the operator approves every call under every `approval_policy`, including `auto`, because a module runs code in the kernel.
- **Why not a file capability**: an earlier version of this spec gave a `root:ula 0750` binary `cap_sys_module=ep`. `UID ula` could then run it from its `:99` shell and load modules with no approval at all, so the capability bit is not used.
- **Startup Self-Confinement**: `PR_SET_NO_NEW_PRIVS`, then every capability except `CAP_SYS_MODULE` is dropped (bounding, permitted, effective, inheritable, ambient) before the arguments are read. Measured: `UID 0` with this capability alone can open the files and load compressed modules.
- **Landlock LSM**: read-only `/lib/modules/<uname-r>`, `/etc|/run|/usr/local/lib|/usr/lib|/lib/modprobe.d`, `/proc/modules`, `/proc/cmdline`, `/proc/sys/kernel/modules_disabled`, `/sys/module`, `/sys/bus`, `/sys/devices`, `/sys/class/net`. Nothing is writable.
- **`seccomp-bpf` Policy**: `finit_module` only with flags `0` or `MODULE_INIT_COMPRESSED_FILE` (never `IGNORE_MODVERSIONS`/`IGNORE_VERMAGIC`), `delete_module` only with exactly `O_NONBLOCK` (never `O_TRUNC`, a forced removal); other flags and `init_module` end the process. `execve`, sockets, `ptrace` and opening files for writing are refused.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-kmod load   [--dry-run] <module-name> [param[=val] ...]
ula-kmod unload [--dry-run] <module-name>
ula-kmod reload [--dry-run] <module-name> [param[=val] ...]
```

- `<module-name>` matches `^[A-Za-z0-9_-]{1,64}$` and is not an option; `-` and `_` are the same. No aliases. Parameters match `^[A-Za-z0-9_=-]{1,64}$` (at most 16), so lists with commas (`quirks=1234:5678:u`) and paths are not possible.
- **`load`** loads missing dependencies first (`modules.dep`). Soft dependencies are not followed.
- **`unload`** removes one module and never its users.
- **`reload`** also unloads the modules that use it (`iwlmvm` for `iwlwifi`) and loads them again.
- **Configuration**: `options` in `modprobe.d` and `module.param=` on the kernel command line are applied before the new parameters, as `modprobe` does. `blacklist` is only pointed out (it does not stop `modprobe <name>` either).
- **`--dry-run`** changes nothing: `KMOD_PLAN`, `UNLOAD`, `LOAD`, `LOAD AGAIN`, `FILE`, and `WARN`/`NOTE` lines (connections that drop, a graphics driver, third-party module, blacklisted, extra options). `ulad` runs it before every request and shows it to the operator. A refusal, or a module already in the wanted state, is answered without asking. If the AI itself passes `--dry-run`, it still asks: the rule is "every call".

## 5. Hardcoded Safety Denylists & Boundaries

- **Trusted files**: the path comes from `modules.dep`; each component is opened with `O_NOFOLLOW`, and every directory and the file must be `0:0` without group/world write bits. `modprobe.d` files must be too (a link to `/dev/null` masks one).
- **Turned off by the administrator**: a module with an `install` line in `modprobe.d` is refused.
- **Never loaded**: `evbug` (writes key presses to the kernel log, which `ula` may read), `lkdtm` and `mce_inject` (crash or fake faults), `netconsole` (sends the kernel log past the egress firewall).
- **What hangs from the driver**: the use count does not show it (`ahci`, `xhci_pci`, `usbhid` can be `0`). Every device a module drives is searched in sysfs; a disk, or an input device with letter keys, Enter, a power button, mouse button or touch, refuses `unload`/`reload`. Jack sensors and webcam buttons do not. What cannot be read counts as protected.
- **Storage in use**: file system, block, ATA, NVMe, SCSI, RAID/crypt modules in use are refused with `3` instead of `1`.
- **Bluetooth**: LE keyboards are not below their adapter in sysfs, so while any Bluetooth input device is connected, all Bluetooth modules stay.
- **`reload` must not leave the machine without a driver**: all files are opened before anything is unloaded; if the kernel refuses the new parameters, the driver is loaded without them; the work runs in its own session, so that the broker's timeout or a cancelled task cannot stop it half way.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `KMOD_OK action=reload module=iwlwifi params="power_save=0"`, then `PARAM power_save now=N`. The kernel ignores unknown parameters, and hidden ones cannot be read back; both show `PARAM x not visible`. After a failure: `KMOD_FAILED ...` and `KMOD_RESTORED yes|no`. Options from the system's configuration are never printed, only where they come from.
- **Replay Integration**: every successful call is written to `reproduce.sh` as `ula-kmod ...`, so the same checks apply there. To keep a parameter, `ula` writes `/etc/modprobe.d/*.conf` with `ula-etc-patch`.
- **Exit Codes**: `0` OK (also when already loaded or not loaded), `1` the kernel refused, unknown or built-in module, in use, `2` invalid syntax, `3` untrusted file, forbidden or turned-off module, driver of a disk or input device, `4` not root with `CAP_SYS_MODULE`, `kernel.modules_disabled`, no modules for the running kernel (restart after a kernel update), or a compression the kernel cannot unpack.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-kmod` (Tier C via `ula-tierc-broker`, always approved by the operator; keeps only `CAP_SYS_MODULE` + `finit_module` + Landlock `/lib/modules`) |
| **FreeBSD / OpenBSD** | **Tier C**: `ula-kmod` via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, always approved); `kldload` only of `/boot/kernel/*.ko` / `/boot/modules/*.ko`. No `doas` rule (`doas` cannot pin a path pattern, and a raw `kldload` rule loads any module) |
| **macOS** | As `ula`, no privilege: inspection (`kextstat`). Loading third-party kexts or system extensions is a Tier C broker verb (root, always operator-approved, like Linux) |
| **Windows** | `ulad-svc` verb `kmod` (always operator-approved, like Linux, under every `approval_policy`): PnP enable/disable of signed drivers already in the DriverStore. `SeLoadDriverPrivilege` is held by `ulad-svc` only, never by the `ula` token or a Tier B service (kernel code without approval); see `plans/CROSS_PLATFORM_PLAN.md` §4.5 |

## 8. Verification & Security Test Cases

1. `tests/c/kmod.c` (made-up system, nothing is loaded): order of loading and unloading, restore after a refusal, every protected kind, untrusted files, configuration, and the system call filter.
2. `cmd/ulad/denial_test.go`: every call asks with the plan, under `approval_policy = auto` too; refusals do not ask.
3. VM (Debian 13): as `ula`, `EACCES`; `load`/`reload`/`unload` of `dummy` (two interfaces with `numdummies=2`), `wireguard` with its dependencies, `reload udp_tunnel` with `wireguard` on top; refusals for `ext4`, `virtio_blk`, `ahci`, `usbhid`, `xhci_pci`, a foreign owner, a symlink and a writable directory.
4. Not tested: physical hardware, a Wi-Fi or graphics driver, a real Bluetooth keyboard, a kernel with Secure Boot lockdown.
