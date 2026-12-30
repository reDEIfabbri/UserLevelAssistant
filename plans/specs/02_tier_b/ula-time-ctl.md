# Binary Specification: `ula-time-ctl` (RTC Status & Forward-Only Clock Recovery)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-time-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access, no sockets at all |
| **Status** | Implemented (Milestone 3). Changed 2026-12-30 after measurements; see §3. |

## 2. Purpose & Single Responsibility

Shows the system and hardware clocks, and helps older machines with an empty CMOS battery (which boot in 1970 or 2009 and break every HTTPS handshake and `apt`/`pacman` signature check) by stepping the system clock **forward only**, without `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_time=p` (permitted, not effective), all others dropped; `--rtc-status` drops this one too. It is enough: `/dev/rtc0` is `root 0600` on Debian and `root:clock 0660` on Arch, but the kernel offers the same time world-readable in `/sys/class/rtc/rtcN/since_epoch`.
- **Landlock LSM**: read-only `/sys/class/rtc`, `/sys/devices`, and the single files `/run/ula/time-hint`, `/proc/sys/kernel/random/boot_id`, `/var/lib/systemd/timesync/clock` and `/etc/adjtime` (whether the hardware clock runs in local time).
- **`seccomp-bpf` Policy**: no sockets, `execve` or `ptrace`, files read-only. Before a step an allowlist follows: `clock_settime(CLOCK_REALTIME)`, `clock_gettime`, `write`, `exit_group`. So no `adjtimex`, no `settimeofday`, no `ioctl` (`RTC_SET_TIME`).
- **What the kernel cannot check**: the new time is a `struct timespec` passed by pointer. That it is later than now and one of the two trusted times (section 5) is ensured by one function, `decide()`, which the tests cover.
- **No `--sync-ntp`**: planned earlier, left out. `ula-svc restart systemd-timesyncd.service` (or `chronyd.service`) does it, so this helper needs no D-Bus access.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-time-ctl --rtc-status
ula-time-ctl --step-forward <unix-epoch-or-rfc3339>   # must match the bound in section 5
ula-time-ctl --step-to-floor                         # no hint: step to the known-good floor
```

RFC 3339 without fractions of a second, with `Z` or an offset. Dates that do not exist are refused.

## 5. Hardcoded Safety Denylists & Boundaries

- **Strict Forward-Only Time Monotonicity**: **Unconditionally rejects** backward steps (`target_epoch <= current_epoch`, exit `3`) so `ula` can never roll back clocks to bypass expired TLS/GPG certificates or forge audit log timestamps.
- **Bounded Forward Steps (no free choice of the future)**: a forward step cannot be undone by this helper, so stepping to an arbitrary future date (expiring every certificate, breaking TOTP, cron, log order) would be irreversible. The target must therefore come from a reference `ula` cannot forge:
  1. **Trusted time hint**: `/run/ula/time-hint` (owned by `ulad`, mode `0644`; `ula` cannot write it), one `key=value` per line: `epoch` (Unix seconds), `boottime` (the `CLOCK_BOOTTIME` reading when it was taken, seconds with three decimals), `boot_id` and `source` (host name). `ulad` writes it (implemented: `internal/timehint`) from the `Date` header of every certificate-verified HTTPS response of the LLM backend, if the host is the configured one, the response is not from a cache (`Age`), and the time lies within the certificate's validity. So there is none with a plain-HTTP or CLI backend, or while the clock is so wrong that certificates fail; then the floor (2.) comes first. A hint whose `boot_id` is not the running kernel's is ignored. The helper computes `expected = epoch + (boottime_now - boottime_at_hint)` and accepts a target only within **±300 s** of `expected`. The clock is then set to `expected`, **not to the target**: the argument only confirms which time the caller means. A hint more than 300 s before the floor is ignored. The file and its directory must have the same owner (or root), not the caller, and must not be writable for a group or others.
  2. **No valid hint**: the helper may only step to the **floor**, the later of its compile time (minus one day, for time zones) and the mtime of `/var/lib/systemd/timesync/clock` (the same floor `systemd-timesyncd` uses), and only when the clock is below it. That is enough for TLS to work again so `--sync-ntp` or the hint can finish the job.
  Any other target is rejected with exit `3`.
- **Network time wins**: while the kernel reports a synchronised clock, `--step-forward` is refused.
- **The hardware clock is never set**: the kernel copies the system time to it once network time is synchronised.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

```text
TIME sys="2009-01-01T00:00:00Z" network_time=no floor="2026-12-30T00:37:39Z" trusted="none"
RTC device=rtc0 name=rtc_cmos time="2009-01-01T00:00:00Z" zone=utc ahead_s=0
NOTE the hardware clock is behind the floor: its battery is probably empty
NEXT ula-time-ctl --step-to-floor
TIME_OK changed=yes source=floor sys_before="2009-01-01T00:00:00Z" sys_after="2026-12-30T00:37:39Z"
```

- **Exit Codes**: `0` OK (also when no step was needed: `changed=no`), `2` invalid arguments, `3` backward, too far from the trusted time, no trusted time, or network time keeps the clock, `4` missing `cap_sys_time` (containers).
- Not part of `reproduce.sh`: the right time is another one there.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-time-ctl` (`cap_sys_time=p` + forward-only check + Landlock) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-time-ctl` helper (`cmd /usr/local/libexec/ula/ula-time-ctl`), which validates the forward-only step against an NTP source and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule before `ntpdate` / `rdate` (a raw rule could set any time) |
| **macOS** | Broker verb `time-sync` (`ula-tierc-broker`, root, no approval; fixed argv, output parsed and capped like Linux): `sntp -sS <configured server>` with the forward-only step cap checked in the verb, as on Linux (setting the clock needs root) |
| **Windows** | Verb on the Tier B service `ula-tierb-svc` (its own virtual account holds `SeSystemtimePrivilege`; the `ula` token does not): `w32tm /resync`, or a forward step checked in the verb against the same cap as Linux. The privilege itself cannot be limited to forward steps; see `plans/CROSS_PLATFORM_PLAN.md` §4.9 |

## 8. Verification & Security Test Cases

`tests/c/time_ctl.c` (run by `tests/security_boundary_test.sh`) sets no clock:

1. **`decide()`**: each rule of section 5, and a million random cases in which a step is only ever forward and only to the hint or the floor.
2. **Hints that prove nothing**: another boot, malformed or repeated fields, older than the floor; files that belong to the caller, are writable for others, or are links or pipes.
3. **The last filter**: another clock, `settimeofday`, `adjtimex`, `openat` and `ioctl` kill the process.

Checked in the VM (clock set to 2009, as `ula`): step to the floor, then `ula-svc restart systemd-timesyncd.service` brought the right time; with a hint, 301 s off was refused and 60 s off set the clock to the hinted time; hints of another boot, owned by `ula`, or world-writable were ignored. Not checked: a machine with an empty battery, and a hint written by `ulad` from a real LLM backend.
