# Cross-Platform Plan: Deriving BSD, macOS and Windows from the Linux Design

**Status:** planning only. No non-Linux code exists beyond the Go cross-compile (`GOOS=freebsd|openbsd|darwin|windows` builds, all checked in CI; `internal/ipc/peercred_*.go`).
**Scope:** FreeBSD/OpenBSD (MVP Milestone 4), macOS and Windows (post-MVP, `MVP_PLAN.md` §1C).
**Last Updated:** 2026-12-19

## 1. Why this document exists

The platform sections in `ARCHITECTURE.md` §10, `PRIVILEGE_TIERS.md` §5, `plans/specs/00_core/ulad-svc.md` and the per-helper PAL rows were written before the Linux MVP was hardened. The Linux design has since changed in ways those rows do not reflect. In many cases the first Linux design was unsafe and was replaced:

| Original Linux design | Replaced by | Commit |
| :--- | :--- | :--- |
| `sudoers` rule for Tier C | root broker that accepts only `UID ulad` | P0 fix, `3e49b8c` for BSD/macOS/Windows wording |
| polkit prefix grants | deny-by-default verb + unit allowlist | P0 fix |
| `/etc` denylist | allowlist with a line validator per target | P0 fix |
| encrypted vault (as claimed) | one plaintext vault, worded honestly | P1 fix |
| network-blocked package installs | fetch proxy, then offline install | `29e0684`, `e4c4dd3` |
| helpers that printed made-up results | exit `4` when the real data is unavailable | `02866bf` |
| Landlock that failed open | fail closed | P0 fix |
| confinement claims the kernel cannot enforce | rewritten specs | `2a5ca7f`, `427cc75`, `c2881ab` |
| unchecked local installs | inspect, SHA-256 pin, provenance and approval | `440cb1c`, `0530218` |
| root keys written anywhere | public material only | `3d614f4` |

**Rule for every non-Linux design from now on:** each mechanism names the invariant (§3) it satisfies.

- If a platform cannot satisfy an invariant, the plan states the gap and the reduced feature set: the helper or verb is not shipped there, or it exits `4`.
- A platform never satisfies an invariant "on paper". A row that says "Windows: DPAPI vault" or "macOS: signed kext helper" without saying which invariant it meets, and how, is a defect in the plan.

## 2. Where each platform stands today

Checked 2026-12-28. No platform-specific code exists for BSD, macOS or Windows beyond compiling the Go programs and, on BSD and macOS, reading the peer's identity on a socket.

| Item | FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- | :--- |
| Go core compiles | yes (CI) | yes (CI) | yes (CI, since 2026-12-20) |
| IPC peer identity | `LOCAL_PEERCRED` / `SO_PEERCRED` implemented | `LOCAL_PEERCRED` implemented | fails closed (`peercred_other.go`): every IPC call is refused |
| C helpers | Linux-only: `<linux/landlock.h>`, seccomp, `capabilities(7)`, `/proc/self/fd`, `O_PATH`, `unshare(CLONE_NEWNET)` | same | same; also no POSIX |
| Hard-coded paths | Go: in one place (`internal/paths`, Linux values only so far); C helpers: literals | same | must all move |
| Daemon control | `SIGHUP` and the `reload` IPC verb | same | `reload` IPC verb exists (§6 item 2), but IPC itself still fails closed |
| Display stack | `Xvfb :99` + i3 + x11vnc, ports directly | XQuartz/Xvfb, ports with effort | no equivalent; new design (§4.7) |

## 3. Invariants (what must hold on every OS)

Each invariant comes from a Linux defect that was found and fixed. The "Linux mechanism" column is the reference implementation.

