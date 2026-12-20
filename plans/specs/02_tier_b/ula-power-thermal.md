# Binary Specification: `ula-power-thermal` (CPU Thermal/MSR Inspector & Governor/ASPM Tuner)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-power-thermal` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Diagnoses CPU thermal throttling (`IA32_THERM_STATUS` / `PROCHOT`), package C-states, and RAPL power limits on older laptops/desktops, and lets `ula` runtime-test CPU frequency governors (`performance`, `schedutil`, `powersave`), turbo boost, and PCIe ASPM policy (`/sys/module/pcie_aspm/parameters/policy`) without `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capabilities**: `cap_dac_override=ep,cap_sys_rawio=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits RO on `/dev/cpu/*/msr`, `/sys/class/powercap`, `/sys/class/thermal`, `/sys/class/hwmon`, and RW **only** on `/sys/devices/system/cpu/cpu*/cpufreq/scaling_governor`, `/sys/devices/system/cpu/intel_pstate/no_turbo`, `/sys/devices/system/cpu/cpufreq/boost`, and `/sys/module/pcie_aspm/parameters/policy`.
- **MSR read-only is enforced by Landlock**: `/dev/cpu/<n>/msr` gets read-only rules (one per CPU, enumerated at runtime; Landlock has no wildcards), so an MSR fd can never be opened for writing, and the kernel refuses `pwrite` and `X86_IOC_WRMSR_REGS` on a read-only fd. (seccomp cannot see paths, so it cannot restrict opens per file.)
- **`seccomp-bpf` Policy**: Blocks `execve`, all network sockets, `iopl`/`ioperm`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-power-thermal --thermal
ula-power-thermal --governor <performance|schedutil|powersave|ondemand|conservative>
ula-power-thermal --turbo <0|1>
ula-power-thermal --aspm <default|performance|powersave|powersupersave>
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero MSR Writes**: MSR nodes are only ever open read-only (Landlock)—cannot alter CPU voltage, undervolt offsets, overclock multipliers, or microcode registers.
- **Whitelisted Sysfs Targets**: Rejects arbitrary sysfs file paths; only the 4 explicit power/governor sysfs knobs may be written.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `PWR_THERMAL pkg_temp=68C prochot_active=false throttled_cnt=0 gov=schedutil aspm=default`
- **Replay**: Verified runtime `--aspm` or `--governor` fixes signal `ula` to persist via `ula-etc-patch` (`GRUB_CMDLINE_LINUX_DEFAULT` / `cpupower.service`) in `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` sysfs/MSR read or write failed, `2` invalid policy/governor argument, `3` blocked MSR write or non-whitelisted path, `4` `msr` kernel module or `cpufreq` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-power-thermal` (RO MSR + whitelisted sysfs + Landlock) |
| **FreeBSD / OpenBSD** | Read-only `sysctl hw.acpi.thermal.*`, `dev.cpu.*.freq`; `hw.setperf` writes via a `doas` rule pinned to the `ula-power-thermal` helper (`cmd /usr/local/libexec/ula/ula-power-thermal`), which validates the governor value and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule (a raw `sysctl` rule could set any OID) |
| **macOS** | Broker verb `power-summary` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): one `powermetrics -n 1` sample with fixed samplers (thermal, cpu_power); `powermetrics` needs root |
| **Windows** | As `ula`, no privilege: `powercfg /getactivescheme` / `CallNtPowerInformation` |

## 8. Verification & Security Test Cases

1. **MSR Write Block Test**: Confirm `/dev/cpu/0/msr` opens fail if `O_RDWR`/`O_WRONLY` is requested in unit tests.
2. **Governor Switch Test**: Switch governor to `performance` and back to `schedutil`; confirm `/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor` reflects change with exit `0`.
