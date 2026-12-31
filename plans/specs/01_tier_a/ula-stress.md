# Binary Specification: `ula-stress` (Short Memory and CPU Checks)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-stress` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group / Mode** | `root:ula` `0750` |
| **Cgroup Slice** | `ula-worker.slice` (`CPUQuota=75%`, `MemoryHigh=512M`); `ula-worker.service` has `LimitMEMLOCK=256M` for `memory` |
| **Network Egress Policy** | None (socket creation denied) |
| **Tools** | `memtester`, `stress-ng`; if missing, `TOOL_MISSING` and the missing-tool rule ([ula-pkg-install §4.1](../03_tier_c/ula-pkg-install.md)) |
| **Status** | Implemented (2026-12-31) |

## 2. Purpose & Single Responsibility

Finds hardware that computes or stores wrong results: a quick look at a small part of the memory, and a check of each CPU core.

It is **not** a load test. It cannot show whether the computer overheats, whether its power supply is strong enough, or whether all of the memory is good (§6).

## 3. CLI

```bash
ula-stress memory [--mib <16..192>]
ula-stress cpu [--seconds <2..10>] [--first <0..1023>]
```

| Command | Runs | Approval |
| :--- | :--- | :--- |
| `memory` | `memtester <n>M 1`; default 128 MiB | Never |
| `cpu` | `stress-ng --cpu 1 --taskset <n> --cpu-method all --verify -t <s> --temp-path <private dir>`, for one core after the other; default 5 s each | Never |

- No other option reaches a tool. `stress-ng` has more than 300 stressors, among them ones that fill disks or exhaust the process table; only `cpu` is ever started.
- `cpu` tests at most 32 cores in one call, for at most 270 s, and names the command for the rest (`--first`).
- Exit codes: `0` finished, no error found; `1` errors found, not enough free memory, or the tool failed; `2` usage; `4` `TOOL_MISSING`, or the memory cannot be locked.

## 4. Output

```text
MEM_CHECK tested_mib=128 total_mib=15920 coverage=0.8% result=ok
CPU_CHECK cpu=0 seconds=5 result=ok
TOOL stress-ng: ...
CPU_CHECK cpu=1 seconds=5 result=FAILED
CPU_SUMMARY tested=2 failed=1 not_tested=0 left_out=0
```

- `result=ok` never appears without `coverage`. The AI must not report "the memory is fine" after a test of 1% of it.
- `result` is `ok`, `ERRORS` (memory), `FAILED` (core) or `not_tested`. `NOTE` lines say what the operator should do.
- `stress-ng` ends with the same status after a wrong result and after a crash, so a failed core comes with its last lines.
- `memtester`'s own output is not passed on: `memtester` writes 75 KB of progress characters for 64 MiB. Its exit status counts: `0` good, bit `0x02` or `0x04` memory errors, `0x01` could not start. Because it also reports success after testing less than asked (§6), the helper compares the size with `RLIMIT_MEMLOCK` first, and accepts `0` only if the output says that the memory was locked at full size.
- Memory errors that the hardware corrected, machine checks and throttling are already shown by `ula-crash-irq-diag --edac` and `ula-power-thermal --thermal`. The AI asks for them before and after a check. This helper does not repeat them.

## 5. Security Model

- Runs as `UID ula`, confined by `helpers/common/ula_tool.c`: no sockets, fixed environment, read-only except for a private temporary directory.
- The limits of the slice stay as they are, so a check cannot slow down the operator's programs much or use up the memory.
- `memory` refuses to start if less than the requested size plus 64 MiB is left below `MemoryHigh` (of any cgroup above it; unused file cache counts as free). Above that limit the kernel slows down every program in the slice, including the virtual desktop.
- One check at a time (a lock on the program's own file). Not part of `reproduce.sh`: it changes nothing.

## 6. Measured (Debian 13 VM with 2 CPUs and 4 GB, 2026-12-30)

The tools ran as `nobody` with the limits of `ula-worker.slice`.

| Question | Result |
| :--- | :--- |
| `memtester` with the worker's current limit for locked memory (8 MiB) | Asked for 64 MiB, it reduces the size until the lock succeeds and still ends with status 0. Only its output says so |
| With a higher limit | 64 MiB take 10 s. 448 MiB take 71 s |
| Memory already used in the slice on a real installation | 252 MiB, at most 292 MiB. About 220 MiB are left |
| `stress-ng` on both CPUs | 5,507 operations/s without limits, 2,072 within the slice: 38% |
| `stress-ng` on one chosen core | Stays on it, at 75% load |
| Inside `ula_tool_run` | Both work. `stress-ng` needs `--temp-path`, and complains that it cannot see `/sys/devices/system/cpu`, which does no harm |
| Timeout | `stress-ng` and all its processes are gone |
| `iperf3` as a user whose IP traffic is dropped, as for `UID ula` | No connection, not even to the same computer |

The finished helper, with a complete installation in the VM:

| Test | Result |
| :--- | :--- |
| Bits flipped in the memory of the running `memtester` | `result=ERRORS`, exit `1` |
| `memory --mib 192` | 32 s. `MemoryHigh` was never reached, and `ula-see` on the virtual desktop answered within 14 ms |
| 300 MiB used by another program of the slice | Not started, exit `1` |
| The `stress-ng` process of a core crashed | `result=FAILED`, exit `1` |
| The helper was killed | No tool is left running; an empty directory stays in `/tmp` |

Not checked: a CPU that really computes wrong results, faulty memory modules, more than 32 cores.

## 7. Left Out

- **Full load on all cores.** The slice allows 75% of one core, so heat and power problems do not show. It would need a second slice without that limit, always the operator's approval, and an automatic stop by temperature. A computer that crashes under load takes the operator's unsaved work with it. `stress-ng --cpu 0 --verify -t 10m` in the operator's own terminal does the same job, with them watching.
- **A complete memory test.** Memory that is in use cannot be tested by a running system. `memtest86+` tests all of it at boot.
- **`iperf3`.** It needs a second computer that runs the server, and the worker has no network. The alternatives are a hole in the egress firewall, or a program that parses network data running as `ulad`, which holds the secrets. Neither is worth a speed figure. The operator can run it directly.

## 8. Tests

- `tests/c/stress.c` (run by `tests/security_boundary_test.sh`): only a complete, locked test counts as `ok`; every exit status; the memory left by nested cgroups.
- `tests/milestone1_helpers_test.sh`: ranges, unknown options, `TOOL_MISSING`, and no result with too little locked memory.