| # | Invariant | Linux mechanism | Learned from |
| :--- | :--- | :--- | :--- |
| I1 | **The approval gate holds at the root boundary.** Only `ulad` can start a root job. The AI's account has no other path to root: no `sudo`/`doas`/`sudoers` rule, no free shell that has one. | `ula-tierc-broker` (`SO_PEERCRED`, `UID ulad` only); Tier C helpers `0700 root:root` | P0: `sudoers` let `ula` skip the gate |
| I2 | **Some operations always need approval,** whatever `approval_policy` says: kernel code, firmware, and package scripts that run as root. | `Ask: Always` in `internal/helpers` (`ula-pkg-local`, `ula-fw-install`, `ula-kmod`, `ula-fsck`, `ula-recover`, `ula-pkg-install install`) | P1 |
| I3 | **Service and system management is deny-by-default.** The AI gets lifecycle verbs on an explicit list of units. It never gets the ability to change what a unit executes. | polkit `ULA_MANAGED_UNITS`; `manage-unit-files`, transient units and `set-environment` denied | P0: polkit prefix grants = root |
| I4 | **Root writes go only to an allowlist,** with a validator per target. Anything that can name code to run (hooks, `install` lines, environment, init scripts) is refused. | `ula-etc-patch`: 10 target patterns, a line validator each, mode `0644`/`0600` | P0: denylist missed cron, `ld.so.preload`, … |
| I5 | **Installs are inspected, pinned and attributed.** `ulad` runs the inspection itself, pins the SHA-256 of a root-owned staged copy, adds provenance from the fetch ledger, and shows the report in the approval request. The install re-checks the hash. | `installPreflight`, `ula_stage_copy`, fetch ledger | `440cb1c`, `0530218` |
| I6 | **Staging is race-safe.** The source is opened without following links and checked on the open handle: regular file, one link, expected owner, size cap. It is copied from that handle into a root-only directory and hashed there. | `O_PATH\|O_NOFOLLOW`, `fstat`, `nlink==1`, `0711` stage dir | `440cb1c` |
| I7 | **Package scripts get no network,** and downloads happen first, through `ulad`'s fetch policy. | `--download-only`, then install in an empty netns without proxy env | `e4c4dd3` |
| I8 | **The AI's account has no egress,** for every protocol (TCP, UDP, ICMP, raw IP), from any of its processes. Root jobs reach only the `ulad` fetch proxy. | nft `meta skuid "ula"` + cgroup match; ICMP TTL 1 only; `:3142` only for root in the slice | P0 (rules never matched), `f818114` (ICMP/raw) |
| I9 | **The AI's display is not the human's,** and no one else can drive it. Access is authenticated; the viewer needs a password; the AI's input cannot reach physical consoles. | Xvfb MIT cookie, x11vnc password file, `ula-uinput` pointer-only | P0 (`-ac`, `-nopw`), P1 (VT keystrokes) |
| I10 | **The AI's account has no window onto the physical machine** (screen, microphone, camera, keyboard state). | no `video`/`audio`/`render` groups; `ula-av-diag` metadata only; `ula-input-diag` ioctl-only | `19a985e`, `427cc75` |
| I11 | **One secret store,** written only by `ulad`, read as root only by the helper that injects. The docs describe its protection honestly; plaintext is called plaintext. | `/var/lib/ula/secrets.vault` `0600 ulad` | P1: two vaults, "encrypted" claim |
| I12 | **Secrets are bound to targets.** A secret goes only where the operator bound it (target glob + SSID / EAP domain), is written `0600`, and never enters snapshot history. | `secrets.bind`, EAP CA + `domain_suffix_match`, snapshot excludes | `0ab0e07`, `abc5abb`, `590adfc` |
| I13 | **Snapshot history and rollback are root-only,** and rollback canonicalizes paths the same way the denylist does. | `config-history.git` `0700 root`; relative-path denylist fix | `590adfc` (rollback deleted a profile) |
| I14 | **Root key operations return public material only.** Private keys never cross the broker boundary or reach logs. | `ula-cert-op` output guard, `umask 077` | `3d614f4` |
| I15 | **Privileged helpers fail closed.** If the sandbox cannot be applied, a helper that holds any privilege exits `4`. | Landlock/seccomp fail-closed in `ula_sandbox.c` | P0 |
| I16 | **Confinement claims name what the kernel enforces.** What the kernel cannot check (pointer arguments, paths in seccomp, wildcards in Landlock) is enforced by code structure: open first, then drop; a child holds the privilege; read-type syscalls are banned. | `2a5ca7f`, `427cc75`, `c2881ab` | P2 Tier B review |
| I17 | **Helpers never invent results.** No data means exit `4` with a reason. Test fixtures sit behind switches that the broker and worker strip. | `ULA_EXIT_UNAVAIL`, `ULA_TEST_*` stripped | `02866bf` |
| I18 | **Nothing the AI chose reaches the fact sheet** (start of every prompt) except sanitized, validated values. | `SanitizeFactValue`, FSMAP count only | `77e6c8b` |
| I19 | **Read routes need the operator token,** and the Web UI rejects rebinding `Host` headers. | `internal/webui` Host guard | P1 |
| I20 | **Daemon and worker are different accounts,** so the worker cannot read `ulad`'s memory or files. | `UID ulad` ≠ `UID ula` | Architecture |

## 4. Derivation per invariant

Each cell says how the invariant is met, or marks **GAP** with the reduced feature. "Same" means the Linux code or approach carries over unchanged.

### 4.1 Root boundary and approval (I1, I2, I20)

| | FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- | :--- |
| Broker | Same Go `ula-tierc-broker` under `rc.d`; peer auth implemented | Same Go broker as a root `launchd` daemon on a Unix socket (peer auth implemented). Only if an XPC front end is wanted: check the `audit_token_t` and the code-signing requirement of `ulad` (`xpc_connection_set_peer_code_signing_requirement`, macOS 12+). Note: `SMJobBless` is deprecated; use `SMAppService` or a plain `launchd` plist from the installer | `ulad-svc` as a `LocalSystem` service. Pipe DACL: SYSTEM + `NT SERVICE\ulad` only. Also: (a) verify the client's token user on every connection, not only the DACL; (b) create the pipe with `FILE_FLAG_FIRST_PIPE_INSTANCE` and have `ulad` verify the server PID's image and account (pipe squatting is the Windows form of a stale-socket attack); (c) same typed-verb dispatch as the broker's helper allowlist |
| Who may call | `UID ulad` | `UID ulad` (`_ulad`) | `NT SERVICE\ulad` (virtual service account) |
| AI account has no root path | no `doas` rule for Tier C; Tier B `doas` only with pinned `args` or a ULA helper (`3e49b8c`) | no `sudoers` entry; `ula` not in `admin` | `ula` not in Administrators; no `SeImpersonate`, `SeAssignPrimaryToken`, `SeLoadDriver`, `SeDebug`, `SeBackup`/`SeRestore`, `SeTakeOwnership` or `SeTcb` on its token (each one is a known route to SYSTEM) |
| `Ask: Always` (`internal/helpers`) | same (in `ulad`) | same | same; `kmod` and `fw-install` (driver) verbs always approved |
| Separate daemon account | `_ulad` | `_ulad`; `ula` is a hidden user (`dscl` / `sysadminctl`, `IsHidden 1`) | virtual service account `NT SERVICE\ulad`; worker as a separate local user `ula` |

### 4.2 Service management (I3)

| FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- |
| No polkit. `service <name> start\|stop\|restart` needs root, so each managed service gets a `doas` rule with **pinned args** (`cmd /usr/sbin/service args nginx restart`; OpenBSD `rcctl`), generated from the same managed-unit list. `enable`/`disable` (writes `rc.conf`) is never granted: it is the BSD form of `manage-unit-files`. | `launchctl` on the system domain needs root, so `ula-svc` becomes a broker verb with an allowlisted label list, `kickstart`/`bootout` only. Writing `/Library/LaunchDaemons/*.plist` is never allowed (it names a root program). | Per-service DACLs (`sc sdset`) granting `ula` only `SERVICE_START`, `SERVICE_STOP` and `SERVICE_QUERY_STATUS` on the managed list. **Never `SERVICE_CHANGE_CONFIG`**: changing `binPath` runs a program as SYSTEM, the exact analogue of polkit `manage-unit-files`. Never `WRITE_DAC` or `WRITE_OWNER`. |

### 4.3 Allowlisted root writes and snapshots (I4, I12, I13)

The allowlist is per OS: its own targets, and its own list of "files that name code".

