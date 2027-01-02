# Binary Specification: `ula` (Operator CLI Client & Root Vault Utility)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/bin/ula` *(static Go or Rust binary)* |
| **Privilege Tier** | **Core Operator Client** *(Unprivileged IPC client for admins; root-invoked for `secret` / `auth` management)* |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0755` *(access gated at `/run/ula/operator.sock` `0660 root:ula-operator`)* |
| **Cgroup Slice** | Caller's human user session slice *(never `ula-worker.slice`)* |
| **Network Egress Policy** | Local Unix socket IPC only (`ask`/`status`/`logs`/`approve`/`export`/`pref`); OAuth device-code HTTPS flow only during an explicit `ula auth login` (operator group, no `sudo` needed) |

## 2. Purpose & Single Responsibility

`ula` is the operator-facing CLI used by the human administrator from any local console, SSH session, or headless TTY to submit asynchronous tasks, inspect logs, approve gated high-risk actions, export reproducible setup scripts, manage learned quirks, and configure blind secrets or OAuth device credentials as `root`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Socket Access Separation**: Connects to `/run/ula/operator.sock` (`0660 root:ula-operator`). Because `UID ula` is excluded from group `ula-operator`, the AI worker can never invoke `ula approve`, `ula pref approve`, or `ula secret`.
- **Secret Subcommands (`secret`, `auth`)**: Send values to `ulad` over `operator.sock` (`ula-operator` group, `SO_PEERCRED`); `ulad` is the only writer of `/var/lib/ula/secrets.vault` (`0600 ulad`). `--vault-file` edits a vault file directly only for offline use while `ulad` is stopped.
- **No Shell Escalation**: Does not execute shell commands on behalf of callers; `ask` transmits sanitized UTF-8 task text over IPC.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula ask "<task-prompt>" [--wait]
ula status [<task-id>] [--json]
ula logs [-f] <task-id>
ula fetch-log [-n <count>] [<task-id>] [--json]
ula approve <task-id> [--deny]
ula rollback <task-id>
ula export <task-id> [--out <path.tar.gz> | --out -] [--with-prompts]
ula prompts <task-id> [--json]
ula pref <list|set> [<key> <value>]
ula token
ula secret <set|list|rm> <name> [value|--stdin] [--vault-file <path>] [--pid <ulad-pid>]
ula auth login <provider> [--device-url <url>] [--token-url <url>] [--client-id <id>] [--scope <s>] [--vault-file <path>] [--pid <ulad-pid>]
```

- **Option Placement**: global (`--json`, `--sock`) and command options may appear anywhere; `--` ends option parsing; unknown options exit `2` instead of becoming goal text.
- **Secret Name Validation & Live Reload**: Secret identifiers match `[A-Za-z0-9_.-]{1,64}` strictly; `ula secret set --stdin --vault-file ...` writes mode `0600` atomically without echoing values into argv or stdout and signals `ulad` via `SIGHUP` to rebuild the DLP scrubber immediately. `ula auth login` runs RFC 8628 device-code flow and stores issued tokens directly into vault without printing token bytes.

## 5. Hardcoded Safety Denylists & Boundaries

- **`ula secret list` Output**: Prints **only** secret names—never secret values, even when run as root. (The vault stores no descriptions or timestamps.)
- **No Self-Approval**: Returns exit code `3` if invoked by `UID ula` (even if an attacker copies the binary).
- **Safe Export**: the bundle is built and DLP-scrubbed by `ulad` (`reproduce.sh` keeps only `{{ULA_SECRET:<name>}}` handles) and streamed over `operator.sock`; the CLI writes it as the operator (mode `0600`, never overwriting). `ulad` never writes a bundle to a caller-chosen path.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Headless Terminal Output**: `ula logs [-f] <task-id>` streams human-readable, DLP-scrubbed steps from `/var/log/ula/tasks/<task-id>/session.log` over `operator.sock` so no desktop session is needed.
- **Exit Codes**: `0` success, `1` task/daemon error, `2` CLI syntax/name validation error, `3` unauthorized caller (`UID ula` or missing `ula-operator`/`root`), `4` `ulad` daemon offline (`/run/ula/operator.sock` missing).

## 7. Cross-Platform PAL Mapping

| OS | IPC Endpoint & Vault Mechanism |
| :--- | :--- |
| **Linux** | `/run/ula/operator.sock` (`0660 root:ula-operator`), `/var/lib/ula/secrets.vault` (`0600 ulad`, written by `ulad`) |
| **FreeBSD / OpenBSD** | `/var/run/ula/operator.sock` (`0660 root:ula-operator`), `/usr/local/etc/ula/secrets.vault` |
| **macOS** | `/var/run/ula/operator.sock` (group `ula-operator`), one `0600 _ulad` vault file (plaintext, as on Linux) |
| **Windows** | `\\.\pipe\ula-operator` (DACL: local group `ula-operators` + token check, like the Linux `ula-operator` group), vault file ACL'd to SYSTEM + `NT SERVICE\ulad` (machine-scope DPAPI is decryptable by every local process, so it is not described as protection) |

## 8. Verification & Security Test Cases

1. **Operator Separation Test**: Run `sudo -u ula ula approve task-001`; verify connection to `/run/ula/operator.sock` is denied (`EACCES`) and exits `3`.
2. **Blind Secret Storage Test**: Run `sudo ula secret set wifi_psk`, type `SuperSecret123!`, then run `ula secret list` and `sudo ula secret list`; confirm `SuperSecret123!` never appears in stdout, shell history, or `ulad` logs.
3. **Export Determinism Test**: Run `ula export task-001 --out - | tar xOzf - task-001/reproduce.sh > out.sh && sh -n out.sh`; confirm valid POSIX shell syntax containing `{{ULA_SECRET:wifi_psk}}`.
