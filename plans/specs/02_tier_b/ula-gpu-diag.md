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
| **Status** | Implemented (Milestone 3). Changed 2026-12-30 after measurements; see §3. |

## 2. Purpose & Single Responsibility

Shows graphics cards, their connectors, monitor EDID (and whether it is damaged), clocks and throttling, stuck rings, and which planes and modes are active, without `UID 0` and without ever showing what is on the screen.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=p` (permitted, not effective). `--list`, `--card N` and `--edid` drop it before they read anything. The other modes make it effective only while the Landlock rules are made and one debugfs file is opened; then it is gone for good.
- **sysfs first**: connectors, EDID, Intel clocks (`gt/gtN/rps_*`, `gt_*_freq_mhz`, xe `tileN/gtN/freq0`) and AMD clocks (`pp_dpm_sclk`, `pp_dpm_mclk`, `gpu_busy_percent`) are world-readable. debugfs is asked only for what sysfs does not have.
- **Landlock LSM**: read-only `/sys/class/drm` and `/sys/devices`, plus **single-file rules**, one per name in this allowlist:

  | Mode | debugfs files (first that exists) |
  | :--- | :--- |
  | `--clocks`, if sysfs has none | `radeon_pm_info`, `pstate` (nouveau) |
  | `--hangcheck` | `amdgpu_fence_info`, `radeon_fence_info`, `virtio-gpu-irq-fence`, `i915_hangcheck_info` |
  | `--framebuffer` | `state` |

  Never a rule for `/sys/kernel/debug/dri` as a whole: with the capability that would expose `amdgpu_vram`/`amdgpu_gtt` (raw video memory, i.e. the operator's screen contents) and register dumps.
- **`seccomp-bpf` Policy**: no `execve`, `ptrace` or sockets; files can only be opened read-only.
- **Left out on purpose**: `i915_error_state` and the sysfs `error` file (they contain GPU buffers), `clients`, `gem_names` and `framebuffer` (names of programs), `i915_frequency_info` (sysfs has the same).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-gpu-diag --list
ula-gpu-diag --card <0..7> [--clocks | --edid | --hangcheck | --framebuffer]
```

One mode per run. No path is ever taken from the arguments. `--hangcheck` reads the ring counters twice, one second apart: a ring with unfinished work that made no progress is `stuck`. That is a sign, not proof: a single long job looks the same.

## 5. Hardcoded Safety Denylists & Boundaries

- **No reset by reading**: `amdgpu_gpu_recover` resets the card when it is *read*, so read-only access is not enough protection; it has no Landlock rule. The same holds for `i915_wedged`.
- **Zero Human Framebuffer Snooping**: plane, mode and connector text only; video memory is outside the Landlock rules.
- **Private details**: monitor serial numbers (both places in an EDID), names of programs that allocated a framebuffer, and kernel addresses are not printed. Text from a monitor is reduced to printable characters without quotes.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

```text
GPU card=0 drv=i915 pci=0000:00:02.0 id=8086:9a49 … connectors=[HDMI-A-1:connected(1920x1080)]
CLOCK name=gt0 now_mhz=300 requested_mhz=350 … throttled=pl1,thermal
EDID connector=HDMI-A-1 bytes=128 status=ok|damaged|missing|too_short … vendor=DEL model="…" preferred=1920x1080@60.0Hz
RING name=gfx_0.0.0 state=idle|busy|stuck|unknown done=16 sent=18
RINGS count=2 stuck=1
PLANE name=plane-0 crtc=crtc-0 format=XR24 size=1280x800 crtc_pos=1280x800+0+0
```

- `drv` is the driver bound to the device; on a virtual machine that is `virtio-pci`.
- Files whose format depends on the driver are passed on as `TABLE source=<file>` with at most 24 lines.
- **Exit Codes**: `0` OK, `1` no such card, `2` invalid arguments, `4` this driver or kernel does not offer the information, or debugfs is closed (kernel lockdown, not mounted). There is no exit `3`: a forbidden file cannot be named.
- Read-only, so not part of `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-gpu-diag` (sysfs; `cap_dac_read_search=p` for single debugfs files) |
| **FreeBSD / OpenBSD** | `drm` sysctls (`dev.drm.*`, `hw.dri.*`) and `/sys/class/drm` equivalents |
| **macOS** | As `ula`, no privilege: `ioreg -r -c IOPCIDevice` / `system_profiler SPDisplaysDataType` |
| **Windows** | As `ula`, no privilege: DXGI / `Win32_VideoController` / WDDM TDR events from the `System` channel |

## 8. Verification & Security Test Cases

`tests/c/gpu_diag.c` (run by `tests/security_boundary_test.sh`) uses made-up sysfs, debugfs and EDID data:

1. **Only the one file**: after the privileged step, `amdgpu_vram`, `amdgpu_gpu_recover`, the directory, and writing to the allowed file are all refused.
2. **Private details**: serial numbers, program names and addresses do not appear; 3,000 damaged EDIDs cause no crash and no control characters.
3. **Reports**: clocks of i915, xe, amdgpu and nouveau, idle, busy and stuck rings, planes and modes.

Checked on real kernels: every mode with virtio-gpu in the VM (as `ula`, which cannot list `/sys/kernel/debug` itself); connectors, clocks and EDID on an Intel laptop. Not checked on real hardware: debugfs of amdgpu, radeon and nouveau, xe clocks, and a real GPU hang.
