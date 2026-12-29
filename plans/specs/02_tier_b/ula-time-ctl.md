# Binary Specification: `ula-time-ctl` (RTC Status & Forward-Only Clock Recovery)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-time-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero direct internet egress (`--sync-ntp` queries `systemd-timesyncd` / `ulad` time hint over IPC/D-Bus) |

## 2. Purpose & Single Responsibility

Reads `/dev/rtc0` hardware clock state on older machines with dead CMOS CR2032 batteries (which boot at `1970-01-01` or `2009-01-01` and break every HTTPS TLS handshake and `apt`/`pacman` GPG signature check) and triggers NTP sync or steps the system clock **forward only** without `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_sys_time=ep` (drops all other capabilities). *Check before implementing:* opening `/dev/rtc0` may need a second capability or group, because `ula` cannot open it by default (`root:clock 0660` on Arch; check Debian).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only access strictly to `/dev/rtc0`, `/sys/class/rtc/rtc0`, `/etc/localtime`, `/run/ula/time-hint`, `/proc/sys/kernel/random/boot_id` and `/var/lib/systemd/timesync/clock`. (Landlock does not mediate `connect()`; `--sync-ntp` reaches `systemd-timesyncd` over `/run/dbus/system_bus_socket`, `AF_UNIX` only.)
- **`seccomp-bpf` Policy**: Permits `clock_settime(CLOCK_REALTIME)` (clock id checked), and `ioctl` only with `RTC_RD_TIME`; **denies** `RTC_SET_TIME`, `settimeofday`, `adjtimex`/`clock_adjtime`, `execve`, and all internet sockets (`AF_INET`/`AF_INET6`).
- **What the kernel cannot check**: the new time is a `struct timespec` passed by pointer, so forward-only and the ±300 s bound (section 5) are enforced by the helper's code, not by seccomp. The attack surface is kept to two parsed inputs (one timestamp argument, the `ulad`-owned hint file); polkit separately denies `timedate1.set-time`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-time-ctl --rtc-status
ula-time-ctl --sync-ntp
ula-time-ctl --step-forward <unix-epoch-or-rfc3339>   # must match the bound in section 5
ula-time-ctl --step-to-floor                         # no hint: step to the known-good floor
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Strict Forward-Only Time Monotonicity**: **Unconditionally rejects** backward steps (`target_epoch <= current_epoch`, exit `3`) so `ula` can never roll back clocks to bypass expired TLS/GPG certificates or forge audit log timestamps.
- **Bounded Forward Steps (no free choice of the future)**: a forward step cannot be undone by this helper, so stepping to an arbitrary future date (expiring every certificate, breaking TOTP, cron, log order) would be irreversible. The target must therefore come from a reference `ula` cannot forge:
  1. **Trusted time hint**: `/run/ula/time-hint` (owned by `ulad`, mode `0644`; `ula` cannot write it), one `key=value` per line: `epoch` (Unix seconds), `boottime` (the `CLOCK_BOOTTIME` reading when it was taken, seconds with three decimals), `boot_id` and `source` (host name). `ulad` writes it (implemented: `internal/timehint`) from the `Date` header of every certificate-verified HTTPS response of the LLM backend, if the host is the configured one, the response is not from a cache (`Age`), and the time lies within the certificate's validity. So there is none with a plain-HTTP or CLI backend, or while the clock is so wrong that certificates fail; then the floor (2.) comes first. A hint whose `boot_id` is not the running kernel's is ignored. The helper computes `expected = epoch + (boottime_now - boottime_at_hint)` and accepts a target only within **±300 s** of `expected`.
  2. **No valid hint**: the helper may only step to the **floor**, the later of its compile-time epoch and the mtime of `/var/lib/systemd/timesync/clock` (the same floor `systemd-timesyncd` uses), and only when the clock is below it. That is enough for TLS to work again so `--sync-ntp` or the hint can finish the job.
  Any other target is rejected with exit `3`.
## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `TIME_OK rtc="2009-01-01T00:00:14Z" sys_before="2009-01-01T00:00:18Z" sys_after="2026-11-18T18:20:00Z"`
- **Exit Codes**: `0` OK, `1` RTC/NTP sync failed, `2` invalid timestamp format, `3` attempted backward clock jump rejected, `4` missing `cap_sys_time` or `/dev/rtc0`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-time-ctl` (`cap_sys_time=ep` + forward-only check + Landlock) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-time-ctl` helper (`cmd /usr/local/libexec/ula/ula-time-ctl`), which validates the forward-only step against an NTP source and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule before `ntpdate` / `rdate` (a raw rule could set any time) |
| **macOS** | Broker verb `time-sync` (`ula-tierc-broker`, root, no approval; fixed argv, output parsed and capped like Linux): `sntp -sS <configured server>` with the forward-only step cap checked in the verb, as on Linux (setting the clock needs root) |
| **Windows** | Verb on the Tier B service `ula-tierb-svc` (its own virtual account holds `SeSystemtimePrivilege`; the `ula` token does not): `w32tm /resync`, or a forward step checked in the verb against the same cap as Linux. The privilege itself cannot be limited to forward steps; see `plans/CROSS_PLATFORM_PLAN.md` §4.9 |

## 8. Verification & Security Test Cases

1. **Backward Jump Rejection Test**: Run `ula-time-ctl --step-forward 946684800` (year 2000); verify immediate exit `3` and untouched system clock.
2. **Forward-Cap Test**: With no `/run/ula/time-hint`, run `ula-time-ctl --step-forward 4102444800` (year 2100) from a correct clock; verify exit `3`. With a hint, verify a target 301 s past `expected` exits `3` and a target 60 s past it succeeds. A hint file writable by `ula` or from a previous boot must be ignored.
3. **Dead-CMOS Recovery Test**: Inside an isolated test namespace/VM with clock set to `2009-01-01` and no hint, run `--step-to-floor`, then (once `ulad` has written a hint) `--step-forward` to the hinted time; confirm `apt-get update` TLS/GPG verification subsequently succeeds.
