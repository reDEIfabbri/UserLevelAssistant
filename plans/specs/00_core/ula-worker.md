# Binary Specification: `ula-worker` (Isolated Worker Executor & `:99` X11 Owner)

> **Parent Architecture**: [ARCHITECTURE.md](../../../ARCHITECTURE.md#2-components) | [PRIVILEGE_TIERS.md](../../../PRIVILEGE_TIERS.md#L14-L34) | [os_configs_and_policies.md](../04_system_and_deploy/os_configs_and_policies.md#L52-L60)

---

## 1. Identity & Security Envelope

| Attribute | Specification |
| :--- | :--- |
| **Binary Path** | `/usr/local/sbin/ula-worker` |
| **Package / Tier** | Core Control Plane (`00_core/`, static `Go` binary, `CGO_ENABLED=0`) |
| **Owner & Mode** | `root:root` `0755` |
| **Runtime Identity** | `UID ula`, `GID ula` (Supplementary: `rfkill` only — zero `video`/`audio`/`render`, zero `ula-net`, zero `ula-operator`) |
| **Cgroup Slice** | `ula.slice/ula-worker.slice` (`ula-worker.service`; systemd treats `-` as slice hierarchy) |
| **Network Egress Policy** | Zero worker-initiated IPv4/IPv6 egress of any protocol (`90-ula-egress.nft` permits loopback `sport 5900` VNC replies, loopback X11 `:6099`, on-link TTL-1 ICMP and `AF_UNIX` IPC sockets only) |

## 2. Purpose & Responsibilities

`ula-worker` isolates helper execution and `:99` X11 session ownership away from `ulad` (`UID ulad`, `NoNewPrivileges=yes`, `ProtectHome=yes`):

1. **Virtual Display `:99` Lifecycle Ownership (`--x11-session`)**:
   - Invokes `/usr/local/libexec/ula/ula-x11-session start --run-dir <x11-run-dir>` inside `ExecStart=`'s own cgroup (preventing `systemd` `ExecStartPre=` cgroup cleanup from killing forked `Xvfb`, `i3`, `xterm`, `ula-x11-panel.py`, or `x11vnc`).
   - Stops the X11 session cleanly on `SIGINT`/`SIGTERM` via `ula-x11-session stop --run-dir <x11-run-dir>` (backed by `ExecStopPost=` in `ula-worker.service`).
   - Reads the X access list with the session's cookie after the start and every 5 s (`internal/x11`). If anyone but its own user may connect without the cookie, or the list cannot be read after the start, it stops the desktop, logs `SECURITY: ...` and keeps running helpers that need no display. This catches mistakes such as `xhost +` in a start-up file, not a hostile process with the same UID.
2. **Authenticated Job Long-Polling Over `AF_UNIX`**:
   - Polls `/run/ula/worker.sock` (`GET http://unix/v1/jobs/next`, `35s` client timeout) authenticated by `ulad` via kernel `SO_PEERCRED` (`UID ula` / `root` only) and posts results to `POST http://unix/v1/jobs/result`.
   - Allows only explicitly allowlisted single-purpose helper basenames under `/usr/local/libexec/ula/` (`ula-*`).
3. **Zero-Root Tier A/B Dispatch (no Tier C elevation)**:
   - Executes Tier A/B helpers directly as `UID ula` (`0750 root:ula` + file `setcap` / `2750` `setgid` + ACL).
   - Never elevates: `UID ula` has no `sudo` rights. In production, `ulad` sends Tier C jobs to `ula-tierc-broker` (root, `UID ulad`-only) instead of the worker; the worker only runs Tier C helpers unprivileged against test/dev fake `/etc` roots.
4. **Environment Sanitization & `tmux` Narration**:
   - Strips `ULA_VAULT_PATH=`, `LD_PRELOAD=`, and `LD_LIBRARY_PATH=` from per-job environments before `exec` (`sanitizeWorkerEnv`), supplying a safe default `PATH`.
   - Narrates sanitized job execution status to `tmux -S <x11-run-dir>/tmux.sock` and refreshes `<x11-run-dir>/tmux-pane.txt` for `ula-see --pane`.

## 3. CLI Flags & Configuration

```text
ula-worker [--sock /run/ula/worker.sock] [--libexec-dir /usr/local/libexec/ula]
           [--x11-run-dir /run/ula/x11] [--x11-session /usr/local/libexec/ula/ula-x11-session]
           [--use-sudo]
```

- Environment defaults: `ULA_WORKER_SOCK`, `ULA_LIBEXEC_DIR`, `ULA_RUN_DIR`, `ULA_X11_SESSION`, `ULA_WORKER_USE_SUDO`.

## 4. Security Boundaries

- **No Vault or Network Access**: Cannot read `/var/lib/ula/secrets.vault` (`0600 ulad`), `/var/lib/ula-net/*` (`0700 ulad:ula-net`), or `/run/ula/operator.sock` (`0660 root:ula-operator`).
- **Basename & Allowlist Enforcement**: Rejects unallowlisted tool names or path-traversal attempts with `POLICY_DENY` (`exit_code = 3`).
- **Timeout Guard**: Clamps per-job execution timeouts to `20s` default (max `120s`).

## 5. Exit Codes & Logging

- **Exit Codes**: `0` clean shutdown on `SIGINT`/`SIGTERM`, `1` fatal `--x11-session start` failure.
- Emits concise lifecycle logs (`ula-worker started`, `x11-session start`, `ula-worker exiting cleanly`) to `journald` / `stderr`.

## 6. Cross-Platform PAL Mapping

| OS | Isolated Worker Process & IPC | Tier A/B & Tier C Dispatch |
| :--- | :--- | :--- |
| **Linux** | `UID ula` under `ula-worker.service` (`ula-worker.slice`), polling `/run/ula/worker.sock` | Direct `exec` (`0750`/`2750` + `setcap`); Tier C runs via `ula-tierc-broker`, never from the worker |
| **FreeBSD / OpenBSD** | `UID ula` `rc.d` daemon `ula_worker`, polling `/var/run/ula/worker.sock` | Direct Capsicum/`pledge` helper `exec` (Tier B `doas` rules only with pinned `args` or a ULA helper); Tier C runs via `ula-tierc-broker` (`rc.d`, `UID ulad` only), never from the worker |
| **macOS** | Hidden `ula` `launchd` agent + XQuartz/`:99` ownership | Direct `:99` helpers; Tier C runs via the root `launchd` broker (`UID ulad` only), never from the worker; no `sudoers` entry for `ula` |
| **Windows** | Non-admin `ula` session runner polling ACL Named Pipe | Non-admin Tier A/B; Tier C via the `ulad-svc` 8-verb Named Pipe, which only the `ulad` service account may open |
