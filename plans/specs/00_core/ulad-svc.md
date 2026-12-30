# Binary Specification: `ulad-svc` (Windows Tier C RPC Broker)

> Planning spec, no code yet. Derived from the Linux `ula-tierc-broker` and the Tier C helpers as hardened during the MVP; every rule below names the invariant from [`plans/CROSS_PLATFORM_PLAN.md`](../../CROSS_PLATFORM_PLAN.md) §3 it implements. macOS does **not** use this binary: it runs the same Go `ula-tierc-broker` as a root `launchd` daemon on a Unix socket (peer credentials via `LOCAL_PEERCRED`), like FreeBSD/OpenBSD under `rc.d`.

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `C:\Program Files\UserLevelAssistant\ulad-svc.exe` (directory ACL: SYSTEM + Administrators write, others read/execute) |
| **Privilege Tier** | Tier C broker (Windows counterpart of `ula-tierc-broker`) |
| **Runs as** | `LocalSystem` service, Session 0, non-interactive |
| **IPC** | Named pipe `\\.\pipe\ula-tier-c`; DACL: SYSTEM + `NT SERVICE\ulad` only. The `ula` worker account has no access (I1) |
| **Job Object** | Every verb runs its child processes in a Job Object with kill-on-close and memory/process limits. Job Objects have **no network control**; egress is WFP's job (§5) |

## 2. Purpose & Single Responsibility

`ulad-svc` runs **only** the 8 Tier C verbs on behalf of `ulad`, after `ulad`'s approval gate, without a UAC prompt and without ever giving anyone a SYSTEM `cmd.exe`/`powershell.exe`. If the worker could reach it, the AI would skip the operator approval (the Linux P0 `sudoers` finding), so caller identity is checked twice: by the pipe DACL and per connection (§3).

## 3. Caller and Server Identity (I1, I20)

- **Server side:** the pipe is created with `FILE_FLAG_FIRST_PIPE_INSTANCE` and `PIPE_REJECT_REMOTE_CLIENTS`. On each connection, `GetNamedPipeClientProcessId` → `OpenProcessToken` → `TokenUser` must be `NT SERVICE\ulad`; anything else is refused with exit `3` and an audit event, even if the DACL let it through.
- **Client side (`ulad`):** before sending a job, check `GetNamedPipeServerProcessId` → image path `ulad-svc.exe` under `Program Files\UserLevelAssistant` and token user `SYSTEM`. A pipe created first by another process (pipe squatting, the Windows form of a stale-socket attack) is refused.
- **Requests:** length-prefixed JSON `{ "verb": <enum>, "args": <typed struct> }`, schema-validated; unknown fields are rejected. No verb takes a command line. `ULA_TEST_*`-style switches do not exist in the service build (I17).

## 4. Verbs (8, matching the Linux Tier C helpers)

Each verb implements the Linux helper's contract (same exit codes, same report format, same `ulad` preflight); only the OS mechanism differs.

| Verb | Linux helper | Windows mechanism | Approval |
| :--- | :--- | :--- | :--- |
| `etc-snapshot` | `ula-etc-snapshot` | Export of allowlisted non-secret registry keys and `ProgramData\ula`-managed files into a SYSTEM-only git history. Secret-bearing stores (WLAN profiles, LSA) are excluded (I13) | policy |
| `etc-patch` | `ula-etc-patch` | **Typed per-key setters**, each with a validator, never `.reg` text; Wi-Fi via `netsh wlan add profile` XML from a template, with the secret bound to the SSID and EAP server validation required (I4, I12). Refused: `Run`/`RunOnce`, `Services\*\ImagePath`, IFEO `Debugger`, `AppInit_DLLs`, `Winlogon`, `SilentProcessExit`, COM registrations, scheduled tasks | policy |
| `pkg-install` | `ula-pkg-install` | `winget download` through `ulad`'s fetch policy, then the `pkg-local` flow. No direct `winget install`: any installer may run SYSTEM code, so all installs are inspected | policy (+ always for the `pkg-local` step) |
| `pkg-local` | `ula-pkg-local` | `inspect`: stage race-safely (§6), hash, read the MSI `CustomAction` (deferred = SYSTEM code), `ServiceInstall`, `File` and `Registry` tables with a restricted token; MSIX: manifest capabilities and services. Authenticode is **reported**, not a gate. `install --sha256`: re-stage, compare, `msiexec /i <staged> /qn /norestart` (I5) | **always** |
| `fw-install` | `ula-fw-install` | Driver package (INF + CAT + SYS) staged and hash-pinned as a whole; `pnputil /add-driver <staged>.inf /install`; rollback `pnputil /delete-driver oemNN.inf /uninstall`, recorded per task | **always** |
| `cert-op` | `ula-cert-op` | Non-exportable keys in `Cert:\LocalMachine\My` (CNG); returns thumbprint + public key only (I14). WireGuard keys live in the tunnel config and are an `etc-patch` target, not a `cert-op` output | policy |
| `kmod` | `ula-kmod` | PnP enable/disable of drivers already in the DriverStore. `SeLoadDriverPrivilege` exists only in this service | **always** |
| `mount-ctl` | `ula-mount-ctl` | Attach a VHD/ISO read-only (`Mount-DiskImage -Access ReadOnly`) under a ULA-owned mount folder; no drive letters | policy |

