# Binary Specification: `ula-journal` (Filtered System Journal Reader)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-journal` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped `setgid`** |
| **Owner : Group** | `root:systemd-journal` |
| **Mode & POSIX ACL** | `2750` + `setfacl -m u:ula:rx` *(zero direct `systemd-journal` group membership for `ula`)* |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Allows `ula` to read daemon/service and kernel logs (`NetworkManager`, `bluetooth`, `pipewire`, `nginx`, `postgresql`) via `libsystemd` (`sd_journal_*`) to diagnose service crashes—while replacing raw `adm`/`systemd-journal` group access with strict filtering that excludes authentication, `sudo`, `ulad`, and human user session logs.

## 3. Privilege & Kernel Self-Confinement Contract

- **Mechanism**: Executes with `egid == systemd-journal` (`2750` + `u:ula:rx` ACL inside `0750 root:ula` directory) and drops `euid`/`ruid` privileges (`PR_SET_NO_NEW_PRIVS`).
- **Landlock LSM**: Read-only access limited strictly to `/var/log/journal`, `/run/log/journal`, `/etc/machine-id`, and `/etc/localtime`.
- **`seccomp-bpf` Policy**: Permits read-only journal access; blocks `execve`, all network sockets, and all file write/delete syscalls.

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2026-12-14):** reads the newest matching lines of the text syslog (`/var/log/syslog` or `/var/log/messages`) or `--input-file`. Reading the binary systemd journal is not implemented: on journald-only hosts it exits `4`, as do `--boot`, `--since` and `--priority`.

```text
ula-journal --unit <unit-name> [--since "<ts>"] [--lines <1..200>] [--priority emerg..info]
ula-journal --kernel [--boot <0|-1>] [--lines <1..200>]
```

- `--unit` validates against `^[A-Za-z0-9@._:-]+$` and checks against the security/auth unit denylist before attaching `sd_journal_add_match`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mandatory Disjunction Filter Injected Before User Filters**: Hard-excludes:
  - `SYSLOG_FACILITY=4` (`auth`) and `SYSLOG_FACILITY=10` (`authpriv`),
  - `_COMM=sshd`, `sudo`, `su`, `polkitd`, `login`, `passwd`, `chpasswd`, `ulad`,
  - `_SYSTEMD_UNIT=ulad.service`, `sshd.service`, `polkit.service`, `systemd-logind.service`,
  - Any entry matching `_UID` of non-system human desktop users (`UID >= 1000` except `UID ula`).
- **Layer 3 DLP Scrubber**: Streams stdout through `ulad`'s DLP automaton before returning lines to LLM context.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `[ts] <unit|kernel> <prio>: <message>` (auto-sliced if `> 30` lines into `step-N.log`).
- **Exit Codes**: `0` OK, `1` no matching entries, `2` invalid flags/unit pattern, `3` attempted query of denied unit (`sshd`/`ulad`/`authpriv`), `4` `systemd-journald` binary logs unavailable.
- Read-only diagnostic tool; never modifies `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Filtered Log Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-journal` (`2750 root:systemd-journal` + ACL + `sd_journal` filter) |
| **FreeBSD / OpenBSD** | Filtered `/var/log/messages` / `daemon.log` reader (strictly excluding `auth.log`/`security`) |
| **macOS** | As `ula`, no privilege: `log show --predicate` excluding `com.apple.Authorization`/`sshd`/`sudo` subsystems |
| **Windows** | As `ula`, no privilege: Event Log reader for the `Application` and `System` channels (`Security` needs administrators or Event Log Readers; `ula` is in neither) |

## 8. Verification & Security Test Cases

1. **Auth Log Exclusion Test**: Trigger a failed `sudo` or `ssh` login and query `ula-journal --unit sshd` and `ula-journal --kernel`; verify `--unit sshd` returns exit `3` and auth/sudo messages never appear.
2. **No Direct Group Membership Test**: Run `id ula` and verify `systemd-journal` and `adm` are absent, and `cat /var/log/auth.log` returns `EACCES`.
3. **Service Crash Trace Test**: Intentionally misconfigure a test service (`nginx`), restart via `ula-svc`, and verify `ula-journal --unit nginx` outputs the exact syntax error line.
