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
- **Landlock LSM**: Read-only `/sys/class/drm`, plus **single-file rules** for an allowlist of debugfs text files per card (e.g. `i915_frequency_info`, `i915_hangcheck_info`, `amdgpu_pm_info`, `state`, `framebuffer` metadata), added at runtime. Never a rule for `/sys/kernel/debug/dri` as a whole: with `CAP_DAC_READ_SEARCH` that would expose `amdgpu_vram`/`amdgpu_gtt` (raw video memory, i.e. the operator's screen contents) and register dumps. Under kernel lockdown (confidentiality) debugfs is unavailable and the helper reports exit `4`.
- **`seccomp-bpf` Policy**: Permits read-only opens (`O_RDONLY`); blocks `O_WRONLY`/`O_RDWR` (blocks writing debugfs fault-injection or GPU reset triggers), `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-gpu-diag --list
ula-gpu-diag --card <0..7> [--clocks | --edid | --hangcheck | --framebuffer]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Debugfs Write / Fault-Injection Block**: Rejects opening `i915_wedged`, `amdgpu_gpu_recover`, `force_hang`, or any writable debugfs trigger.
- **Zero Human Framebuffer Snooping**: Reads KMS plane metadata and state text only; raw video-memory files are outside the Landlock rules, so the helper cannot dump `seat0`'s scanout pixels.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `GPU card0 drv=nouveau clocks="core=705MHz mem=1500MHz" connectors=[HDMI-A-1:connected(1920x1080)] hang_cnt=0`
- **Exit Codes**: `0` OK, `1` card not present, `2` invalid flags, `3` blocked debugfs write/reset attempt, `4` `debugfs` not mounted at `/sys/kernel/debug`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-gpu-diag` (`cap_dac_read_search=ep` + Landlock RO `/sys/kernel/debug/dri`) |
| **FreeBSD / OpenBSD** | `drm` sysctls (`dev.drm.*`, `hw.dri.*`) and `/sys/class/drm` equivalents |
| **macOS** | As `ula`, no privilege: `ioreg -r -c IOPCIDevice` / `system_profiler SPDisplaysDataType` |
| **Windows** | As `ula`, no privilege: DXGI / `Win32_VideoController` / WDDM TDR events from the `System` channel |

## 8. Verification & Security Test Cases

1. **Debugfs Access Test**: Verify `ls /sys/kernel/debug/dri/0` fails as `UID ula`, while `ula-gpu-diag --card 0 --clocks` succeeds with exit `0`.
2. **Fault-Injection Block Test**: Attempt to access `i915_wedged` or open any file under `/sys/kernel/debug/dri` with `O_WRONLY`; verify exit `3` / `EACCES`.
