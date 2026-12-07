# Binary Specification: `ula-gpu-diag` (DRM/KMS Debugfs & Connector EDID Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-gpu-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads `0700 root:root` DRM/KMS debugfs diagnostics (`/sys/kernel/debug/dri/<N>/*`) and `/sys/class/drm` connector states to diagnose GPU ring hangs, KMS framebuffer planes, active clock frequencies (`i915_frequency_info`, `radeon_pm_info`, `amdgpu_pm_info`, `nouveau`), and raw monitor EDID failures on older GPUs without granting `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access restricted strictly to `/sys/kernel/debug/dri` and `/sys/class/drm`.
- **`seccomp-bpf` Policy**: Permits read-only opens (`O_RDONLY`); blocks `O_WRONLY`/`O_RDWR` (blocks writing debugfs fault-injection or GPU reset triggers), `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-gpu-diag --list
ula-gpu-diag --card <0..7> [--clocks | --edid | --hangcheck | --framebuffer]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Debugfs Write / Fault-Injection Block**: Rejects opening `i915_wedged`, `amdgpu_gpu_recover`, `force_hang`, or any writable debugfs trigger.
- **Zero Human Framebuffer Snooping**: Reads KMS plane metadata and state text only—never dumps raw scanout pixels from `seat0`'s physical display.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `GPU card0 drv=nouveau clocks="core=705MHz mem=1500MHz" connectors=[HDMI-A-1:connected(1920x1080)] hang_cnt=0`
- **Exit Codes**: `0` OK, `1` card not present, `2` invalid flags, `3` blocked debugfs write/reset attempt, `4` `debugfs` not mounted at `/sys/kernel/debug`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-gpu-diag` (`cap_dac_read_search=ep` + Landlock RO `/sys/kernel/debug/dri`) |
| **FreeBSD / OpenBSD** | `drm` sysctls (`dev.drm.*`, `hw.dri.*`) and `/sys/class/drm` equivalents |
| **macOS** | Unprivileged `ioreg -r -c IOPCIDevice` / `system_profiler SPDisplaysDataType` |
| **Windows** | Read-only DXGI / `Win32_VideoController` / WDDM TDR event log queries |

## 8. Verification & Security Test Cases

1. **Debugfs Access Test**: Verify `ls /sys/kernel/debug/dri/0` fails as `UID ula`, while `ula-gpu-diag --card 0 --clocks` succeeds with exit `0`.
2. **Fault-Injection Block Test**: Attempt to access `i915_wedged` or open any file under `/sys/kernel/debug/dri` with `O_WRONLY`; verify exit `3` / `EACCES`.
