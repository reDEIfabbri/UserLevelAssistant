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

**Implementation status (T89):** reads the systemd journal through `libsystemd`. Without one, it reads the newest matching lines of the text syslog (`/var/log/syslog` or `/var/log/messages`), as for `--input-file`; `--boot`, `--since` and `--priority` then exit `4`.

```text
ula-journal --unit <unit-name> [--since "<ts>"] [--lines <1..200>] [--priority emerg..info]
ula-journal --kernel [--boot <0|-1>] [--lines <1..200>]
```

- `--unit` validates against `^[A-Za-z0-9@._:-]+$` and checks against the security/auth unit denylist before attaching `sd_journal_add_match`.

### 4.1 Reading the systemd journal

Most systems log only to the systemd journal. Without it, ULA sees **that** a service failed, but not **why**.

**No new permission is needed.** The installer already gives the helper the group `systemd-journal` (`2750`, ACL `u:ula:rx`), as section 1 says. `ula` itself stays outside the group.

**How:** `dlopen("libsystemd.so.0")` before the sandbox, as `ula-see` does for X11. No new build dependency: a system with a journal has the library. Without it: exit `4`. The text logs stay as a fallback.

Measured on 2027-01-02 with systemd 262 (Arch Linux), with the sandbox of section 3:

| Libraries | Result |
| :--- | :--- |
| `libsystemd` only | 12 of 5034 messages **unreadable**: libsystemd loads the decompressor only when it meets a compressed (long) message, and Landlock then refuses the file |
| Also `libzstd.so.1`, `liblz4.so.1`, `liblzma.so.5`, if present, before the sandbox | All readable |

So the helper loads them first. If a message still cannot be read, it prints `[message could not be read]`; it must never leave one out silently. Also tested on Debian with systemd 257, as the user `ula` with the group of the helper.

**What `--unit X` returns:**

| Entries | Match | Example |
| :--- | :--- | :--- |
| Of the service | `_SYSTEMD_UNIT=X` | `nginx: [emerg] unknown directive` |
| Of systemd about it | `UNIT=X` and `_PID=1` | `Main process exited, code=exited, status=1/FAILURE` |
| Of a crash | `COREDUMP_UNIT=X` and `_SYSTEMD_UNIT=systemd-coredump@*`; message only, without the memory dump | `Process 812 (nginx) dumped core` |

Any process may write the fields **without** an underscore, so those count only together with a field that journald sets itself (`_PID`, `_SYSTEMD_UNIT`).

**Filters**, checked for each entry after the match, so that no option can switch them off:

- Section 5 applies: no `auth` or `authpriv`, no excluded programs, no people (`_UID` of 1000 or more, except `ula`, systemd's dynamic users 61184 to 65519, and `nobody`). So the lines of a **service that runs as a normal user** are missing too; systemd's messages about it are there. The last line of the output always says so.
- Units of sessions are refused: `user@*`, `user-*`, `session-*`, scopes and slices.
- Kernel messages of the audit system, which name logins.
- Only the system's journal files (`SD_JOURNAL_SYSTEM`), this computer's only.
- Protected units (`ssh`, `polkit`, `ulad` and others): **only systemd's own messages about them**, for example that `ssh.service` failed with status 255. Never their own lines, which name users and addresses. In text logs, which cannot tell who wrote a line, they are refused completely.
- Control characters are removed, and a message is cut after 1000 characters.
- `ulad` removes known secrets, as from every output. **A password that a service writes to its log in an unknown form is not recognised.**

**Options:** `--boot 0|-1` (default `0`, or all boots with `--since`), `--since` (`YYYY-MM-DD HH:MM` in local time, `-30min` or `-2h`), `--priority` (this level and more severe), `--lines` (newest entries, default 50).

**Limits:** it stops after 100,000 entries or 10 seconds and says so.

### 4.2 `ula-svc status` for protected units

`ula-svc status ssh.service` changes nothing, so it is allowed. It shows a fixed list of states (loaded, active, result, exit status, times), not the process list of `systemctl status`, which names the people who are logged in. `start`, `stop`, `restart` and `reload` stay refused. The boundary, polkit, does not change.

### 4.3 Decided by the operator (2027-01-02)

The helper reads the journal with these filters, although what services log then reaches the AI model. The status of protected units, and systemd's messages about them, may be shown.

### 4.4 Tests on a real system

They need root and systemd, so they are done by hand in a VM:

- A service that fails with a message: the message and systemd's line are there.
- A long (compressed) message is complete.
- A failed login over SSH and a failed `sudo` never appear, neither with `--unit ssh.service` nor with `--kernel`.
- An entry with a forged `UNIT=` from another process does not appear.
- `ula` cannot open the journal files itself.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mandatory Disjunction Filter Injected Before User Filters**: Hard-excludes:
  - `SYSLOG_FACILITY=4` (`auth`) and `SYSLOG_FACILITY=10` (`authpriv`),
  - `_COMM=sshd`, `sudo`, `su`, `polkitd`, `login`, `passwd`, `chpasswd`, `ulad`,
  - `_SYSTEMD_UNIT=ulad.service`, `sshd.service`, `polkit.service`, `systemd-logind.service`,
  - Any entry matching `_UID` of non-system human desktop users (`UID >= 1000` except `UID ula`).
- **Layer 3 DLP Scrubber**: Streams stdout through `ulad`'s DLP automaton before returning lines to LLM context.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `[ts] <program|kernel> <prio>: <message>`, oldest first, then `JOURNAL_OK source=journal scope=... emitted=N hidden=N` (auto-sliced if `> 30` lines into `step-N.log`).
- **Exit Codes**: `0` OK, `1` the journal cannot be searched (no matching entry is `0` with `emitted=0`), `2` invalid flags/unit pattern, `3` attempted query of denied unit (`sshd`/`ulad`/`authpriv`), `4` `systemd-journald` binary logs unavailable.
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
