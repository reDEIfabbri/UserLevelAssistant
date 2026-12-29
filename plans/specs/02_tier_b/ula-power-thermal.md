# Binary Specification: `ula-power-thermal` (Temperatures, Throttling, Battery & Governor/Turbo/ASPM Settings)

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

Shows why a machine is hot, slow or short on battery: temperatures, fans, CPU throttling, frequency, power limits and battery wear. Lets `ula` test a CPU frequency governor, turbo boost and the PCIe ASPM policy without `UID 0`; the setting lasts until the next reboot.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_override=p` (permitted, not effective). `--thermal` and `--battery` drop it before anything else. A setting raises it only while it opens its own sysfs files for writing, and drops it for good before the first write.
- **Measured (Debian 13 VM, Linux 6.12, and a laptop, Linux 7.2)**: temperatures, `thermal_throttle` counters, RAPL limits, `cpufreq` and battery files are world-readable. The settings are `root:root 0644` and need `cap_dac_override` for `open()` only; sysfs does not check again on `write()`. The first version of this spec also asked for `cap_sys_rawio` and `/dev/cpu/*/msr`; neither is needed, because the kernel's throttle counters cover `PROCHOT` and thermal throttling.
- **Not read**: `energy_uj` (current watts of the CPU) is root-only in the kernel because it leaks secrets of other processes (CVE-2020-8694).
- **Landlock LSM**: RO on `/sys/class`, `/sys/devices`, `/sys/firmware/acpi`, `/sys/module/pcie_aspm/parameters`; write rules only for the files of the chosen setting, one per CPU policy.
- **`seccomp-bpf` Policy**: Blocks `execve`, all sockets, `ptrace`, mounts, modules and namespaces; `--thermal` and `--battery` cannot open anything for writing.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-power-thermal --thermal
ula-power-thermal --battery
ula-power-thermal --governor <performance|schedutil|powersave|ondemand|conservative>
ula-power-thermal --turbo <0|1>
ula-power-thermal --aspm <default|performance|powersave|powersupersave>
```

`--turbo` writes `intel_pstate/no_turbo` (inverted) or `cpufreq/boost`, whichever the machine has.

## 5. Hardcoded Safety Denylists & Boundaries

- **No CPU registers**: voltage, undervolt offsets, multipliers and microcode are out of reach.
- **Fixed targets**: `cpufreq/policy*/scaling_governor`, `intel_pstate/no_turbo` or `cpufreq/boost`, and `pcie_aspm/parameters/policy`. No paths are accepted; the governor `userspace` is not offered.
- **All or nothing**: if one CPU refuses a governor, the ones already changed get their old value back.
- Battery serial numbers are never printed.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **`--thermal`**: `PWR_THERMAL pkg_temp=62C throttling=no throttled_cnt=12 throttled_ms=340 gov=powersave driver=intel_pstate epp=balance_performance turbo=on aspm=default`, then `TEMP` (one line per sensor chip), `FAN`, `ZONE`, `CPU_FREQ`, `POWER_LIMIT`, and `WARN`/`NOTE` lines. `throttling` compares the counters over 500 ms.
- **`--battery`**: `BATTERY 1 status="Discharging" charge=41% health=60% cycles=612 power=12.5W`, and `POWER_SOURCE`.
- **Settings**: `PWR_SET governor old=schedutil new=performance cpu_policies=8 until=reboot`, then `undo: ula-power-thermal --governor schedutil`.
- **Replay**: runtime settings are not added to `reproduce.sh`. To keep one, `ula` changes the boot configuration with `ula-etc-patch`, which needs approval and is replayed.
- **Approval**: none, like other runtime Tier B changes (`ula-net-ctl`, `ula-svc`).
- **Exit Codes**: `0` OK, `1` the kernel refused the setting, `2` invalid arguments, `4` no sensors, battery or such setting on this machine (usual in a VM).

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-power-thermal` (sysfs + Landlock) |
| **FreeBSD / OpenBSD** | Read-only `sysctl hw.acpi.thermal.*`, `dev.cpu.*.freq`; `hw.setperf` writes via a `doas` rule pinned to the `ula-power-thermal` helper (`cmd /usr/local/libexec/ula/ula-power-thermal`), which validates the governor value and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule (a raw `sysctl` rule could set any OID) |
| **macOS** | Broker verb `power-summary` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): one `powermetrics -n 1` sample with fixed samplers (thermal, cpu_power); `powermetrics` needs root |
| **Windows** | As `ula`, no privilege: `powercfg /getactivescheme` / `CallNtPowerInformation` |

## 8. Verification & Security Test Cases

1. `tests/c/power_thermal.c` (made-up sysfs): values, warnings, no serial number, undo after a refused CPU, only the files of the setting writable, no access outside sysfs.
2. `tests/milestone1_helpers_test.sh`: other governors, paths and registers are refused.
3. VM with a test driver (`cpufreq` and battery module): every governor, turbo and ASPM policy set and read back as `ula`; `strace` shows the capability effective only around `openat(O_WRONLY)`.
4. Not tested: settings on physical hardware.
