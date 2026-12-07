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

- **Capability**: `cap_sys_time=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only access strictly to `/dev/rtc0`, `/sys/class/rtc/rtc0`, `/run/dbus/system_bus_socket`, and `/etc/localtime`.
- **`seccomp-bpf` Policy**: Permits `clock_settime`/`settimeofday` and RTC read ioctls (`RTC_RD_TIME`); **blocks** `RTC_SET_TIME` arbitrary backward writes, `execve`, and all internet sockets (`AF_INET`/`AF_INET6`).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-time-ctl --rtc-status
ula-time-ctl --sync-ntp
ula-time-ctl --step-forward <unix-epoch-or-rfc3339>
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Strict Forward-Only Time Monotonicity**: Compares `target_epoch` against `clock_gettime(CLOCK_REALTIME)` AND compile-time/last-known minimum epoch floor; **unconditionally rejects** backward time steps (`target_epoch <= current_epoch`) or jumps past reasonable bounds so `ula` can never roll back clocks to bypass expired TLS/GPG certificates or forge audit log timestamps.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `TIME_OK rtc="2009-01-01T00:00:14Z" sys_before="2009-01-01T00:00:18Z" sys_after="2026-11-18T18:20:00Z"`
- **Exit Codes**: `0` OK, `1` RTC/NTP sync failed, `2` invalid timestamp format, `3` attempted backward clock jump rejected, `4` missing `cap_sys_time` or `/dev/rtc0`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-time-ctl` (`cap_sys_time=ep` + forward-only check + Landlock) |
| **FreeBSD / OpenBSD** | Narrow `doas` wrapper for `ntpdate` / `rdate` (forward-only verified) |
| **macOS** | `sntp -sS` / `systemsetup` time-sync XPC helper (forward-only validated) |
| **Windows** | Non-admin `SeSystemtimePrivilege` / `w32tm /resync` with forward-only `SetSystemTime` validation |

## 8. Verification & Security Test Cases

1. **Backward Jump Rejection Test**: Run `ula-time-ctl --step-forward 946684800` (year 2000); verify immediate exit `3` and untouched system clock.
2. **Dead-CMOS Recovery Test**: Inside an isolated test namespace/VM with clock set to `2009-01-01`, step forward to `2026-11-18`; confirm `apt-get update` TLS/GPG verification subsequently succeeds.