One service-internal verb sits outside the Tier C list: `input-lock on|off` (console mode only, `CROSS_PLATFORM_PLAN.md` §4.7.1). It is called by `ulad` around AI steps, never by the AI, and needs no approval.

## 5. Network (I7, I8)

- The `ula` user's egress is closed by persistent WFP filters (boot-time, own sublayer) matching `FWPM_CONDITION_ALE_USER_ID` at the ALE connect/accept layers, all protocols.
- Verbs that download use only `ulad`'s fetch path.
- **Open decision:** an offline install phase. Windows has no per-process network namespace, and MSI custom actions run in the shared `msiexec` service. Candidates are a temporary WFP block on the installer images, or a documented gap (`CROSS_PLATFORM_PLAN.md` §4.4).

## 6. Staging and Paths (I6, I13)

- **Source file:** open it with `FILE_FLAG_OPEN_REPARSE_POINT` and refuse reparse points. On the handle, require `nNumberOfLinks == 1`, the expected owner SID (`ula`, or `ulad` for `ula-fetch` downloads) and the size cap. Copy from that handle into `C:\ProgramData\ula\stage` (SYSTEM full; `NT SERVICE\ulad` traverse only) and hash in-process.
- **Path decisions:** make every allow/deny decision on `GetFinalPathNameByHandleW` of the opened handle, never on the supplied string. Windows paths vary by case, 8.3 short names, `\\?\` prefixes, alternate data streams, trailing dots and spaces, and junctions.

## 7. Secrets (I11, I12)

- `ulad`'s vault is a file ACL'd to SYSTEM + `NT SERVICE\ulad`, which `ulad-svc` reads at injection time.
- Machine-scope DPAPI (`CRYPTPROTECT_LOCAL_MACHINE`) is **not** used as protection: every local process, including `ula`'s, can decrypt such blobs. DPAPI in the `ulad` account's user scope may be added and described as "at rest only".
- Responses never contain secret bytes. The DLP scrubber in `ulad` still runs on them.

## 8. Output, Exit Codes & Replay

- Returns JSON `{ "exit": <0..4>, "stdout": "...", "replay": "..." }`.
- Exit codes are the same as the Linux helpers: `0` OK, `1` operation failed, `2` usage/schema, `3` policy/unauthorized caller, `4` unavailable (I17: never a made-up success).
- `ulad` compiles `replay` into `reproduce.ps1`. Pinned installs replay only when the same staged input exists; otherwise the step is reported as missing input.

## 9. Cross-Platform PAL Mapping

| OS | Tier C Broker |
| :--- | :--- |
| **Linux** | `ula-tierc-broker` (`systemd`), Tier C helpers `0700 root:root`, jobs only from `UID ulad` |
| **FreeBSD / OpenBSD** | Same Go broker under `rc.d`; no `doas` rule for Tier C |
| **macOS** | Same Go broker as a root `launchd` daemon on a Unix socket (installer-placed plist; `SMJobBless` is deprecated). Not shipped on macOS: `fw-install`, `kmod` (kexts need interactive user approval) |
| **Windows** | `ulad-svc.exe` (this spec) |

## 10. Verification & Security Test Cases

1. **Unknown verb:** `{ "verb": "raw-powershell", ... }` → exit `3` + audit event.
2. **Wrong caller:** connect from `ula`, from a standard user, and from an Administrator process that is not `ulad` → `ERROR_ACCESS_DENIED`, or exit `3` at the token check.
3. **Pipe squatting:** start a fake server on `\\.\pipe\ula-tier-c` before the service → `ulad` refuses it (server identity check); the real service fails to start, so nothing is silently shared.
4. **Hash pin:** swap the source MSI after `inspect` → `install --sha256` exit `3`.
5. **Registry policy:** `etc-patch` on `HKLM\...\Run` or `Services\x\ImagePath` → exit `3`.
6. **Blind secret:** Wi-Fi profile with `{{ULA_SECRET:wifi_psk}}` for a bound SSID succeeds; an unbound SSID → exit `3`; the response contains only the placeholder.
7. **Token audit:** the `ula` token has none of `SeImpersonate`, `SeAssignPrimaryToken`, `SeLoadDriver`, `SeDebug`, `SeBackup`, `SeRestore`, `SeTakeOwnership`, `SeTcb`.
