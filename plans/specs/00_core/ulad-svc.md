# Binary Specification: `ulad-svc` (Windows / macOS Elevated Tier C RPC Broker)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `C:\Program Files\UserLevelAssistant\ulad-svc.exe` *(Windows)* / `/Library/PrivilegedHelperTools/org.ula.tierc` *(macOS `launchd` XPC helper)* |
| **Privilege Tier** | **Tier C Cross-Platform Elevated Broker** |
| **Owner : Group** | `NT AUTHORITY\SYSTEM` *(Windows Service)* / `root:wheel` `0544` *(macOS XPC)* |
| **Mode & ACL** | Windows Named Pipe `\\.\pipe\ula-tier-c` SDDL restricted strictly to `SYSTEM` and the `ulad` service account (`NT SERVICE\ulad`); the `ula` worker account has no access |
| **Cgroup / Job Object** | Windows Job Object with zero outbound network firewall rule mirroring `ula-worker.slice` |
| **Network Egress Policy** | Zero outbound internet egress; local IPC only |

## 2. Purpose & Single Responsibility

`ulad-svc` provides passwordless, UAC-free execution of **only** the 8 discrete Tier C administrative verbs on Windows (and macOS XPC counterpart) without exposing an interactive elevated `cmd.exe`, `powershell.exe`, or `bash` shell to the `ula` AI worker. Like Linux `ula-tierc-broker`, it takes jobs from `ulad` alone: if the worker could call it, the AI would skip the operator approval gate in `ulad`.

## 3. Privilege & Self-Confinement Contract

- **Strict RPC Verb Dispatch**: Never executes arbitrary command lines. Accepts a length-prefixed, protobuf/JSON-schema-validated RPC request containing strictly `{ "verb": <enum>, "args": <typed_struct> }` over `\\.\pipe\ula-tier-c` (or macOS XPC Mach service).
- **Caller Identity Verification**: Inspects Named Pipe client token (`ImpersonateNamedPipeClient` / `GetNamedPipeClientProcessId`) or macOS XPC `audit_token_t` to accept calls strictly from the `ulad` service; calls from the `ula` worker user are refused.
- **No Interactive Desktop / UAC Bypass**: Runs inside Session 0 as a non-interactive Windows Service (`LocalSystem`) or `launchd` daemon—never prompting a logged-in human with UAC/OS authorization dialogs.

## 4. CLI Synopsis, RPC Verbs & Argument Validation

```text
ulad-svc.exe install | uninstall | run-service | status
```

- **Allowed Tier C RPC Verbs (6 Strictly Typed Verbs)**:
  1. `etc-snapshot`: Commits sanitized system config / Windows Registry hive export (`HKLM\SYSTEM\CurrentControlSet\Services` non-secret keys) + `winget`/`brew` package manifest to local git history.
  2. `etc-patch`: Applies validated config template or Registry `.reg` / plist diff with in-memory `{{ULA_SECRET:<name>}}` substitution from DPAPI (`CRYPTPROTECT_LOCAL_MACHINE`) / Keychain vault.
  3. `pkg-install`: Executes silent `winget install --silent --accept-package-agreements --accept-source-agreements`, `choco install -y`, or `brew` root-scoped step after dry-run/cascade check.
  4. `pkg-local`: Installs validated local `.msi`/`.msix`/`.pkg` driver or package after digital signature and uninstall-impact verification.
  5. `fw-install`: Stages signed `.inf` / `.sys` hardware drivers via `pnputil /add-driver` (Windows) or SHA-256 verified firmware/kext helpers (macOS).
  6. `cert-op`: Generates/imports TLS/SSH/WireGuard private keys into Windows Certificate Store (`LocalMachine\My`, non-exportable key flag) or `0600 root:wheel` files, returning only public key / thumbprint.

## 5. Hardcoded Safety Denylists & Boundaries

- **No Raw Shell Execution**: Explicitly rejects `cmd.exe`, `powershell.exe -EncodedCommand`, `/bin/sh -c`, or WMI process creation verbs.
- **Protected Registry / Path Denylist**: Blocks reads/writes against Windows `SAM`, `SECURITY` LSA secrets, `HKCU` human user hives, macOS `/var/db/dslocal/nodes/Default/users/*`, and human user home directories.
- **Essential OS Guard**: Blocks removal of Windows Defender/Firewall core services, macOS SIP-protected binaries, or active boot/network drivers.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.ps1` Integration

- Returns structured JSON `{ "exit": <0..4>, "summary": "...", "replay_cmd": "..." }` scrubbed of DPAPI/Keychain secret bytes; `ulad` compiles `replay_cmd` into `reproduce.ps1` (Windows) or `reproduce.sh` (macOS).
- **Exit Codes**: `0` RPC succeeded, `1` target OS operation failed, `2` schema/verb validation failed, `3` denylist/unauthorized caller blocked, `4` service/pipe unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Tier C Broker Implementation |
| :--- | :--- |
| **Linux / BSD** | Replaced directly by the 8 discrete `/usr/local/libexec/ula/ula-*` binaries run by the root `ula-tierc-broker` (`systemd` on Linux, `rc.d` on BSD; jobs only from `UID ulad`); no `doas` rule for Tier C |
| **macOS** | `launchd` privileged helper tool (`SMJobBless` / `launchd` Mach service) implementing the 6 typed verbs |
| **Windows** | `ulad-svc.exe` Windows Service on `\\.\pipe\ula-tier-c` with SDDL ACL and DPAPI vault |

## 8. Verification & Security Test Cases

1. **Unknown Verb Rejection Test**: Send `{ "verb": "raw-powershell", "args": ["whoami"] }` over `\\.\pipe\ula-tier-c`; verify immediate rejection with exit code `3` and audit log alert.
2. **Unauthorized User Test**: Attempt to connect to `\\.\pipe\ula-tier-c` from the `ula` worker account and from a standard unprivileged user account; verify `ERROR_ACCESS_DENIED` for both (only the `ulad` service account may connect).
3. **Blind Secret Test**: Execute `etc-patch` with `{{ULA_SECRET:wifi_psk}}`; confirm the DPAPI secret is injected into the target profile while RPC response contains only `{{ULA_SECRET:wifi_psk}}`.
