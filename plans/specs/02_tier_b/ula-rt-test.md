# Binary Specification: `ula-rt-test` (Real-Time Audio Scheduling & Priority Helper)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-rt-test` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Measures real-time `SCHED_FIFO` / `SCHED_RR` wake-up latency (`cyclictest`-style IRQ/scheduling jitter benchmark for PipeWire/JACK xrun debugging) and adjusts `nice`/`ioprio` strictly on `UID ula` processes without adding `ula` to root or modifying system `limits.conf` directly.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_nice=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only access strictly to `/proc/<pid>/status`, `/sys/kernel/realtime`, and `/dev/cpu_dma_latency` *(optional read-only check)*.
- **`seccomp-bpf` Policy**: Blocks `execve` and all network sockets. The RT priority sits in a `struct sched_param`/`sched_attr` passed by pointer, which seccomp cannot read, so the ceiling is enforced by order instead: the test thread's policy is set once from the validated `--prio`, then `CAP_SYS_NICE` is dropped and a second seccomp stage denies `sched_setscheduler`, `sched_setparam` and `sched_setattr` before the measured loop runs.
- **Pinned targets for `renice`/`ioprio`**: with `CAP_SYS_NICE` the kernel lets `setpriority`/`ioprio_set` act on **any** process, so the same-UID check alone would be code-only. After validation the helper installs a filter that allows `setpriority(PRIO_PROCESS, <pid>, <nice>)` and `ioprio_set(IOPRIO_WHO_PROCESS, <pid>, <value>)` only with exactly the validated PID and value (all plain integer arguments), then re-reads `/proc/<pid>/status` afterwards to detect PID reuse. Positive nice values need no capability, so the capability is dropped first for those.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-rt-test latency-probe [--duration <1..10>] [--prio <1..80>] [--interval-us <200..2000>]
ula-rt-test renice <pid> <-10..19>
ula-rt-test ioprio <pid> <be:0..7|idle>
```

## 5. Hardcoded Safety Denylists & Boundaries

- **RT Priority Ceiling (`rtprio <= 80`)**: Hard-rejects priorities `81..99` and enforces a strict `RLIMIT_RTTIME` watchdog (`200 ms`) so real-time test threads can never starve kernel IRQ handlers, `ksoftirqd`, or lock up older single/dual-core CPUs.
- **Same-UID Target Enforcement**: `renice` and `ioprio` check `/proc/<pid>/status` (`Uid:`) and refuse adjusting any process not owned by `UID ula` (cannot throttle `ulad`, `sshd`, or human operator desktop apps).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `RT_PROBE prio=70 duration_s=3 min_us=9 avg_us=22 max_us=68 xrun_risk=low`
- **Exit Codes**: `0` OK, `1` scheduler syscall failed, `2` invalid priority/duration, `3` priority `> 80` or non-`ula` PID rejected, `4` missing `cap_sys_nice`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-rt-test` (`cap_sys_nice=ep` + `rtprio <= 80` + `RLIMIT_RTTIME`) |
| **FreeBSD / OpenBSD** | `rtprio` within `mac_priority` / `rctl` bounded policy |
| **macOS** | As `ula`, no privilege: `pthread_set_qos_class_self_np` / CoreAudio time-constraint thread probe |
| **Windows** | As `ula`, no privilege: MMCSS `AvSetMmThreadCharacteristicsW("Pro Audio")` (needs no privilege). `SeIncreaseBasePriorityPrivilege` is not on the `ula` token (`plans/CROSS_PLATFORM_PLAN.md` §4.9, I16) |

## 8. Verification & Security Test Cases

1. **Starvation & Cross-UID Guard Test**: Run `ula-rt-test latency-probe --prio 99` and `ula-rt-test renice $(pidof ulad) 19`; confirm both exit `2`/`3`.
2. **Audio Latency Probe Test**: Run `ula-rt-test latency-probe --duration 2 --prio 70` as `UID ula`; verify min/avg/max microsecond latency prints with exit `0`.