| | Code-naming targets to refuse (examples) | Candidate allowlist |
| :--- | :--- | :--- |
| FreeBSD | `rc.conf` is sourced by `sh` as root, so only `name="value"` lines with no `$`, backtick or `;` are accepted; `/boot/loader.conf` loads modules (Tier C `kmod` territory); `/etc/periodic`, `crontab`, `login.conf`, `devd.conf` (`action` runs commands) | `wpa_supplicant.conf`, `resolv.conf`, `sysctl.conf` (validated keys), `rc.conf` keys from a fixed list |
| OpenBSD | **`/etc/hostname.if` lines starting with `!` run commands as root**; `rc.conf.local`, `rc.local`, `doas.conf` | `hostname.if` without `!` lines (WireGuard: the `wgkey` there is a secret, so I12 binding applies), `resolv.conf`, `sysctl.conf` |
| macOS | `/Library/LaunchDaemons`, `/Library/LaunchAgents`, `/etc/sudoers*`, `/etc/periodic`, login hooks, configuration profiles | `/etc/hosts`, `/etc/resolver/*`, Wi-Fi through `networksetup` (secret bound) |
| Windows | a raw `.reg` import is a SYSTEM write primitive: `Run`/`RunOnce`, `Services\*\ImagePath`, `Image File Execution Options` (`Debugger`), `AppInit_DLLs`, `Winlogon\Userinit`/`Shell`, `SilentProcessExit`, COM `InprocServer32`, scheduled tasks | typed setters per key (value name + type + validator), never `.reg` text; Wi-Fi through `netsh wlan add profile` XML built from a template (secret bound to the SSID) |

Further rules:

