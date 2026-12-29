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
| **Status** | Implemented (Milestone 3). Changed 2026-12-30 after measurements; see §3. |

## 2. Purpose & Single Responsibility

Measures how late a real-time (`SCHED_FIFO`) thread wakes up on each CPU (`cyclictest` style; long delays are the usual cause of PipeWire/JACK dropouts), and adjusts `nice`/`ioprio` strictly on `UID ula` processes. It changes no system limits.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_nice=p` (permitted, not effective), all others dropped. With `=p` a container that withholds the capability gets exit `4` instead of a failed `execve`.
- **What does not protect the computer** (measured): the `CPUQuota` of `ula-worker.slice` covers normal threads only, and the kernel's real-time throttling (`sched_rt_runtime_us`) is switched off on some systems. The helper relies on neither.
- **Landlock LSM**: no rules at all; the one `/proc/<pid>/status` is opened before.
- **`latency-probe`**: one child process per CPU. Each, in this order:
  1. sets `RLIMIT_RTTIME` to 200 ms, soft and hard: after that much CPU time without sleeping the kernel kills it;
  2. pins itself to its CPU and takes `SCHED_FIFO | SCHED_RESET_ON_FORK` at the validated priority;
  3. drops the capability, becomes undumpable (no `ptrace` by the same UID) and asks to be killed with its parent (`PR_SET_PDEATHSIG`);
  4. installs an allowlist: `clock_nanosleep`, `clock_gettime`, `restart_syscall`, `exit_group`. The priority sits behind a pointer that `seccomp` cannot read, so no scheduler call is left at all.

  A wake-up that is already due is skipped and counted as `missed`: sleeping until a moment in the past returns at once and would turn the loop into a busy one.
- **`renice` to a lower value** is the only other use of the capability, which would let `setpriority` act on **any** process. An allowlist permits `setpriority(PRIO_PROCESS, <pid>, <value>)` with exactly the validated numbers, `pread64`, `write`, `getpriority` and `exit_group`.
- **Everything else needs no capability**: for higher nice values and all of `ioprio` it is dropped first, and the kernel refuses processes of other users.
- **PID reuse**: the status file stays open. Its descriptor belongs to the process, not to the number, so reading it again after the change fails if the process has ended.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-rt-test latency-probe [--duration <1..10>] [--prio <1..80>] [--interval-us <200..2000>]
ula-rt-test renice <pid> <-10..19>
ula-rt-test ioprio <pid> <be:0..7|idle>
```

Defaults: 3 seconds, priority 70, 1000 us. At most 128 CPUs are measured. `renice` and `ioprio` change one thread; `<pid>` may be a thread number.

## 5. Hardcoded Safety Denylists & Boundaries

- **RT Priority Ceiling (`rtprio <= 80`)**: `81..99` are refused with exit `3`; they could hold up the kernel's own threads.
- **No freeze**: see the time limit above.
- **Same-UID Target Enforcement**: all four UIDs of the target must be the caller's (not `ulad`, `sshd`, or the operator's applications).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

```text
RT_PROBE prio=70 duration_s=3 interval_us=1000 cpus=2 samples=6000 min_us=5 avg_us=96 p99_us=286 max_us=781 over_500us=12 missed=0 xrun_risk=medium preemption=dynamic
RT_CPU cpu=0 samples=3000 min_us=5 avg_us=127 p99_us=323 max_us=781 over_500us=8 missed=0
RENICE pid=709 before=0 now=5 undo="ula-rt-test renice 709 0"
IOPRIO pid=709 before=be:4 now=idle undo="ula-rt-test ioprio 709 be:4"
```

- `xrun_risk` follows the longest delay: `low` below 0.5 ms, `medium` below 2 ms, else `high` (64 frames at 48 kHz last 1.3 ms). It says nothing about the sound driver or the application.
- The 8 CPUs with the longest delays are listed.
- **Exit Codes**: `0` OK, `1` no such process or the change failed, `2` invalid arguments, `3` priority above 80 or a process of another user, `4` no `cap_sys_nice`, or the kernel gives the group no real-time budget (`CONFIG_RT_GROUP_SCHED`).
- Not part of `reproduce.sh`: a process number means nothing on another run.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-rt-test` (`cap_sys_nice=p` + `rtprio <= 80` + `RLIMIT_RTTIME`) |
| **FreeBSD / OpenBSD** | `rtprio` within `mac_priority` / `rctl` bounded policy |
| **macOS** | As `ula`, no privilege: `pthread_set_qos_class_self_np` / CoreAudio time-constraint thread probe |
| **Windows** | As `ula`, no privilege: MMCSS `AvSetMmThreadCharacteristicsW("Pro Audio")` (needs no privilege). `SeIncreaseBasePriorityPrivilege` is not on the `ula` token (`plans/CROSS_PLATFORM_PLAN.md` §4.9, I16) |

## 8. Verification & Security Test Cases

`tests/c/rt_test.c` (run by `tests/security_boundary_test.sh`), without real-time priority:

1. **Never a busy loop**: 100,000 random delays; the next wake-up is always ahead.
2. **Only sleeping**: the measuring process is killed when it calls a scheduler function, `clone`, `prlimit64` or `openat`; the time limit cannot be raised.
3. **One process, one value**: `setpriority` with another PID, value or scope, `ioprio_set` and `sched_setscheduler` kill the process.
4. **Other users**: `renice` and `ioprio` of PID 1 exit `3`. A process that has ended is noticed.

Checked in the VM (Linux 6.12, 2 CPUs): a build with an endless loop at priority 80 on every CPU, with the kernel's throttling switched off, was killed after 0.2 s; 20 measurements at once left the system responsive; killing the parent ended its children. Not checked: physical hardware and a `PREEMPT_RT` kernel.