- **Path canonicalization on Windows (I13).** The Linux rollback bug came from a path written two ways. Windows has more ways: case, 8.3 short names, `\\?\` and `\\.\` prefixes, alternate data streams (`file:stream`), trailing dots and spaces, junctions and symlinks. Decide on the final path of the opened handle (`GetFinalPathNameByHandleW`), never on the string the AI supplied.
- **Snapshot history** lives in a SYSTEM/root-only directory on every OS. On Windows, secret-bearing stores are excluded the way NM profiles are on Linux: WLAN profiles under `ProgramData\Microsoft\Wlansvc\Profiles`, and LSA secrets.

### 4.4 Installs: inspect, pin, provenance, offline (I5, I6, I7)

Every OS has its own form of the "root script inside a package" problem:

| OS | Package kind | Root code that runs | Unprivileged inspection | Install |
| :--- | :--- | :--- | :--- | :--- |
| FreeBSD | `.pkg` | `pre-install`/`post-install` shell and Lua scripts in `+MANIFEST` | `pkg info -R -F <file>` (manifest, scripts, file list and modes, setuid bits) | `pkg add <staged>` |
| OpenBSD | `.tgz` | `@exec`/`@unexec` lines in `+CONTENTS` | parse `+CONTENTS` (`@mode`, `@owner`, `@exec`) | signed: `pkg_add <staged>`; unsigned: `pkg_add -D unsigned <staged>` only for allowlisted hashes (§4.4.1) |
| macOS | `.pkg` (flat) | `preinstall`/`postinstall` scripts; payload may contain LaunchDaemons | `pkgutil --expand` as `nobody`, `pkgutil --payload-files`, `pkgutil --check-signature` (reported, does not replace approval) | `installer -pkg <staged> -target /` |
| Windows | `.msi` | deferred custom actions run as **SYSTEM** (the scriptlet analogue); `ServiceInstall` rows create services; drivers | read the `CustomAction`, `ServiceInstall`, `File` and `Registry` tables with a restricted token (MSI database API or `msitools`) | `msiexec /i <staged> /qn /norestart` |
| Windows | `.msix` | no custom actions; can declare services and other privileged capabilities | manifest (`AppxManifest.xml`) | `Add-AppxProvisionedPackage` |
| Windows | `winget` | an installer of any type | `winget download` (1.6+) into the workspace, then inspect as one of the rows above | through the `pkg-local` pipeline: **all Windows installs become local installs**, so I5 applies to every one |

#### 4.4.1 Unsigned local packages on OpenBSD (decided 2026-12-19: allowed with warning + allowlist)

OpenBSD's `pkg_add` refuses packages without a valid `signify` signature unless run with `-D unsigned`. Unsigned local packages are supported, but never silently:

1. **Inspect** (no approval needed, as on Linux) checks the signature and reports `signature: none` or `signature: invalid` at the top of the report, above the scripts and file list: *"UNSIGNED: nobody vouched for this file. Its `@exec` lines run as root."* An **invalid** signature (signed, but not by a trusted key, or tampered) is refused with exit `3`. Only **absent** signatures can be allowlisted.
2. **Approval request** offers three choices: *deny*; *approve once*; *approve and add to the unsigned-package allowlist*. The second and third pass `-D unsigned` for this one install only.
3. **Allowlist entry** = package name, version, **SHA-256**, approving operator, date and an optional reason. It is keyed on the hash, not the name: a name-only entry would let any later file with that name through. A new version is a new hash and asks again.
4. **Storage:** in `ulad`'s state directory, `0600 _ulad`. It is written only from an operator approval (operator socket or Web UI), never from a worker request. The broker receives `--allow-unsigned` from `ulad` only when the staged hash matches an entry or the current approval said so.
5. **What the allowlist changes:** the warning becomes "unsigned, allowlisted on <date> by <operator>". It does **not** remove the approval: local package installs stay `Ask: Always` (I2).
6. **Operator commands:** `ula pkg-allow list | remove <sha256>`; a dashboard view. Removing an entry does not uninstall anything.

The same mechanism can later cover unsigned macOS `.pkg` and Windows `.msi` files, if wanted.

#### 4.4.2 The offline-phase choice at install time (decided 2026-12-19)

Where the OS has no per-process network isolation for installers (Windows, OpenBSD), the network-free install phase is **chosen by the operator when ULA is installed**:

- `install.ps1` / `install.sh` explains the trade-off and asks:
  - **(a) automatic:** the installer sets it up;
  - **(b) manual:** the installer prints the exact steps and `ula doctor` checks them later;
  - **(c) off:** install scripts may reach the network. Every inspect report then says "network during install: NOT blocked".
- The answer is stored as `[install] offline_phase = "auto" | "manual" | "off"` and reported by `ula doctor`.
- **Windows (a):** the installer registers a ULA WFP provider and sublayer. For each `pkg-local` install, `ulad-svc` adds a temporary block filter on the ALE connect layers matching the app IDs of `msiexec.exe` and the staged installer image, runs the install, and removes the filter. The filter is also removed on service start, in case of a crash mid-install. Side effect, stated in the prompt: other MSI installs on the machine (including Windows Update's MSI-based ones) lose network for the duration of the install.
- **OpenBSD (a):** a `pf` anchor `ula-install` blocking root's outbound traffic except loopback, loaded for the duration of the install. Side effect: every root daemon loses outbound network for that time (NTP, mail, …), so the prompt suggests (b) or (c) on servers.
- **(b) on both:** the same rule, but the operator adds it by hand. `ula-pkg-local` checks that the rule is present before each install, and exits `4` if it is missing rather than installing unprotected.

**Staging (I6)** is ported per OS, because the Linux code depends on `O_PATH` and `/proc/self/fd`:

- **BSD and macOS:** open with `O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_NOCTTY`, `fstat` the descriptor (`S_ISREG`, `st_nlink == 1`, owner), then read from that same descriptor. No re-open by path. FreeBSD 14 has `O_PATH`, but code that does not depend on it is simpler.
- **Windows:** `CreateFileW` with `FILE_FLAG_OPEN_REPARSE_POINT`; reject reparse points; check `GetFileInformationByHandle` (`nNumberOfLinks == 1`) and the owner SID; copy from the handle into `ProgramData\ula\stage` (ACL: SYSTEM full, `NT SERVICE\ulad` traverse only).
- **Hashing:** move SHA-256 in-process (small vendored implementation in `helpers/common`). Linux execs `/usr/bin/sha256sum`; the other systems have `sha256 -q`, `shasum -a 256` and `certutil`, with different output formats.

**Offline install phase (I7).** This is the hardest invariant off Linux:

| OS | Candidate | Status |
| :--- | :--- | :--- |
| FreeBSD | run the installer in a jail with `path=/`, `ip4=disable`, `ip6=disable` (no inet sockets) | to verify: root in a jail may break scripts that restart services |
| OpenBSD | no namespaces | install-time choice (§4.4.2): temporary `pf` anchor, manual rule, or off |
| macOS | `sandbox-exec` profile `(deny network*)`; children inherit it | to verify: `sandbox-exec` is deprecated but functional |
| Windows | no per-process network namespace; `msiexec` custom actions run in the shared `msiexec` service | install-time choice (§4.4.2): temporary WFP block on `msiexec.exe` + the installer image, manual rule, or off |

### 4.5 Firmware, drivers and kernel code (I2, I5)

| FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- |
| Firmware is mostly kernel modules (`/boot/modules`, `/boot/firmware` for linuxkpi drivers; OpenBSD `/etc/firmware`, `fw_update`). The Linux "`updates/` takes precedence, rollback = delete" trick needs a loader precedence directory. Where none exists, `fw-install` only adds **new** files and never replaces one (stated in the report). `kldload` is Tier C (`ula-kmod`). | Third-party kexts need user approval in System Settings and, on Apple silicon, reduced security, which an agent must not automate. **GAP: `fw-install` and `kmod` are not shipped on macOS** (exit `4`). The current `ulad-svc.md` row "SHA-256 verified firmware/kext helpers (macOS)" is to be removed. | Drivers: `pnputil /add-driver <staged>.inf /install`. The OS enforces the signature, but I2 still applies (signed ≠ approved). Pin the hash of the **whole driver package** (INF + CAT + SYS), staged into a SYSTEM-only directory. Rollback: `pnputil /delete-driver oemNN.inf /uninstall`; record `oemNN.inf` in the task store like `FirmwareFiles`. `SeLoadDriverPrivilege` belongs only to `ulad-svc`, **never to a Tier B token** (see §5). |

### 4.6 Egress (I8)

| FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- |
| `pf`: `block out quick proto {tcp udp} user ula`. **`pf` `user` matches TCP and UDP only.** ICMP and raw IP must be closed separately: on both BSDs unprivileged users cannot open ICMP or raw sockets (`ping` is setuid), so `ula-net-diag` is the only ICMP path; keep it TTL 1. The cgroup match (root children) has no counterpart, so root jobs reach the network only via `ulad`'s proxy: they get the proxy env, and a `pf` rule allows root to reach `127.0.0.1:3142` while I7 handles scripts. The current spec text "`group != ula-net`" is to be replaced by `user ula`. | Same `pf` limitation. Also, **macOS lets unprivileged users send ICMP** (`SOCK_DGRAM`/`IPPROTO_ICMP`), so `pf` `user` rules leave the Q12 side channel open. Decided (§8 item 5): a Seatbelt profile with network denied on the worker tree by default; a machine-wide `pf` echo-request block as an install-time option; a Network Extension filter post-MVP (§4.12). | WFP filters in a ULA sublayer at `ALE_AUTH_CONNECT_V4/V6` **and** `ALE_AUTH_RECV_ACCEPT`, matching `FWPM_CONDITION_ALE_USER_ID` (security descriptor for `ula`), all protocols including ICMP. Persistent (boot-time) filters so there is no window at startup (the Linux "rules never loaded" lesson). The ICMP exemption has no clean TTL-1 match; first version: no ICMP for `ula`, `ula-net-diag ping` runs in a helper service. |

### 4.7 The AI's display and input (I9, I10)

**BSD:** same stack (Xvfb cookie, x11vnc password, i3). There is no uinput, so the pointer falls back to XTEST only.

**macOS:**
- **M1 (XQuartz/Xvfb)** keeps the Linux properties: use the cookie and the password, never `xhost +`.
- **M2 (background Aqua session)**: planned as an optional backend; design in §4.11.
- **M3 (`CGVirtualDisplay`)**: dropped. It is private Apple API that changes between releases, and it would extend the console session rather than isolate one.

**Windows: decide here before any code.**

| Mode | Assessment against I9/I10 |
| :--- | :--- |
| **W1** separate session for user `ula` (loopback RDP) | Separate session, desktop and clipboard; the only mode that meets I9 by construction. **Availability constraint:** client Windows (Home/Pro/Enterprise) allows one interactive session at a time, so a second, concurrent session for `ula` while a human is logged in is not available there (third-party patches that unlock it break the license and are not an option). Concurrent sessions exist on Windows Server: two administration sessions without RDS (to verify whether non-admin `Remote Desktop Users` members may use them), more with RDS CALs. Child sessions (`WTSEnableChildSessions`) on client Windows run *inside* a user's session; whether one can belong to a different account is to verify. The viewer (`ulad`'s RDP client → stream) must be token-protected (I19). |
| **W2** `CreateDesktopW` in `WinSta0` | The desktop lives in the **human's** window station: clipboard, global atoms and the window station's ACL are shared, and `SendInput` targets the *input* desktop (whatever is active). This is the Linux `video`-group mistake in another form. **Not acceptable** while a human is logged in; at most a fallback for an unattended machine, and the spec must say so. |
| **W3a** IddCx virtual monitor | Extends the human's desktop by default; same problem as W2 unless attached to the W1 session. |
| **W3b** WSL2 Xvfb + i3 | Reuses the Linux stack, but WSL interop lets Linux processes start Windows programs as the Windows user, and `/mnt/c` exposes the host disk. Requires `[interop] enabled=false`, `[automount] enabled=false` in `wsl.conf`, and a WSL distro registered to `ula` only. The WSL VM's own egress also needs a rule (Hyper-V firewall). Useful for Linux tooling, not for managing Windows. |

#### 4.7.1 Windows console mode with a local-input lock (decided 2026-12-19)

The owner chose option (b) from §8 item 1, with one addition: while the AI works, nobody at the physical machine may give input. Where W1 is available (Windows Server), W1 is used. Elsewhere, on machines whose operator opts in at install time, `ula`'s session may own the console.

**How input is locked.** Disabling USB devices or ports was considered and rejected:
- Laptop keyboards and touchpads are usually PS/2 (i8042), I2C-HID or SPI, not USB, so they would keep working.
- It also cuts off USB network adapters, docks and disks.
- If `ulad` crashed before re-enabling the devices, the machine would be left with no input at all.

Instead:
- `ulad-svc` starts a small `ula-input-lock` process **in the console session** for the duration of each AI step and calls `BlockInput(TRUE)`. This blocks keyboard and mouse input from every source, whatever the bus, on laptops too.
- The lock is released automatically when that process exits, so a crash cannot leave the machine locked.
- `BlockInput` needs a high-integrity caller, so the process runs as SYSTEM in the console session. It is a typed `ulad-svc` verb, `input-lock on|off`, never a tool the AI calls. To verify: the exact integrity and desktop requirements.

**The physical stop button.** Windows never lets `BlockInput` block Ctrl+Alt+Del; pressing it releases the lock. ULA uses that as an emergency stop:
- When the lock is lost (secure-desktop switch or session-lock notification; mechanism to verify), `ulad` pauses the task.
- It records a `local_interrupt` audit event and does not resume until an operator does so in the dashboard.
- The power button and lid still work; physical presence can always cut power, and the plan does not pretend otherwise.

**What the person at the machine sees.** A thin, click-through, top-most banner ("ULA is working — press Ctrl+Alt+Del to stop") marked `WDA_EXCLUDEFROMCAPTURE`, so it is visible to the human but absent from the AI's screenshots and the stream.

**Between tasks.**
- The `ula` session is locked (`LockWorkStation`). Its password exists only in `ulad`'s vault, so a person at the machine cannot use the AI's session.
- To use the machine they sign in as themselves. On client Windows that disconnects `ula`'s session, and GUI tasks report "unavailable" until they sign out.
- Operators who want to watch or steer without touching the machine use the dashboard from another device (§4.7.2).

**Install-time choice**, like §4.4.2: console mode is off unless the operator enables it.

#### 4.7.2 Operating the machine through the dashboard from another device (planned)

This lets an operator use a phone or another computer instead of the machine's own keyboard. It benefits every platform, not only Windows.

**Reaching the dashboard.**
- Today it listens on loopback only, and the docs describe an SSH tunnel (`ssh -L 8420:127.0.0.1:8420`).
- Windows needs the optional OpenSSH Server feature for that (the installer offers it).
- Post-MVP: an embedded Tailscale listener (`tsnet`) that serves the dashboard only on the tailnet, with Tailscale's own TLS. This extends the existing "Tailscale" later item, which so far covers only remote models.
- The dashboard is never bound to a LAN or public address without TLS and the operator token (I19).

**Operator takeover.** The dashboard gets a "take control" mode while the AI's task is paused:
- pointer and key events from the browser go through `ulad` to the AI's session: `ula-gui` on Linux `:99`, RFB on macOS Aqua, the session agent on Windows;
- every takeover is audited (start, end, operator);
- control returns to the AI only when the operator presses "resume".

**Phone use.** The dashboard needs a touch-friendly stream view and controls (ula-dashboard repo).

**Input:**
- `SendInput` only within the W1 session, or within the console-mode session while the local-input lock is held.
- No keystrokes to the secure desktop or the logon screen.
- `PostMessage` only to windows of the AI's own processes.

### 4.8 Secrets (I11, I12, I14)

The Linux vault is plaintext behind `0600 ulad`, and the docs say so. Derive the same honest wording elsewhere:

- **Windows:**
  - Current docs say DPAPI `CRYPTPROTECT_LOCAL_MACHINE`. **Machine-scope DPAPI blobs can be decrypted by any process on the machine, including `ula`.** It adds nothing over the file ACL and must not be described as protection.
  - Use the file ACL (SYSTEM + `NT SERVICE\ulad`). Optionally use DPAPI in the `ulad` service account's *user* scope, described as "at rest only".
  - `ulad-svc` reads the vault as SYSTEM for injection.
- **macOS:** a System Keychain item is readable by root and by apps on its ACL, which is no better than a `0600 _ulad` file. Pick one store, not "Keychain / vault" as two options (the two-vault mistake).
- **Binding (I12):**
  - Wi-Fi profiles: bound to the SSID everywhere.
  - EAP: CA + server-name check in the profile XML (Windows `ServerValidation`/`TrustedRootCA`, macOS profile `TLSTrustedServerNames`).
- **`cert-op` (I14):**
  - Windows non-exportable keys in `Cert:\LocalMachine\My` meet I14 naturally; return the thumbprint and public key only.
  - macOS keys go in the System Keychain with a non-extractable flag.
  - WireGuard on Windows stores the key in the tunnel config (`.conf.dpapi` encrypted by WireGuard for Windows). It is an etc-patch-style target with binding, not a `cert-op` output.

### 4.9 Tier B on systems without file capabilities (I15, I16)

Linux Tier B relies on `setcap` and setgid: privilege attached to **one binary**. None of the other systems has that.

| OS | Consequence | Derived design |
| :--- | :--- | :--- |
| FreeBSD | `doas` runs the helper as **root** | Tier B helpers are root programs confined by **Capsicum**. Open every needed descriptor, then `cap_enter()` and `cap_rights_limit()` before reading any input. This is the same "open first, then drop" structure as the Linux fixes. `cap_enter` failing (kernel without `CAPABILITY_MODE`) means exit `4` (I15). |
| OpenBSD | same; `pledge` promises are coarse (`ioctl` is allowed per promise class; arbitrary device ioctls fit no promise) | `pledge` + `unveil` after opening. A helper whose needs no promise set can express is **not shipped** on OpenBSD, instead of shipping unconfined. |
| macOS | setuid root is the only per-binary privilege; `sandbox_init` (Seatbelt) is deprecated but works | Prefer unprivileged probes (`ioreg`, `system_profiler`, `log show` as `ula`). Anything needing root becomes a broker verb (no approval needed for read-only verbs, matching Linux Tier B). |
| Windows | privileges live on **tokens**, not binaries; a privilege on `ula`'s token is usable by every process `ula` starts | No privilege on the `ula` token beyond the defaults. Tier B = typed verbs on a **second service** (`ula-tierb-svc`, its own virtual account, holding only the privileges its verbs need, e.g. `SeSystemtimePrivilege`), callable by `ula` without approval, with the same verb-level checks as the Linux helpers (forward-only clock step and cap in code, because the privilege itself cannot be limited). |

Windows, continued: some Tier B needs are **administrator-only** and no narrow account can hold them (opening `\\.\PhysicalDriveN`, PnP restart or disable of a device, adapter enable/disable, `Mount-DiskImage`, reading `C:\Windows\Minidump`). These become typed verbs on `ulad-svc` (LocalSystem), callable by `ula` **without approval** for Tier B verbs, exactly as `ula-tierb-svc` verbs are. Each verb keeps the Linux helper's invariant in code (read-only IOCTL codes only, HID classes refused, physical adapters only, …). A Tier C need stays a Tier C verb with its approval.

Per-helper assignment (the macOS and Windows rows of each `plans/specs/02_tier_b/*.md` say the same, C14):

| Helper | macOS | Windows |
| :--- | :--- | :--- |
| av-diag, dmesg, dmi-acpi, fs-diag, gpu-diag, input-diag, journal, pci-diag | `ula` | `ula` |
| net-diag | `ula` (ICMP limited by Seatbelt, §4.12) | `ula` (WFP filters, §4.6) |
| uinput | `ula`, own Aqua session (§4.11) | `ula`, own session/desktop |
| rt-test | `ula` | `ula`, MMCSS only (no `SeIncreaseBasePriorityPrivilege`) |
| kmod | `ula` reads; loading = Tier C broker verb | as in spec |
| fw-diag | broker verb `fw-rules` | `ula` |
| power-thermal | broker verb `power-summary` | `ula` |
| proc-diag | broker verb `proc-holders` | `ula` (Restart Manager) |
| sock-diag | broker verb `sock-list` | `ula` |
| svc | broker verb `svc` (allowlist, refuses sshd/ULA) | `ula` via installer-set per-service DACLs |
| time-ctl | broker verb `time-sync` (forward-only cap in verb) | `ula-tierb-svc` |
| usb-ctl | broker verb `usb-reset` (refuses HID, mounted disks) | `ulad-svc` verb `usb-restart` |
| crash-irq-diag | `ula`; panic headers = broker verb `crash-list` | `ula`; minidump headers = `ulad-svc` verb `minidump-headers` |
| net-ctl | `ula` reads; changes = broker verb `net-ctl` | `ula`; adapter on/off = `ulad-svc` verb `net-adapter` |
| bt-ctl | `ula` status; no power toggle | `ula` status; radio on/off = `ulad-svc` verb `bt-radio` |
| smart-diag | `ula` (status only) | `ulad-svc` verb `smart` |
| mount-ctl | broker verb `mount-ctl` (Tier C, as Linux) | `ulad-svc` verb `mount-ctl` (Tier C, as Linux) |

### 4.10 Things that port unchanged

These live in the Go core and need no platform work beyond paths:
- I17 (no invented results),
- I18 (fact sheet),
- I19 (token + Host guard),
- the DLP scrubber,
- the fetch policy and ledger,
- the approval store.

The PAL rule for them: a platform backend that is not implemented returns exit `4` with a reason, never a stub "OK".

### 4.11 macOS native Aqua backend (M2, planned option; decided 2026-12-19)

**Goal.** Let the AI run native Cocoa apps (System Settings panes, vendor tools) in a real macOS GUI session that is **not** the human's. XQuartz (M1) stays the default: it is lighter (~40 MB vs ~1–2 GB) and has the Linux properties. Aqua is selected per host (`[display] backend = "aqua"`, re-added to the config only when implemented).

**How the session exists.** macOS can run a second GUI login in the background (Fast User Switching). It can be started without the human's involvement through Screen Sharing: a client that authenticates as a user *other than* the console user is offered "log in as yourself", which creates a separate background session.
- `ulad` acts as that client over RFB/VNC on loopback, authenticates as the hidden `ula` account, and keeps the connection.
- `ula`'s login password is random, rotated by `ulad`, and kept in the vault (I11). It is needed because a GUI login cannot be passwordless.
- **To verify on real hardware before any code:** that this flow can be automated (Apple's RFB authentication type and the session-selection prompt), and how it behaves on headless Mac minis and current macOS releases.

**Invariants and their mechanisms:**

| Invariant | Mechanism |
| :--- | :--- |
| I9 separate display | Separate login session: its own WindowServer session and its own pasteboard. **Input goes only through `ulad`'s RFB connection to that session**: never `CGEventPost`, which can reach the console session. `ula-gui` keeps its curved-path kinematics and swaps the output transport (RFB pointer/key events). |
| I9 no console takeover | `ula` is never the auto-login user, and its session never becomes the console session. A human at the physical machine must not see or drive it. `ulad` refuses to start the backend if `ula`'s session is on the console (exit `4`). |
| I9 viewer | The RFB framebuffer feeds `/stream.ts` (operator token, I19); the operator can also watch through the dashboard. Nobody but `ulad` connects to the session directly. |
| Network exposure | Enabling Screen Sharing opens TCP 5900 on **all interfaces**. The installer must add a `pf` rule allowing 5900 only on `lo0`, and restrict Screen Sharing's "allow access for" list to `ula` (+ operators if wanted). If the human already uses Screen Sharing remotely, this conflicts: the installer asks and explains before changing anything. |
| I1 no root path | `ula` is a standard (non-admin) hidden account. Terminal.app in its session is a free shell, as `xterm` is on Linux (threat model Q15): it has no `sudo` and no admin rights. Installs still go only through the broker. |
| I8 egress | `pf` `user ula` covers TCP/UDP of every app in the session. Apps launched by LaunchServices are not children of the worker, so a Seatbelt profile on the worker does **not** cover them; ICMP depends on §8 item 5. Network-needing Cocoa apps simply fail, as on Linux. |
| I10 no physical access | The `ula` session does not get Camera/Microphone TCC grants; the installer never pre-approves them. |
| Perception (`ula-see`) | Window list and UI tree via `CGWindowList` + Accessibility (`AXUIElement`) from a ULA agent running **in the `ula` session**. Screenshots come from the RFB framebuffer, so no Screen Recording grant is needed. The Accessibility grant is per user and per binary and needs a one-time GUI consent (or an MDM PPPC profile on managed Macs). The operator gives it once, through the stream, as a walkthrough step. Without it, `ula-see --tree/--widgets` exit `4` (I17). |

**Gates (in addition to G3):**
1. Input sent to the `ula` session never reaches the console session; the pasteboards stay separate.
2. Port 5900 is unreachable from another host.
3. The backend refuses to run with `ula` on the console.
4. The `ula` session survives the human logging out and in.
5. Missing Accessibility consent gives exit `4`, not empty output.

**Order:** after M1 works on macOS.

### 4.12 macOS ICMP side channel (decided 2026-12-19)

`pf` cannot match ICMP by user, and macOS lets ordinary users send ICMP (§4.6).

**Default (MVP of the macOS port): Seatbelt on the worker tree.**
- The `ula-worker` `launchd` job starts under a `sandbox-exec` profile that denies `network-outbound` except Unix sockets (the `ulad` IPC) and loopback X11/VNC.
- Children inherit the profile, so this covers everything the AI starts in M1, ICMP included.
- **Fail closed (I15):** if the profile cannot be applied, the worker does not start.
- Not covered: apps in an Aqua session (§4.11), because LaunchServices starts them outside the worker tree.

**Install-time option: machine-wide echo-request block.**
- `pf` rule: `block out quick inet proto icmp icmp-type echoreq` to non-local addresses (and the IPv6 equivalent). This covers Aqua apps too.
- Cost, stated by the installer: nobody on the machine, the human included, can ping internet hosts. Traceroute (UDP), PMTUD and local pings keep working.
- Offered with the same auto / manual / off prompt as §4.4.2, and recommended when the Aqua backend is enabled.

**Post-MVP: a Network Extension content filter.**
- A system extension (`NEFilterDataProvider`) sees each flow with the audit token of the process that opened it, so it can drop every flow owned by `ula` without affecting the human.
- Needs:
  - an Apple Developer ID and the Network Extension entitlement;
  - user approval in System Settings (or an MDM profile);
  - an in-extension policy kept in step with `[fetch]`.
- **First step:** verify on real hardware whether content filters see ICMP datagram sockets. If they do not, the extension still replaces `pf` for TCP/UDP (it sees Aqua apps), and the echo-request block stays the ICMP answer.
- Gate before shipping: the same negative tests as Linux `security_boundary_test.sh` (TCP, UDP, ICMP, raw from `ula`; allowed paths still work).

## 5. Contradictions in the current platform docs (to fix)

Found while deriving §4. C1–C13 are fixed in the specs (2026-12-19, together with this plan); C14 is fixed (2026-12-20).

| # | Where | Problem | Fix (status) |
| :--- | :--- | :--- | :--- |
| C1 | `ulad-svc.md` §4 vs §2, §7, `ARCHITECTURE.md` §10, `PRIVILEGE_TIERS.md` §5 | "6 Strictly Typed Verbs" vs 8 elsewhere; macOS row says "6 typed verbs" | 8 verbs everywhere; list `kmod` and `mount-ctl` in §4 |
| C2 | `PRIVILEGE_TIERS.md` §5 Windows Tier B | `SeLoadDriverPrivilege` listed as a **Tier B** token privilege: kernel code without approval, the mistake fixed for `ula-kmod` on Linux (`19a985e`) | move to `ulad-svc` `kmod`/`fw-install` verbs only (I2) |
| C3 | same row | "forward-only `SeSystemtimePrivilege`": the privilege cannot be limited to forward steps | privilege only in `ula-tierb-svc`; direction and cap checked in the verb (§4.9) |
| C4 | `ulad-svc.md` §4 `pkg-local`, `ula-pkg-local.md` Windows row | Authenticode signature as the gate | inspection + pin + provenance + approval (I5); signature is reported, not trusted |
| C5 | `ulad-svc.md` §4 `etc-patch` | "Registry `.reg` / plist diff" is a SYSTEM write primitive | typed per-key setters with validators (§4.3) |
| C6 | `ulad-svc.md`, `ula.md`, `ula-etc-patch.md` Windows rows | DPAPI `CRYPTPROTECT_LOCAL_MACHINE` vault presented as protection | ACL-protected file; wording per I11 (§4.8) |
| C7 | `ulad-svc.md` §4 `fw-install` | "SHA-256 verified firmware/kext helpers (macOS)" | macOS: not shipped (§4.5) |
| C8 | `ulad-svc.md` §1 | "Job Object with zero outbound network firewall rule": Job Objects have no network control | WFP filters (§4.6); Job Object only for resource limits and kill-on-close |
| C9 | `os_configs_and_policies.md` §6 | BSD `pf` "`group != ula-net`"; Linux now matches the user | `pf` `user ula` + ICMP note (§4.6) |
| C10 | `ARCHITECTURE.md` §10 Windows W2 | presented as an isolated mode that "never steals focus" | W2 shares the human's window station; demote (§4.7) |
| C11 | `ARCHITECTURE.md` §10 macOS, `ulad-svc.md` §7 | `SMJobBless` | `SMAppService` or installer-placed `launchd` plist |
| C12 | `ula.md` Windows row | `\\.\pipe\ula-operator` "Administrators only", while Linux uses group `ula-operator` | local group `ula-operators` in the pipe DACL, plus a token check |
| C13 | `ARCHITECTURE.md` §10 package row | `brew install` as the macOS package path. Homebrew refuses root, so if `ula` owns the brew prefix the AI can replace programs the human runs. | brew prefix owned by a separate account driven only by the broker, or `.pkg` installs only (§4.4) |
| C14 | Tier B PAL rows in `plans/specs/02_tier_b/*` | macOS/Windows rows list raw tools (`hdiutil attach`, `Enable-NetAdapter`, …) without saying which account runs them | each row names the account and invariant per §4.9 (fixed 2026-12-20; summary table in §4.9) |

## 6. Groundwork on Linux (no behaviour change; can be done any time)

1. **Paths:** one `internal/paths` package (or PAL `Layout`) holding every `/etc/ula`, `/var/lib/ula`, `/var/log/ula`, `/run/ula` and `/usr/local/libexec/ula` path; tests assert that the Linux values do not change. **Done** 2026-12-20 (`internal/paths`, Linux values only; `TestLinuxLayoutUnchanged`).
2. **Reload:** an `operator.sock` verb `reload` next to `SIGHUP`, so Windows has a path. **Done** 2026-12-20 (`POST /v1/reload`; `ula secret` tries it before `SIGHUP`).
3. **CI:** add `GOOS=windows` to the cross-compile step (`peercred_other.go` keeps it failing closed). **Done** 2026-12-20 (`windows/amd64`).
4. **C helpers:** factor the Linux-only pieces behind `helpers/common` functions:
   - `ula_stage_copy` (`O_PATH`, `/proc/self/fd`),
   - `ula_exec_offline` (`unshare`),
   - the sandbox entry,
   - in-process SHA-256.

   The BSD port then replaces implementations, not call sites.
5. **Exit-code contract and `ULA_TEST_*` stripping:** keep them in the IPC protocol, not in shell conventions, so `ulad-svc` returns the same codes.

## 7. Readiness gates

A platform's privileged part may start only when its rows in §4 have no open **GAP** without an owner decision. Each platform ships with its own version of `tests/security_boundary_test.sh`.

| Gate | FreeBSD / OpenBSD (Milestone 4) | macOS | Windows |
| :--- | :--- | :--- | :--- |
| G1 boundary | broker peer auth; no Tier C `doas`; pinned-args check in `install.sh`/`ula doctor` | broker peer auth; no `sudoers` | pipe DACL + token check + squatting test; `ula` token privilege audit |
| G2 egress | `pf` `user ula` test incl. ICMP/raw negative | `pf` + Seatbelt worker profile (ICMP negative test), fail-closed start | WFP ALE filters, boot-time persistence, ICMP |
| G3 display | Xvfb cookie + VNC password test | M1 same; M2 gates in §4.11 | W1 isolation test; console mode: input lock blocks keyboard + touchpad on a laptop, Ctrl+Alt+Del pauses the task, crash of the lock process releases input, banner absent from captures |
| G4 installs | `.pkg` / `+CONTENTS` inspect, jail offline test; OpenBSD unsigned allowlist (§4.4.1) and offline-phase choice (§4.4.2) | `.pkg` inspect + sandbox-exec test | MSI table inspect; offline-phase choice (§4.4.2) incl. crash cleanup of the WFP filter |
| G5 sandbox | Capsicum / pledge fail-closed test | Seatbelt fail-closed or no privileged helpers | no privileges on `ula` token; `ula-tierb-svc` verbs |
| G6 docs | §5 contradictions fixed for the platform | same | same |

**Order:** BSD first. It reuses the broker, X11 stack and POSIX helpers, and forces the §6 refactors. macOS second. Windows last: it needs a new IPC transport, service broker, display mode and egress backend. It is tested on a real Windows installation, not in a VM (operator, 2027-01-01); ask the operator before each test there.

## 8. Owner decisions

1. **Windows display: decided** 2026-12-19. W1 where available. Elsewhere, an opt-in console mode with the local-input lock and Ctrl+Alt+Del as the stop button (§4.7.1). Remote operation goes through the dashboard from another device (§4.7.2).
2. **Windows/OpenBSD offline install phase: decided** 2026-12-19, an install-time choice (§4.4.2).
3. **OpenBSD unsigned local packages: decided** 2026-12-19, allowed with warning, approval, and a hash-keyed allowlist (§4.4.1).
4. **macOS native Aqua: decided** 2026-12-19, planned as an optional backend after M1 (§4.11); M3 dropped.
5. **macOS ICMP side channel: decided** 2026-12-19. Seatbelt on the worker tree by default, the machine-wide echo-request block as an install-time option, and a Network Extension filter post-MVP (§4.12).

All five decisions are recorded. The remaining "to verify" items are hardware/OS checks listed in the sections above; each must be done before that platform's gate.
