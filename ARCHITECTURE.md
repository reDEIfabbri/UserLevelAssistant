# UserLevelAssistant (`ula`) — Architecture & Engineering Specification

> **Related Documents**
> - **Companion Specifications**: [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md)
> - **UML Architecture Diagram**: [architecture_uml.drawio](uml/architecture_uml.drawio)
> - **Last Updated**: `2026-12-01`

---

## 1. Project Vision & Core Goals

**UserLevelAssistant (`ula`)** is a local, model-agnostic, subscription-agnostic, and **OS-agnostic** AI system engineering harness designed to run as its own dedicated OS user (`ula`)—originating from classic UNIX multi-user principles on Linux while extending cleanly across **FreeBSD/OpenBSD, macOS, and Windows** through a pluggable **Platform Abstraction Layer (PAL)**.

It isolates the assistant under its own OS account with tailored, passwordless administrative privileges—equipping the AI user with everything needed to operate asynchronously alongside a human operator on **older, quirky, or non-standard hardware and operating systems**.

### Key Objectives
1. **OS-Agnostic Core with Native Backends**: Keep the core daemon (`ulad`), CLI (`ula`), LLM router, task queue, and Web UI identical across platforms while delegating OS-specific user isolation, virtual displays, and package managers to dedicated backends.
2. **Repeatability & Zero-Friction Deployment**: Replace fragile one-off setups with repeatable, automated installation and deterministic task replay.
3. **Asynchronous System Administration**: Offload tedious OS setup, diagnostics, and integration tasks to an AI user that works continuously in the background.
4. **Documentation & Distro/OS Research**: Navigate local manuals (`man`, `info`, `/usr/share/doc/`, PowerShell `Get-Help`) as well as online/offline distribution and OS documentation (Arch Wiki, Debian Wiki, Gentoo Wiki, FreeBSD Handbook, Microsoft/Apple docs).
5. **Dependency-Safe Package Management**: Inspect available packages, versions, and optional dependencies (`optdepends` / `Recommends` / `Suggests`) and run dry-run simulations where supported to solve problems without causing dependency hell.
6. **Hardware, Driver & Kernel Intelligence**: Configure programs to work together on the target hardware/software environment, identify and build/install out-of-tree drivers (DKMS, AUR, firmware blobs, kexts/INF drivers), and identify the optimal kernel or OS configuration for the machine.
7. **Full Screen Visibility & Headless Readability**: Give the AI its own lightweight virtual display (`Xvfb` + `i3wm` on Linux/BSD, XQuartz / `Xvfb` + `i3wm` on macOS with optional Aqua fallback for native Cocoa apps, Child RDP / `CreateDesktopW` / `IddCx` on Windows) streamable locally via VLC or VNC, while logging every command, GUI action, and terminal buffer so an operator without a graphical login can inspect everything.
8. **Deterministic Reproducibility**: Every verified state-mutating step the AI takes must be captured cleanly (`reproduce.sh` on POSIX, `reproduce.ps1` on Windows) so it can be replayed automatically on another machine without the AI.
9. **Zero-Secret-Exposure & Anti-Leakage**: Enforce defense-in-depth (see [Section 4](#4-zero-secret-exposure--anti-leakage-security-architecture)) designed so passwords, private keys, certificates, and sensitive tokens are unreadable by the AI, kept out of LLM context and logs, and blocked from network exfiltration.

---

## 2. High-Level System Architecture

To balance **minimal RAM/CPU footprint on older hardware** with **extensibility for AI tooling**, the harness uses a three-layer hybrid architecture:

```
+-----------------------------------------------------------------------------------+
|                        HUMAN OPERATOR (Local or LAN)                              |
| CLI (`ula ask/status/logs/rollback`) | Web UI (127.0.0.1:8420) | VLC / VNC :5900  |
+-------------------+-----------------------------------+-------------------+-------+
                    | Unix Socket / HTTP API            | HTTP / WebSocket  | RFB / MPEG-TS
                    v                                   v                   v
+------------------------------------------------------------------------------------+
|OS ISOLATION: `ulad` (`UID ulad`,`GID ula-net`) + Workers (`UID ula`,`ula-worker`)  |
|                                                                                    |
|  +-----------------------------------------------------------------------------+   |
|  | Core Daemon (`ulad` - static Go/Rust, <15 MB RAM, UID `ulad`, GID `ula-net`)|   |
|  |  - Async Task Queue, Persistent Store (`state.json`) & State Machine        |   |
|  |  - BrainBackend Router (API Keys, OAuth Device, CLI Bridge, Local/LAN)      |   |
|  |  - Pre-Flight DLP Scrubber & Read-Only Wiki Proxy                           |   |
|  |  - Audit Logger, Rollback Engine & Script Compiler (`reproduce.sh` / `.ps1`)|   |
|  |  - On-Demand Stream Spawner (starts FFmpeg only when VLC connects)          |   |
|  +------+------------------------+-------------------------+-------------------+   |
|         |                        |                         |                       |
|         v                        v                         v                       |
|  +--------------------+  +-----------------------+  +----------------------------+ |
|  | 3-Tier Tool Suite  |  | Virtual Display (PAL) |  | Knowledge & HW Toolbelt    | |
|  |(`PRIVILEGE_TIERS`) |  | Linux/BSD: Xvfb :99 + |  | (`ula-worker.slice`,       | |
|  | - A: Groups/udev   |  |  i3wm+dmenu+tmux+vnc  |  |  no `ula-net` egress)      | |
|  | - B: setcap zero-  |  | macOS: XQuartz + i3wm |  | - man / info / Wiki proxy  | |
|  |      root binaries |  | - ula-see / ula-launch|  | - apt/pacman dry-run check | |
|  | - C: Narrow root   |  | - ula-gui / ula-uinput|  | - lspci/dmesg/net/socket   | |
|  |      helpers       |  |   CGEvent / SendInput |  |   & firewall analyzers     | |
|  +--------------------+  +-----------------------+  +----------------------------+ |
+------------------------------------------------------------------------------------+
```

### Platform Abstraction Layer (PAL) & Brain Abstraction
To stay OS-agnostic across **Linux, FreeBSD/OpenBSD, macOS, and Windows** without duplicating orchestration logic, `ulad` isolates OS mechanics behind three pluggable PAL interfaces (see [Section 10](#10-cross-platform--os-agnostic-design-linux-bsd-macos-windows) and [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md)), paired with a pluggable **`BrainBackend`**:
- **`PrivilegeBackend`**: Provisions the isolated `ula` user account, enforces the 3-tier least-privilege escalation ladder (Tier A unprivileged groups -> Tier B scoped capabilities -> Tier C narrow root helpers), and snapshots system configuration before mutations.
- **`VirtualDisplayBackend`**: Manages the isolated virtual screen, window lifecycle, synthetic mouse/keyboard injection, and zero-idle-CPU stream export to VLC/VNC/Web UI.
- **`SystemPackageBackend`**: Wraps non-interactive package management, dry-run dependency checks, local manual/documentation lookup, hardware/driver introspection, and reproducible script emission (`reproduce.sh` / `reproduce.ps1`).
- **`BrainBackend`**: Abstracts model and subscription transport (`http_api`, `oauth_device`, `cli_bridge`, `local_lan`) and quota/rolling-window scheduling strictly inside `ulad` (`GID ula-net`, see [Section 8](#8-model-and-subscription-agnostic-brain-architecture-brainbackend)).

### Architectural Decisions

1. **Hybrid Runtime Stack (`Go/Rust + POSIX sh / PowerShell + Optional Python`)**:
   - **Static Core Daemons (`ulad`, `ula-worker`, `ula-tierc-broker`, and `ula` CLI in Go)**:
     - Cross-compiles to static binaries (`x86_64`, `i386`/`i686`, `armv7l`, `aarch64`, `riscv64`) across Linux, BSD, macOS (`darwin`), and Windows (`windows`) with zero dynamic runtime dependencies.
     - `ulad` consumes ~10–15 MB RAM idle and hosts split local IPC endpoints with kernel **`SO_PEERCRED`** UID/GID authentication (`StartUnixHTTPWithAuth` / `StartDocProxyWithAuth` in `internal/ipc/ipc.go`): operator socket `/run/ula/operator.sock` (group `ula-operator`), worker socket `/run/ula/worker.sock` (`UID ula`), and `AF_UNIX` documentation proxy `/run/ula/doc-proxy.sock` (`UID ula`), alongside the Web Dashboard and on-demand FFmpeg stream proxy.
     - On native Linux `systemd` installs, `ula-worker.service` (`UID ula`, `GID ula`, `Slice=ula-worker.slice`) owns `/run/ula/x11` (`ula-x11-session`), long-polls `/run/ula/worker.sock` (`GET /v1/jobs/next`, `POST /v1/jobs/result`) to execute Tier A/B helpers (`0750 root:ula` + `setcap`/`setgid`), while Tier C helpers run via the root `ula-tierc-broker` (accepting jobs only from `UID ulad`), without weakening `ulad.service`'s `NoNewPrivileges=yes` / `ProtectHome=yes` confinement.
   - **Native Shell Scripts (`sh` / PowerShell)**:
     - POSIX shell (`sh`) powers `install.sh`, distro detection, X11 session initialization, hardware probing scripts, package-manager wrappers, and exported `reproduce.sh` scripts on UNIX-like hosts; PowerShell (`install.ps1` / `reproduce.ps1`) fills the equivalent role on Windows.
   - **Optional Modular Python Skills/Plugins**:
     - Used only when Python 3 is available for heavier tasks (e.g., HTML-to-Markdown wiki parsing or structured log analysis), with clean native shell fallbacks on minimal installations.

2. **Asynchronous Operator Interfaces**:
   - **Local CLI Client (`ula`) over Operator Socket / Named Pipe (`/run/ula/operator.sock`, `ulad`-owned `0666` guarded by kernel `SO_PEERCRED`)**:
     - Strictly restricted to members of `ula-operator` (excluding `UID ula` so the AI worker can never self-approve tasks via `ula approve` or mutate vault/config settings):
     - `ula ask "<task>"` — Enqueue an asynchronous task.
     - `ula status` — Inspect active, queued, and completed tasks.
     - `ula logs [-f] <task-id>` — Read structured logs from any headless TTY / console.
     - `ula fetch-log [-n <count>] [<task-id>]` — List files downloaded with `ula-fetch`.
     - `ula approve <task-id>` — Approve gated high-risk operations (if configured).
     - `ula export <task-id>` — Export `reproduce.sh` (or `reproduce.ps1`) and config patches.
   - **Lightweight Local Web Dashboard (`127.0.0.1:8420`)**:
     - Embedded single-binary HTTP/WebSocket dashboard showing the task queue, live terminal/audit log stream, and embedded virtual screen view (state-mutating routes such as `approve`, `secret`, and `config` require operator token authentication).

3. **Target Platforms & Initial Priority**:
   - **Phase 1 Priority (Linux)**: **Debian / Ubuntu family** (`apt-get`, `apt-cache`, `dpkg`) and **Arch Linux family** (`pacman`, `pactree`, `makepkg`/AUR), with automatic distro detection (`/etc/os-release`) extending cleanly to Alpine, Void, and Fedora.
   - **Cross-Platform Targets**: FreeBSD/OpenBSD, macOS (`Darwin`), and Windows (`Win32 / NT`) implemented via the PAL backends so the exact same daemon and workflow run on every OS.

---

## 3. OS User & Modular Least-Privilege Model (Zero-Root-First)

The assistant is split across **two distinct OS users** plus the human operator group (`ula-operator`), governed by the **3-Tier Modular Toolset** specified in full detail in [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) and modeled in [architecture_uml.drawio](uml/architecture_uml.drawio):
- **Core Daemon (`UID ulad`, `GID ula-net`, `ulad.service`)**: Runs under its own locked service user (`UID ulad != UID ula`) so AI workers can never `ptrace`, signal, or inspect `/proc/<ulad-pid>/mem` to extract credentials. Owns the `BrainBackend` router, `AF_UNIX` Read-Only Documentation Proxy, DLP scrubber, context fact cache, task logs, and task scheduler; holds the sole group permission (`GID ula-net`) allowed to initiate outbound LLM/proxy network sockets.
- **AI Workers (`UID ula`, `GID ula`, `ula-worker.slice`, no `ula-net`, no `ula-operator`)**: Runs interactive terminals, X11 `:99` display tools, builds, and single-purpose helpers; strictly confined behind the Layer 4 egress firewall and blocked from `operator.sock`, daemon credentials, and `ulad` process memory.

### 3-Tier Privilege Escalation Ladder (Summary)
Following classic UNIX modularity, every helper in `/usr/local/libexec/ula/` (`0750 root:ula`) performs **one narrow job** with the lowest privilege tier possible:

#### 1. Tier A & Tier B First — Zero `UID 0` Elevation
- **Tier A (Unprivileged Groups, `udev` ACLs, `:99` & Safe Filesystem `ula-fs`)**: `ula` belongs only to `rfkill` (plus optional `dialout`/`uucp`), backed by `/etc/udev/rules.d/90-ula.rules` (`0660` for `/dev/rfkill`), alongside unprivileged `:99` display perception via `ula-see` and Layer 1/workspace-confined filesystem access via `ula-fs`. Explicitly **excluded** from `video`, `audio` and `render` (camera, console framebuffer and microphone nodes; sound/camera metadata comes from Tier B `ula-av-diag`), `input` (prevents keylogging physical `/dev/input/event*` devices), raw `uinput`, `root`, `wheel`, `sudo`, `adm`, `systemd-journal`, `shadow`, `disk`, `kmem`, `docker`, `lxd`, and `ula-net`.
- **Tier B (22 Single-Purpose `setcap` / `setgid` / D-Bus Helpers Across 6 Domains — Zero `UID 0`)**: Tiny compiled helpers hardened at startup with `PR_SET_NO_NEW_PRIVS`, **Landlock LSM** subtree confinement, and **`seccomp-bpf`** syscall filtering (see [PRIVILEGE_TIERS.md §3](PRIVILEGE_TIERS.md#L128-L360)):
  - *Kernel, Crash & Locks*: `ula-dmesg` (`cap_syslog=ep`), `ula-crash-irq-diag` (`pstore`/`edac`/IRQ RO), `ula-proc-diag` (lock owners via `/proc/locks`, device/lock holders via a directory-only scanner child, `D`-state tasks, PSI; no PID arguments).
  - *Services & Filtered Journal*: `ula-journal` (`2750 root:systemd-journal` + ACL `u:ula:rx`, blocks `auth`/`authpriv`/`sshd`/human logs), `ula-svc` (System D-Bus lifecycle excluding protected units).
  - *Board, ACPI, USB, GPU & Power*: `ula-pci-diag`, `ula-dmi-acpi` (SMBIOS/ACPI/GPE RO), `ula-usb-ctl` (USB reset/autosuspend/rebind; refuses input devices, hubs and disks in use), `ula-power-thermal` (temperatures, throttling, battery RO; governor/turbo/ASPM until reboot), `ula-gpu-diag` (connectors, EDID, clocks from sysfs; ring and display state from single debugfs files, RO), `ula-kmod` (installed modules only, always asks; keeps the drivers of disks and input devices).
  - *Networking, Sockets, Firewall & BT*: `ula-net-diag` (ICMP/ARP/PMTUD/DHCP dry-run/LLDP), `ula-net-ctl` (`netfilter` blocked), `ula-sock-diag` (socket-to-PID mapping by a directory-only scanner child), `ula-fw-diag` (RO `nftables`/`iptables`), `ula-bt-ctl` (`AF_BLUETOOTH`, ACL/SCO payload filtered).
  - *Storage, FS & Safe Mounts*: `ula-smart-diag` (SMART RO), `ula-fs-diag` (UUID/superblock/RAID/LVM headers only), `ula-mount-ctl` (Tier C via the broker; workspace images and removable disks on `/run/ula/mounts/*`, always `ro,nosuid,nodev,noexec`).
  - *Input, Real-Time & RTC Clock*: `ula-uinput` (`2750 root:ula-uinput` + ACL `u:ula:rx`, pinned to `ID_SEAT=seat-ula`), `ula-input-diag` (`2750 root:input`; opens a device only for axis ranges, then has no system call left that returns events, held keys or switches), `ula-rt-test` (wake-up delay at `rtprio <= 80` in processes that can only sleep; nice/ioprio of `ula` processes), `ula-time-ctl` (clock status; forward-only step to a time that `ula` cannot forge).

#### 2. Tier C — Root Broker for `ulad` (`ula-tierc-broker`, Narrow Root Helpers Only)
Where `euid == 0` is strictly required by the kernel or package database, the 9 discrete single-purpose Tier C binaries in `/usr/local/libexec/ula/` (`ula-etc-snapshot`, `ula-etc-patch`, `ula-pkg-install`, `ula-pkg-local`, `ula-fw-install`, `ula-cert-op`, `ula-fsck`, `ula-kmod`, `ula-mount-ctl`; see [PRIVILEGE_TIERS.md §4](PRIVILEGE_TIERS.md)) run only through the root broker:
- **Tier C root broker (`ula-tierc-broker`)**: `UID ula` has **no** `sudo` rights. A small root service (`ula-tierc-broker.service`, `Slice=ula-worker.slice` so the Layer 4 egress rules still apply to helpers and package scriptlets) listens on `/run/ula/tierc.sock` and accepts jobs **only** from `UID ulad` (and root) via `SO_PEERCRED`. It runs only the 9 Tier C helpers (`0700 root:root` in `/usr/local/libexec/ula/`, not executable by `UID ula`) with a fixed root environment (`PATH`, `DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none`, `NEEDRESTART_MODE=a`). Because the AI's UID has no path to root, `ulad`'s approval gate is authoritative (an earlier design used `/etc/sudoers.d/90-ula` for `UID ula`, which let the AI bypass the gate from its `:99` shell; `install.sh` now removes that file).
- **No raw package managers or shells**: the broker refuses every tool that is not one of the 9 Tier C helpers, so raw `apt-get`, `dpkg`, `pacman`, `dd`, or shells can never be run as root, and flags like `APT::Update::Pre-Invoke` / `dpkg --pre-invoke` cannot bypass dry-run checks, git snapshots, secret denylists, or `reproduce.sh` logging.

#### 3. Non-Interactive Package Management (`ula-pkg-install` & `ula-pkg-local`)
Even when run non-interactively as root, package managers can hang on `[Y/n]` prompts, `debconf` ncurses dialogs, or modified-conffile questions. Package operations run a dry-run unprivileged first and then elevate strictly through Tier C `ula-pkg-install` or `ula-pkg-local`:

- **Debian / Ubuntu (`apt-get` / `dpkg`)**:
  ```sh
  # Step 1: Mandatory dry-run simulation (unprivileged Tier A) to detect conflicts/removals
  apt-get -s install <pkg>

  # Step 2: Audited, passwordless, promptless install via Tier C ula-pkg-install
  ula-pkg-install -- <pkg>   # sent by ulad to ula-tierc-broker
  ```
- **Arch Linux (`pacman` & AUR `makepkg`)**:
  ```sh
  # Step 1: Mandatory dry-run dependency & conflict inspection (unprivileged Tier A)
  pacman -Sp --print-format '%n %v' <pkg>

  # Step 2: Audited official repo install via Tier C ula-pkg-install
  ula-pkg-install -- <pkg>   # sent by ulad to ula-tierc-broker
  ```
  - Because Arch's `makepkg` refuses to run as `root`, `ula` builds AUR PKGBUILDs unprivileged with plain `makepkg` (no `-s`/`-i`), installs any dependencies with `ula-pkg-install`, then runs `ula-pkg-local inspect` and `ula-pkg-local install` on the built archive (the same for locally built DKMS `.deb` files). `ulad` always asks the operator before `ula-pkg-local install`, shows its own inspect report (metadata, files, full install scripts) in the request, and pins the archive's SHA-256. The helper refuses setuid files and files in protected paths, and installs offline in an empty network namespace.

#### 4. Deny-by-Default Polkit Rule (`/etc/polkit-1/rules.d/90-ula.rules`)
Polkit authorizes the **user**, not the calling program. Anything the rule grants to `UID ula` is also available from the AI's own `:99` shell (`systemctl`, `nmcli`, `busctl`), so helper-side checks in `ula-svc` are convenience, not a boundary. The rule therefore **denies everything for `ula`** except a short list of grants that are safe when called directly (full rule: [`configs/90-ula.rules.polkit`](configs/90-ula.rules.polkit)):

| Granted to `ula` | Denied to `ula` (root or secret-leak primitives) |
| :--- | :--- |
| `systemd1.manage-units` only when `verb` ∈ {`start`, `stop`, `restart`, `reload`, `try-restart`, `reload-or-*`} **and** `unit` ∈ `ULA_MANAGED_UNITS` (explicit, host-editable list) | `manage-units` without a matching unit (covers `systemd-run` transient units, `debug-shell.service`, `emergency`/`rescue`/`poweroff` targets, display-manager aliases) |
| `systemd1.reload-daemon` (`ula` cannot write unit files) | `manage-unit-files` (`enable`/`link`/`mask`), `set-environment` (`LD_PRELOAD` for later services) |
| `timedate1.set-timezone` / `set-ntp`, `locale1.*` setters, `hostname1.*` setters | `timedate1.set-time` / `set-local-rtc` (use forward-only `ula-time-ctl`) |
| `NetworkManager.network-control`, `enable-disable-*`, `wifi.scan`, `reload` | `NetworkManager.settings.modify.*` (`GetSecrets` returns stored PSKs/VPN keys; system profiles are written via `ula-etc-patch`) |
| — | all `udisks2.*`, `policykit.exec`, `login1.*`, any action not listed |

`tests/js/polkit_rule_test.js` evaluates the shipped rule against these cases in `tests/security_boundary_test.sh`.

#### 5. Programmatic Safety Guardrails Across Tier B & Tier C Helpers
Because password prompts are removed, safety is enforced deterministically inside each single-purpose helper in `/usr/local/libexec/ula/` (and `ulad-svc`'s 6 RPC verbs on Windows), paired with [Section 4](#4-zero-secret-exposure--anti-leakage-security-architecture):
1. **Startup Self-Confinement (`PR_SET_NO_NEW_PRIVS` + `Landlock LSM` + `seccomp-bpf`)**: Tier B helpers drop unneeded capabilities, confine VFS access to one target subtree, block `execve` / `SYS_ptrace`, leave `ula-input-diag` no read-type syscall after its one device open, keep `CAP_SYS_PTRACE` only in directory-only scanner children (`ula-sock-diag`, `ula-proc-diag`), block netlink writes (`ula-fw-diag`), and enforce forward-only clock steps (`ula-time-ctl`).
2. **Automatic Pre/Post Snapshots (`ula-etc-snapshot`)**: Commits sanitized `/etc` configs and installed package manifests to `/var/lib/ula/config-history.git` before and after system mutations without recording secret files.
3. **Dry-Run & Cascade Protection (`ula-pkg-install` / `ula-pkg-local`)**: Parses `apt-get -s` / `pacman` plans and aborts if an operation attempts to remove essential base packages (`systemd`, active `linux-image-*` / `linux`, `sudo`, `openssh-server`, core networking).
4. **Destructive Disk & Mount Guard**: No Tier B/C tool exposes raw block-device formatting or writes (`mkfs`, `dd` targeting `/dev/*`, `wipefs`, destructive `fdisk`/`parted`); `ula-smart-diag` and `ula-fs-diag` are strictly read-only, and `ula-mount-ctl` mounts exclusively under `/run/ula/mounts/<name>` with `ro,nosuid,nodev,noexec`.
5. **Secret Read & Exfiltration Block (`ula-etc-patch` / `ula-cert-op` / `ula-journal`)**: Rejects reads, writes, or diffs targeting protected credential stores, `authpriv`/`sshd`/human logs, human home directories, or private keys (see Layer 1 below).
6. **Egress Confinement Preservation**: Both Tier B (`setcap`/`setgid`) and Tier C (`UID 0`) helpers remain attached to the caller's `ula-worker.slice` cgroupv2 (without `GID ula-net`), ensuring even `UID 0` package hooks or post-install scripts cannot bypass the Layer 4 egress firewall.

---

## 4. Zero-Secret-Exposure & Anti-Leakage Security Architecture

> [!NOTE]
> **Pre-1.0 Hardening Scope**: This section describes the target five-layer defense-in-depth design. For currently enforced boundaries and open Phase 2 hardening items, see [`.github/SECURITY.md`](.github/SECURITY.md).

To help ensure that **passwords, private keys/certificates, and sensitive credentials are not disclosed to the AI, written to logs, or sent over the internet**, `ula` enforces five defense-in-depth layers. Even if an operator uses a remote cloud LLM or an external package/wiki lookup, sensitive material stays isolated on the `ulad`/root side of the boundary.

```
+---------------------------------------------------------------------------------+
|                         HUMAN OPERATOR / ROOT-ONLY BOUNDARY                     |
|  `ula secret set <name>` -> ulad -> /var/lib/ula/secrets.vault (0600 ulad)      |
|  `ula-cert-op` -> generates/installs TLS/SSH/WG keys (returns pubkey/hash only) |
+---------------------------------------+-----------------------------------------+
                                        | Substitutes {{ULA_SECRET:<name>}} ONLY
                                        v inside root-owned config at apply time
+---------------------------------------------------------------------------------+
|  Tier B (`setcap`) & Tier C (`/usr/local/libexec/ula/ula-*` / `ulad-svc` RPC)   |
|   - Layer 1: Hard path/API denylist (shadow, ~/.ssh, privkey.pem, SAM, /proc)   |
|   - Layer 2: Blind secret injection (`ula-etc-patch`) + `ula-cert-op`           |
|   - Layer 5: Sanitized git snapshots via `ula-etc-snapshot` (no *.key/*.psk)    |
+---------------------------------------+-----------------------------------------+
                                        | Tool stdout / diffs (never raw secrets)
                                        v
+---------------------------------------------------------------------------------+
|  `ulad` (`UID ulad`, `GID ula-net`) vs. AI Workers (`UID ula`, `ula-worker.slice`)|
|   - Layer 3: Pre-Flight DLP Scrubber (strips PEM blocks, hashes, vault bytes)   |
|   - Layer 4: Worker Egress Firewall (`ula-worker.slice`, skgid != `ula-net`) +  |
|              `AF_UNIX` Doc Proxy + `strict_local_llm` (loopback/LAN-only)       |
+---------------------------------------------------------------------------------+
```

### Layer 1: OS & Wrapper Hard Denylist (The AI Cannot Read Secrets or Private Keys)
The `ula` worker processes run unprivileged as `UID ula` (isolated from `UID ulad` to block `ptrace` and `/proc/<ulad-pid>/mem` inspection, and excluded from `ula-net` and `ula-operator`). OS ACLs, Tier B capability constraints, and Tier C single-purpose helpers (see [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md)) enforce a hard **deny-read / deny-copy / deny-diff** policy on sensitive paths and APIs:
- **Password & Auth Databases**: `/etc/shadow`, `/etc/gshadow`, `/etc/security/opasswd`, `/etc/master.passwd` (BSD), macOS `/var/db/dslocal/nodes/Default/users/*`, Windows SAM/LSASS hives.
- **ULA Vault & Daemon LLM / Subscription Credentials**: `/var/lib/ula/secrets.vault` (`0600 ulad`, the single vault: written only by `ulad`, read by `ulad` and by root Tier C helpers via `ula-tierc-broker`; **plaintext**, protected by file mode and UID separation, not encrypted at rest) and `/var/lib/ula-net/*` (`0700 ulad:ula-net`, holding isolated OAuth/CLI subscription session tokens for `cli_bridge` and `oauth_device`)—preventing `UID ula` AI worker shells or tools from reading LLM `api_key` values or subscription OAuth tokens.
- **Human User Home Directories**: `/home/<human>/*`, `/root/*`, `/Users/<human>/*`, `C:\Users\<human>\*`—explicitly blocking access to `~/.ssh`, `~/.gnupg`, `~/.aws`, `~/.kube`, browser credential stores, OS keyrings, `.env`, `.netrc`, and `.git-credentials`.
- **Private Keys, Certificates & Network Credentials**: `/etc/ssl/private/*`, `/etc/letsencrypt/live/*/privkey.pem`, `/etc/letsencrypt/archive/*/privkey*.pem`, `/etc/ssh/ssh_host_*_key`, `/etc/wireguard/*.key`, `/etc/NetworkManager/system-connections/*`, `/var/lib/iwd/*.psk`, and Windows Certificate Store private-key exports.
- **Process & Kernel Memory**: `/proc/*/environ`, `/proc/*/mem`, `/proc/kcore`, and kernel keyrings.

### Layer 2: Blind Secret Injection via Opaque Handles (`{{ULA_SECRET:<name>}}`)
When a configuration genuinely requires a password, Wi-Fi PSK, or API credential, the AI never touches the plaintext secret:
1. **Single Daemon-Owned Vault**: The operator (member of `ula-operator`) registers secrets with `ula secret set <name>` (or the Web UI / `ula auth login`); `ulad` is the only writer of `/var/lib/ula/secrets.vault` (`0600 ulad`). The file is plaintext: it is protected by its mode and by UID separation (`UID ula` cannot read it, `ula-fs` denies `*/secrets.vault`), not by encryption. Runtime-only values (the Web UI token, an API key passed via config/env) are scrubbed but never written to it. Older installs' `/etc/ula/secrets.vault` is merged into it and removed by `install.sh`.
2. **Opaque Handles Only**: `ulad` projects registered secret handle names (`SECRETS=[{{ULA_SECRET:<name>}}]`) into the AI's `FactSheet` (`os_state.kv`), while human operators list secret names via `ula secret list` (`UID ula` cannot reach `operator.sock`). The AI writes configuration templates or commands using placeholders such as `{{ULA_SECRET:wifi_home_psk}}`.
3. **In-Memory Root Substitution (`ula-etc-patch`)**: At execution time, Tier C `ula-etc-patch` (or `ulad-svc` on Windows) resolves `{{ULA_SECRET:<name>}}` in memory and writes the resolved file directly with strict root ownership/permissions (`0600`/`0640`). The plaintext value never enters the LLM context, virtual X11 terminal buffer, `audit.jsonl`, or `reproduce.sh`.
4. **Opaque Key & Certificate Helper (`ula-cert-op`)**: TLS, SSH, and WireGuard keypairs are generated or installed entirely inside Tier C `ula-cert-op` (`0600`), returning **only the public certificate, public key, or SHA-256 fingerprint** back to the AI for validation and wiring.

### Layer 3: Pre-Flight DLP Scrubber (Outbound Context & Log Redaction)
Every tool stdout/stderr stream, file snippet, and `/etc` diff passes through a deterministic Data Loss Prevention (DLP) scrubber inside `ulad` (`UID ulad`) **before** it can reach the LLM router, the virtual display terminal, the Web UI, or disk logs:
- **Key & Block Stripping**: Detects and redacts PEM/OpenSSH/PGP private key blocks (`-----BEGIN ... PRIVATE KEY-----`).
- **Pattern & Entropy Redaction**: Redacts JWTs, Bearer tokens, common API key prefixes, high-entropy secret strings, UNIX crypt hashes (`$6$`, `$y$`, `$2b$`), and key-value patterns (`password=`, `psk=`, `secret=`, `private_key=`).
- **In-Memory Vault Aho-Corasick Matching**: `ulad` loads `/var/lib/ula/secrets.vault` at startup (and on `SIGHUP` / every `ula secret set`) into an in-memory Aho-Corasick automaton—matching exact and Base64-encoded vault values across outbound buffers and replacing any accidental exposure with `{{ULA_SECRET:<name>}}`.

### Layer 4: Network Egress Firewall & `AF_UNIX` Read-Only Wiki Proxy (Exfiltration Prevention)
Even if an AI model is compromised via prompt injection (e.g., from a malicious webpage or package README), the OS prevents arbitrary network exfiltration—covering **both** unprivileged `UID ula` worker processes (Tier A/B) and elevated `UID 0` child commands executed via Tier C helpers:
- **Cgroup & Group-Scoped Egress Firewall**: On Linux, `nftables` filters on `socket cgroupv2` (`ula-worker.slice`) and `meta skgid != ula-net` (with equivalent process-group/service firewall rules on BSD/macOS/Windows) to drop **all** outbound IP traffic from worker sockets: TCP, UDP, routed ICMP and raw IP (including localhost TCP, except replies from the local `x11vnc` on `:5900`, X11 TCP to `127.0.0.1:6099` for the `:99` fallback, and on-link ICMP with TTL/hop limit 1 for gateway diagnostics) and block arbitrary uploads from AI worker shells, X11 apps, Tier B tools, and Tier C subprocesses. Only the `ulad` core daemon (`UID ulad`, `GID ula-net`) holds permission to open outbound network sockets to the configured LLM API endpoint or upstream documentation proxy targets.
- **Operator-Configured Fetch Path (`[fetch]` in `/etc/ula/config.toml`, `internal/fetch`)**: Because nothing in `ula-worker.slice` can reach the network, `ulad` downloads on the worker's behalf under one policy with four modes: `off`, `allowlist` (only `allowed_hosts`, e.g. a company's own mirrors), `sources` (default: hosts of the configured apt/pacman sources plus `allowed_hosts`) and `any` (any public host). Two entry points share it:
  - **Package proxy** (`127.0.0.1:3142`): `ula-tierc-broker --fetch-proxy` exports `http_proxy`/`https_proxy` to Tier C helpers, so `apt-get`/`pacman` fetch through `ulad`. The egress ruleset accepts `:3142` only **after** the `skuid "ula"` drop, so root package jobs in the slice can use it while the AI's own UID cannot. Only the download phase uses it: `ula-pkg-install` then installs from the cache with no proxy variables in an empty network namespace, so package scriptlets have no network.
  - **`ula-fetch <url> [--out <name>]`**: a tool executed inside `ulad` (no binary) that saves into `/var/lib/ula/workspace/downloads/` (`0644`, readable by the worker) for AUR snapshots, sources and firmware.
  - Both allow only `GET`/`HEAD` (and `CONNECT` to `allowed_ports` for HTTPS), re-check every redirect hop, cap size at `max_bytes`, refuse URLs containing vault secrets (DLP), and refuse loopback/private/link-local addresses at connect time unless the host is explicitly listed (blocks DNS answers that point at `ulad`'s own Web UI). Package signatures remain the integrity guarantee; scriptlets stay offline because the install phase runs in an empty network namespace without the proxy variables.
- **`AF_UNIX` Read-Only Documentation Proxy**: Because `ula-worker.slice` permits zero TCP/UDP egress, `ula-doc` connects exclusively to a local Unix domain socket (`/run/ula/doc-proxy.sock`, `ulad`-owned `0666` guarded at `accept()` via kernel `SO_PEERCRED` for `UID ula`/`ulad`) hosted by `ulad` (`UID ulad`, `GID ula-net`). The proxy permits only `GET`/`HEAD` requests to whitelisted documentation domains (Arch/Debian/Gentoo wikis, FreeBSD Handbook, `manpages.debian.org`), enforces pre-flight DLP slug validation (`scrubber.Scrub(topic) == topic`) to block URL-path secret exfiltration, blocks arbitrary query strings and cross-domain redirects, and performs **zero** outbound WAN requests whenever `strict_local_llm = true` (serving strictly local manuals/docs and `/var/cache/ula/docs-offline`).
- **`strict_local_llm` Mode**: An explicit toggle in `/etc/ula/config.toml` that locks all LLM API traffic strictly to loopback (`127.0.0.1`) or a designated RFC 1918 / Tailscale CGNAT (`100.64.0.0/10`) inference server—designed so system context stays within the local network.

### Layer 5: Git Snapshot & Reproducibility Sanitization
- `/var/lib/ula/config-history.git` enforces a strict `.gitignore` excluding `/etc/shadow*`, `/etc/gshadow*`, `/etc/ssl/private/*`, `*.key`, `*.psk`, and Wi-Fi profiles (NetworkManager, wpa_supplicant, iwd) so private material, including secrets injected by `ula-etc-patch`, is never committed. Wi-Fi profiles roll back from a root-only copy kept for the newest 10 snapshots, so old secret values age out instead of staying in history.
- Exported `reproduce.sh` / `reproduce.ps1` scripts and `patches/` retain only opaque `{{ULA_SECRET:<name>}}` placeholders (prompting or reading from the target machine's local vault at replay time).

---

## 5. Virtual X11 Display, AI Screen Perception, Input Control & Low-Resource Streaming

Everything the AI runs—both non-secret CLI work and GUI interaction—is rendered onto the isolated virtual display (`:99` via X11 on Linux/BSD and XQuartz/`Xvfb` + `i3wm` on macOS, or the native Win32/WSL2 and optional Aqua `VirtualDisplayBackend` described in [Section 10](#10-cross-platform--os-agnostic-design-linux-bsd-macos-windows) with identical HUD and terminal visibility guarantees) so both **the operator** (via VLC/VNC/logs) and **the AI itself** (via `ula-see`) can inspect and drive GUIs reliably.

### Minimal X11 Stack (~25–40 MB Total RAM)
- **Display Server & Loopback Fallback (`ula-x11-session`)**: Starts `Xvfb :99 -screen 0 1280x720x24 -auth <run-dir>/xauth -nolisten tcp` (configurable via `ULA_DISPLAY_RES`, e.g., `1280x720x16` on RAM-constrained hosts) when `/tmp/.X11-unix` is writable and not blocked by an unowned stale socket. If `/tmp/.X11-unix` is read-only or unavailable, `ula-x11-session` automatically falls back to `Xvfb :99 -auth <run-dir>/xauth -nolisten unix -listen tcp` (`127.0.0.1:99`) and writes the active display string (`:99` or `127.0.0.1:99`) to `/run/ula/x11/display` (or `/run/ula/display`), which `Streamer` (`DisplayFiles`) resolves dynamically on stream connect while `configs/ulad.service` exposes host X11 sockets via `BindPaths=-/tmp/.X11-unix` inside `PrivateTmp=yes`. **Access control**: `ula-x11-session` first writes an MIT-MAGIC-COOKIE (FamilyWild entry, `mcookie` + `xauth`) to `<run-dir>/xauth` (`0600`, owned by `ula`, ACL `u:ulad:r` for the `ffmpeg` live stream) and starts Xvfb with `-auth` instead of `-ac`; it refuses to start without `xauth`. Clients get `XAUTHORITY` from the session, `ula-worker.service`, `ulad`'s helper environment, and `ula-launch`.
- **Window Manager**: `i3` (`i3wm`) with `dmenu` / `rofi` keybindings (`$mod+d` / `Mod4+d` -> `dmenu_run`, `$mod+Return` -> `kitty`/`xterm`, complemented by Tier A `ula-launch`) and a minimal configuration:
  - **Workspace Layout**: Left tile holds an always-visible `xterm` / `st` attached to `tmux -S /run/ula/x11/tmux.sock` (or `/run/ula/tmux.sock` in standalone/Docker) where `ulad`/`ula-worker` narrate DLP-scrubbed step summaries (`[step N] ...` showing unexpanded `{{ULA_SECRET:<name>}}` handles); raw X11 windows and direct interactive terminal output on `:99` render unmediated on `Xvfb`/VNC, reinforcing why plaintext vault secrets are never handed to `UID ula`. Right tile hosts GUI configuration utilities or the interactive `ula-x11-panel.py` (`tkinter` 5-widget control panel `#1..#5` with a live mouse-kinematics trace canvas and `panel-events.log` audit feed).
  - **Bottom `i3bar` HUD**: Live status strip showing `Task ID | Current Step | Active Model | Last Input Action | CPU/RAM`.

### 4-Tier AI Screen Perception Pipeline (`ula-see`)
Because `ula` must remain light on legacy hardware and work with **text-only** models as well as **vision-capable** `BrainBackend` subscriptions without burning tokens on full-screen images every turn, `ula-see` (`/usr/local/libexec/ula/ula-see`, Tier A unprivileged) observes `:99` (or native macOS/Windows PAL display) progressively:

```
+-----------------------------------------------------------------------------------+
|                AI PERCEPTION PIPELINE (`ula-see` on `:99` / PAL)                  |
|                                                                                   |
|  Tier 1: WM & X11 Window Tree (`i3-msg -t get_tree`, `xwininfo`, `xprop`)         |
|          -> Exact window list, titles, dialogs, focus, & (x,y,w,h) geometry       |
|                                        |                                          |
|  Tier 2: OS Accessibility Widget Tree (AT-SPI2 / Win32 UIA / macOS AXAPI)         |
|          -> Numbered interactive elements: [#1 Button "Apply" (420,310 80x28)]    |
|                                        |                                          |
|  Tier 3: Text Buffer & Local OCR (`tmux capture-pane` + `tesseract` TSV bboxes)   |
|          -> Exact TUI/ncurses grid + OCR text coordinates for legacy X11 GUIs     |
|                                        |                                          |
|  Tier 4: Set-of-Mark (SoM) Vision Snapshot (`import`/`xwd` + `[#N]` overlays)     |
|          -> Cropped, low-token WebP/PNG with numbered tags for Vision LLMs        |
+----------------------------------------+------------------------------------------+
                                         | (Password fields masked; Layer 3 DLP)
                                         v
                    `ulad` BrainBackend (Text-Only OR Vision LLMs)
```

1. **Tier 1 — Window Manager & Geometry Tree (`ula-see --tree`)**: Loads `libX11.so.6` via `dlopen()` prior to `seccomp-bpf` lockdown to query live X11 windows in-process (`XQueryTree`, `XFetchName`, `XGetGeometry`, `XTranslateCoordinates`) without spawning `execve` subprocesses (or via `i3-msg -t get_tree` / `xwininfo` / `CGWindowListCopyWindowInfo` / `EnumWindows`) for zero-pixel window titles, modal dialogs, and `(x, y, w, h)` bounding boxes.
2. **Tier 2 — Accessibility Widget DOM (`ula-see --widgets`)**: Connects to `ula`'s isolated AT-SPI2 bus (`org.a11y.atspi`, or `ula-see-cache.json` under `/run/ula/x11/` / `/run/ula/` published by `:99` panels / UIA / AXAPI) to emit a compact numbered DOM (`[#1 Button "Apply" ...]`, `[#2 ATSPI_ROLE_PASSWORD_TEXT ...]`) usable by **text-only LLMs** in ~200 tokens and clicked deterministically via `ula-gui click #N`.
3. **Tier 3 — `tmux` Grid Capture & Local OCR (`ula-see --pane` / `--ocr`)**: Reads interactive ncurses/TUI tools (`make menuconfig`, `alsamixer`, `nmtui`) via `tmux capture-pane` (`--pane`), and falls back to window-cropped local `tesseract --psm 11` TSV bounding boxes (`--ocr`) for legacy Motif/Tk/FLTK/Java GUIs lacking accessibility metadata.
4. **Tier 4 — Set-of-Mark Snapshots & Perceptual Frame Diff (`ula-see --som` / `--diff`)**: When visual layout matters and a vision-capable `BrainBackend` is active, crops the active window into a lightweight WebP/PNG annotated with `[1]`, `[2]` target badges and a coordinate ruler—and runs a sub-millisecond pixel diff before/after input actions so the AI knows immediately if its click took effect.
- **Privacy & Pre-`seccomp` Isolation Invariants**: Password widgets (`ATSPI_ROLE_PASSWORD_TEXT` / `ATSPI_STATE_SENSITIVE`) are masked to `[MASKED_SECRET_FIELD]` prior to capture/OCR, and all extracted strings pass through the **Layer 3 DLP Scrubber**. `ula-see` accepts only `:99` or loopback `127.0.0.1:99` (restricting `seccomp-bpf` `socket` domains strictly to `AF_UNIX`, plus loopback `AF_INET` only when `DISPLAY=127.0.0.1:99`) and cannot inspect a human operator's `:0` / `wayland-0` desktop.

### Virtual Mouse & Input Simulation Architecture (`ula-gui` & `ula-uinput`)
The AI interacts with `:99` (and native macOS/Windows PAL displays) through **`ula-gui`** (`/usr/local/libexec/ula/ula-gui`, Tier A unprivileged), which drives mouse, keyboard, and window actions through a structured target-resolution and biomechanical trajectory pipeline rather than robotic instant cursor jumps:

1. **Target Resolution (`ula-see` → `ula-gui`)**:
   - `ula-gui` accepts numbered AT-SPI2/OCR/SoM target IDs (`ula-gui click #1`, `double-click #1`, `right-click #1`, `hover #1`, `drag #2 --dx <x> --dy <y>`, `scroll #3 --down <n>`) or explicit fallback coordinates (`move <x> <y>`, `click <x> <y>`), plus `type`/`key`, `setxkbmap`, `xrandr`, `i3-msg`/`wmctrl` layout commands, and `tmux` ANSI sequences.
   - From `ula-see`'s cached widget/OCR bounding box `(x, y, w, h)`, `ula-gui` selects a randomized human landing coordinate inside the safe inner `60%` of the target area (avoiding dead-center robotic pixel hits), logs the semantic intent into `reproduce.sh` / `reproduce.ps1`, and invokes `ula-see --diff` afterward to verify the UI responded.
2. **Human-Kinematics Pointer Engine (Curved Trajectory & Biomechanical Speed Profile)**:
   - **Never a Straight Line or Constant Speed**: Every pointer move from `(x0, y0)` to `(x1, y1)` is synthesized at `60–120 Hz` on `:99`:
     - **Cubic Bézier / WindMouse Curved Path**: Generates a natural arc using two off-axis control points `P1, P2` displaced perpendicular to the movement chord (`5–15%` of travel distance `D`), subtle physiological micro-jitter (`±1–2 px`), and mild micro-overshoot + corrective settle on long spans (`D > 300 px`).
     - **Fitts's Law Travel Duration**: Movement duration scales realistically with distance `D` and target width `W`: `T = a + b * log2(1 + D / W)` (typically `120–450 ms`, with small Gaussian variance).
     - **Minimum-Jerk Bell-Shaped Velocity Curve**: Normalized progression along the spline follows `s(t) = 10*(t/T)^3 - 15*(t/T)^4 + 6*(t/T)^5` (`0 <= t <= T`)—accelerating smoothly from rest, peaking near the midpoint, and decelerating gently onto the target.
     - **Human Click Cadence**: Adds a brief pre-click settle (`15–35 ms`) and realistic button-down hold (`45–90 ms` between `mousedown` and `mouseup` instead of an instant `0 ms` synthetic pulse).
   - **VLC & Web UI Cursor Visibility**: Session startup sets a high-contrast X11 cursor (`xsetroot -cursor_name left_ptr`) on `:99`, and FFmpeg captures it with `-draw_mouse 1` so viewers watching `http://127.0.0.1:8420/stream.ts?token=<operator-token>` in VLC see the curved pointer motion and clicks in real time.
3. **3-Layer Mouse Injection Escalation Stack on Linux / BSD (`DISPLAY=:99` or `127.0.0.1:99`)**:
   - **Pre-`seccomp` `dlopen()` Architecture**: `ula-gui` resolves `libX11.so.6` and `libXtst.so.6` dynamically via `dlopen()` (`-ldl`) **before** sealing itself with Landlock and `seccomp-bpf` (`execve` blocked), enabling zero-subprocess curved pointer injection (`XTestFakeMotionEvent`, `XTestFakeButtonEvent`, `XTestFakeKeyEvent`, `XWarpPointer`).
   - **Layer 1 — X11 `XTEST` (Tier A unprivileged, `:99` / `127.0.0.1:99` only)**: Primary path for GTK, Qt, Electron, Tk, and standard X11 windows.
   - **Layer 2 — Xlib Pointer Warping (`XWarpPointer`, Tier A unprivileged, `:99` only)**: Emits explicit `MotionNotify` / `EnterNotify` events along each spline step for legacy Motif/FLTK/Java Swing windows when `XTEST` is unavailable or ignored.
   - **Layer 3 — Seat-Isolated Kernel Virtual Mouse (`ula-uinput`, Tier B `2750 root:ula-uinput` + ACL `u:ula:rx`, Zero `UID 0`)**: Streams curved `EV_REL` (`REL_X`/`REL_Y`) and button/wheel (`BTN_LEFT`/`BTN_RIGHT`/`REL_WHEEL`) events via `/dev/uinput` (`curve-move <dx> <dy>`, `click`, `replay <evemu-script>`) when an app inside `:99` ignores synthetic X11 events. Hardcoded USB ID `ffff:0099` is tagged `ID_SEAT="seat-ula"` and `LIBINPUT_IGNORE_DEVICE="1"` in `/etc/udev/rules.d/90-ula.rules`, ensuring `UID ula` can never read `/dev/input/event*` or move the human operator's physical `seat0` mouse.
4. **Cross-Platform PAL Mouse Simulation (macOS & Windows)**:
   - **macOS (`Darwin`)**: Streams the identical curved minimum-jerk trajectory through `XTEST` / `XWarpPointer` (`xdotool`) + `i3-msg` on XQuartz/`:99` (or `CGEventCreateMouseEvent` / `CGEventPost` via `cliclick` in an optional background Aqua session for native Cocoa apps), without displacing the operator's physical cursor.
   - **Windows (`Win32 / NT`)**: Replays the curved spline over the loopback Child RDP input channel (Mode W1) or thread-attached `SendInput` / `PostMessage(WM_MOUSEMOVE / WM_LBUTTONDOWN / WM_LBUTTONUP)` bound strictly to `WinSta0\UlaDesktop` (Mode W2), leaving `WinSta0\Default` untouched.

### Zero-Idle-CPU Viewing (VLC, VNC & Web UI)
1. **Dual-Pipeline On-Demand HTTP Stream (`http://127.0.0.1:8420/stream.ts?token=<operator-token>` & `/stream.mjpeg`)**:
   - **Access control**: every API and stream route requires the operator token (cookie after Web UI login, `Authorization: Bearer`, or `?token=` on `/stream.*` for VLC/ffplay); only `/` and `/api/auth/*` are public. Requests whose `Host` is a DNS name other than `localhost` get `403` (DNS-rebinding guard).
   - Managed directly by `ulad` (`internal/stream/streamer.go`) with **two independent, reference-counted format pipelines** (`mpegts` and `mjpeg`): **FFmpeg is not running for a format unless at least one viewer is connected** (0% encoding CPU overhead when idle).
   - **VLC MPEG-TS (`/stream.ts`)**: Spawns `ffmpeg -f x11grab -draw_mouse 1 -framerate 25 -video_size 1280x720 -i <display> -f mpegts -codec:v mpeg1video -b:v 1500k -bf 0 -g 15 -mpegts_flags +resend_headers pipe:1` (`25` fps avoids `mpeg1video` timebase rejection on lower arbitrary rates).
   - **Web Dashboard MJPEG (`/stream.mjpeg`)**: Spawns `ffmpeg -f x11grab -draw_mouse 1 -framerate 25 -video_size 1280x720 -i <display> -f mpjpeg -q:v 6 -boundary_tag ulastream pipe:1` served as `multipart/x-mixed-replace;boundary=ulastream` for direct browser `<img>` rendering without colliding with active VLC viewers.
   - **First-Frame `HTTP 503` Readiness Check**: `Streamer.ServeHTTP` (`internal/stream/streamer.go`) waits for the first captured frame chunk before sending HTTP `200 OK`; if capture terminates with `0` bytes (for example when no `:99` `Xvfb` display is active), it returns `HTTP 503 Service Unavailable` rather than an empty `200 OK`.
   - **No-Signal State**: When `/stream.mjpeg` returns `503` (no `Xvfb :99`, e.g. on a headless host), the dashboard's live view shows "no signal"; task logs, approvals and the step list keep working. With `Xvfb :99` active it shows the raw FFmpeg MJPEG stream.
   - As soon as all clients for a format disconnect (after a 1500 ms reconnect grace period), `ulad` terminates that FFmpeg process immediately.
2. **VNC (`env -u WAYLAND_DISPLAY -u XDG_SESSION_TYPE -u XAUTHORITY x11vnc -display <display> -auth <run-dir>/xauth -localhost -noxdamage -noshm -forever -shared -passwdfile <run-dir>/vnc.passwd`)**:
   - x11vnc requires a password: a random 8-character password (the VNC protocol limit) is written per boot to `<run-dir>/vnc.passwd` (`0600` `ula`, ACL `g:ula-operator:r`) and passed with `-passwdfile` (never on the command line); operators read it with `cat /run/ula/x11/vnc.passwd`.
   - Provides near-zero idle CPU usage alongside the Web Dashboard (`POST /api/gui` enables direct operator testing via `ula-see` and `ula-gui` on `:99`). Spawned directly into the background by `ula-x11-session` with shell-tracked `x11vnc.pid` (avoiding unsupported `-pidfile`), verified via loopback TCP probe, and permitted to answer local VNC clients through `90-ula-egress.nft`'s `oifname "lo" tcp sport 5900 ct direction reply accept` rule.

---

## 6. System Engineering, Hardware, Driver & Kernel Intelligence

| Capability | Tools & Workflow Provided to `ula` |
| :--- | :--- |
| **Manuals & Wikis** | 1. Local documentation: `man -k`, `man -P cat <page>`, `info`, `/usr/share/doc/`<br>2. Wiki readers for **Arch Wiki**, **Debian Wiki**, and **Gentoo Wiki** (online fetch + optional offline cache, stripped to clean Markdown to minimize LLM token usage). |
| **Dependency Hell Prevention** | Distro-abstracted `ula-pkg` inspector:<br>- **Debian/Ubuntu**: `apt-cache policy`, `apt-cache depends/rdepends`, mandatory `apt-get -s` dry-run check.<br>- **Arch Linux**: `pacman -Si/-Qi`, `pactree`, `pacman -Sp` dry-run, `optdepends` evaluation, blocking partial upgrades (`-Sy` without `-u`). |
| **Hardware & Out-of-Tree Drivers** | `ula-hw-probe` + Tier B hardware suite (`ula-dmesg`, `ula-pci-diag`, `ula-dmi-acpi`, `ula-usb-ctl`, `ula-power-thermal`, `ula-gpu-diag`, `ula-bt-ctl`, `ula-crash-irq-diag`, `ula-input-diag`, `ula-time-ctl`, `ula-kmod`, `ula-journal`): Aggregates PCI/USB IDs, SMBIOS/ACPI/GPE quirks, DRM debugfs, pstore/ECC/IRQ health, and missing firmware errors; automates DKMS builds, AUR PKGBUILDs, and firmware package resolution. |
| **Kernel Version Advisor** | Cross-references `/proc/config.gz` or `/boot/config-$(uname -r)` with detected hardware PCI/USB IDs and platform age to recommend LTS (`linux-lts`), legacy branches (e.g., 6.1 / 5.15 / 4.19 for older GPUs/chipsets), or mainline kernels, while validating bootloader entries (`grub` / `syslinux` / `systemd-boot`) before changes. |

---

## 7. Logging, Auditability & Deterministic Reproducibility

Every task receives an isolated artifact directory at `/var/log/ula/tasks/<task-id>/` (`0750 ulad:ula`, files `0640 ulad:ula`) written **exclusively by `ulad` (`UID ulad`)** after each worker or Tier B/C step completes and passes through the Layer 3 Pre-Flight DLP Scrubber (preserving only unexpanded `{{ULA_SECRET:<name>}}` handles). `UID ula` workers have read-only access to `step-N.log` (for `ula-slice`) and can never tamper with or forge audit trails or replay scripts:

1. **`audit.jsonl` & `session.log`**:
   - Complete chronological trace of prompt, reasoning summary, tool invocations, redacted commands executed, stdout/stderr, exit codes, and display actions.
   - Readable anytime from a headless TTY via `ula logs <task-id>` (or as `root`, since `/var/log/ula` is `2750 ulad:ula` to isolate task artifacts from unprivileged local users).
2. **`terminal.cast` (Asciinema v2)**:
   - Captures exact terminal timing and DLP-scrubbed ANSI stream for lightweight text-based replay (`asciinema play` or Web UI).
3. **`reproduce.sh` / `reproduce.ps1` & `patches/`**:
   - Whenever a state-changing command (package install, `sysctl`, `modprobe`, service enablement, file edit, or deterministic config step) succeeds and passes verification, the harness emits an idempotent POSIX shell (or PowerShell on Windows) block retaining `{{ULA_SECRET:<name>}}` handles and stores unified diffs of modified `/etc` files in `patches/`.
   - Allows the operator to run `ula export <task-id> --out bundle.tar.gz` and extract `reproduce.sh` + `patches/` to replicate the exact setup on identical hardware **without invoking the AI again**.
   - Only steps that succeeded are replayed; previews (`ula-etc-patch --diff`, `inspect`, `pubinfo`) and refused writes are not. Every input file is replayed by its approved SHA-256: `/etc` templates from the task's `patches/<sha256>.tmpl` copy (written by `ula-etc-patch --diff`), local packages and firmware from an `inputs/` directory (`ULA_INPUTS`) the operator supplies. A missing or different input prints `MISSING_INPUT` with the expected hash and its recorded provenance, then stops (exit 3) or, with `ON_MISSING=skip`, skips that step. `DRY_RUN=1` previews; real runs need root. `ula-cert-op` keys are generated anew (never copied, never rotated, kept if present), and the header lists the vault secrets the templates need.

---

## 8. Model and Subscription-Agnostic Brain Architecture (`BrainBackend`)

Non-sensitive routing settings (`backend`, `provider`, `base_url`, `model`, `strict_local_llm`, fallback order) live in `/etc/ula/config.toml` or are switched live via provider-specific submenus on the Web Dashboard (**Gemini**, **OpenAI**, **OpenRouter**, **Local LAN**, **CLI Bridge**, **Demo**). All API keys (`gemini_api_key`, `openai_api_key`, `openrouter_api_key`, `llm_api_key`) and OAuth refresh tokens live exclusively inside `/var/lib/ula/secrets.vault` (`0600 ulad`, written and loaded only by `ulad`, isolated per provider with write-only entry in `POST /api/brain` and presence-only `provider_keys` status in `GET /api/brain`), while subscription CLI session stores live in `/var/lib/ula-net/` (`0700 ulad:ula-net`)—strictly unreadable to `UID ula` AI worker processes.

```
+-----------------------------------------------------------------------------------+
|  `ulad` Core Daemon (GID `ula-net` — Post-DLP Scrubbed Prompt Context Only)       |
|                                                                                   |
|  +-----------------------------------------------------------------------------+  |
|  | Subscription-Aware Brain Router & Quota Scheduler                           |  |
|  |  - Rolling-Window Pause/Resume (sleeps until reset on 5h subscription caps) |  |
|  |  - Multi-Subscription / Free-Tier / Local LAN Failover Chain                |  |
|  |  - Token-Miser Context Compressor (trims man/dmesg/wiki output locally)     |  |
|  +------+------------------+------------------------+------------------+-------+  |
|         |                  |                        |                  |          |
|         v                  v                        v                  v          |
|  +--------------+  +--------------------+  +------------------+  +-------------+  |
|  | 1. `http_api`|  | 2. `oauth_device`  |  | 3. `cli_bridge`  |  |4.`local_lan`|  |
|  | Pay-Per-Token|  | Headless OAuth     |  | Official CLI /   |  | Ollama,     |  |
|  | & Free Tiers |  | Device-Code Flow   |  | ACP ("Brain-Only"|  | llama.cpp,  |  |
|  | OpenRouter,  |  | (`ula auth login`) |  | `--tools ""` in  |  | vLLM,       |  |
|  | Groq, Gemini,|  | Tokens isolated in |  | `/var/lib/       |  | LM Studio   |  |
|  | OpenAI...    |  | `secrets.vault`    |  |   ula-net` home) |  | Zero cost   |  |
|  +--------------+  +--------------------+  +------------------+  +-------------+  |
+-----------------------------------------------------------------------------------+
```

### Four Pluggable `BrainBackend` Transports (Isolated from `UID ula` Workers)

1. **`http_api` (Provider-Specific Submenus, Quota Buckets & OpenAI-Compatible Normalization)**:
   - Exposes dedicated provider presets (`ProviderDefaults` in `internal/brain/brain.go`) for **Gemini** (`https://generativelanguage.googleapis.com/v1beta/openai`), **OpenAI** (`https://api.openai.com/v1`), and **OpenRouter** (`https://openrouter.ai/api/v1`), plus custom OpenAI-compatible endpoints, using `ResolveChatCompletionsURL` so versioned base paths (`/v1`, `/api/v1`, `/v1beta/openai`) resolve cleanly to `/chat/completions` without duplicating `/v1`. `ParseDecision` accepts compact (`{"t","cmd","done"}`), verbose (`{"thought","tool","args","gui_mode","done","summary"}`), and CLI JSON envelope (`{"response":...}` / `{"result":...}`) schemas.
   - Expands multi-bucket providers via `ProviderModelBuckets` (for Gemini: `gemini-2.5-flash` → `gemini-2.5-flash-lite` → `gemini-2.5-pro` → `gemini-2.0-flash` → `gemini-2.0-flash-lite` → `gemma-3-27b-it`) and automatically chains any other vaulted cloud provider API keys (`gemini_api_key`, `openrouter_api_key`, `openai_api_key`) via `FailoverBrain` rather than silently falling back to `DemoBrain`. Single-model configurations (`local_lan`, `openai` without extra keys) retry `HTTP 429` / transient errors in place.
2. **`oauth_device` (Headless OAuth Device-Code Subscriptions)**:
   - Designed for older or headless hosts without a local desktop browser: running `sudo ula auth login <provider>` prints a short verification URL and 8-character device code to complete on a phone or secondary machine.
   - OAuth refresh/access tokens are stored inside `/var/lib/ula/secrets.vault` (`0600 ulad`) and refreshed in memory by `ulad` (`GID ula-net`)—never exposed to `UID ula` AI workers.
3. **`cli_bridge` (Official Subscription CLI / OAuth Subprocess Bridge in "Brain-Only Mode")**:
   - Enables existing flat-rate consumer AI subscriptions (**Google AI Pro** via **Antigravity CLI (`agy`)** OAuth `~/.gemini/antigravity-cli`, replacing retired individual `@google/gemini-cli` logins, **Claude Pro/Max** via `claude`, **ChatGPT Plus/Pro** via `codex`, legacy workspace `gemini`, plus local **`ollama run`**) without API-key free-tier limits and **without compromising Section 4 or `PRIVILEGE_TIERS.md` boundaries**:
     - `ulad` spawns the CLI subprocess under `UID ulad`, `GID ula-net` with an isolated home directory (`/var/lib/ula-net/`, mode `0700 ulad:ula-net`, unreadable by `UID ula` workers) and strips `GEMINI_API_KEY` / `GOOGLE_API_KEY` from the subprocess environment (`filterCLIBridgeEnv`) so consumer Google OAuth sessions are never hijacked back to free-tier `AIza...` keys.
     - `NormalizeCLIBridgeArgs` ensures non-interactive headless flags (`agy --sandbox -p "{{PROMPT}}"`, `claude -p --tools "" --output-format json`, `codex exec -`, `ollama run <model>`, `gemini -p ""`) and `CLIBridgeBrain.Decide` separates `stdout` and `stderr` cleanly so glog diagnostics do not corrupt JSON decision parsing and external CLIs can never bypass `ulad`'s DLP scrubber, X11 `:99` display, Tier A/B/C helpers, or `reproduce.sh` compiler.
     - CLI quota/rate-limit errors (`429`, `rate limit`, `quota`, `ResourceExhausted`) map cleanly to `*ErrQuotaExceeded`, failing over automatically to any vaulted cloud API buckets behind `cli_bridge` in `FailoverBrain`.
4. **`local_lan` (Zero-Subscription Local & LAN Inference)**:
   - Connects to **Ollama**, **llama.cpp (`llama-server`)**, **vLLM**, or **LM Studio** running either locally or on a stronger LAN host (critical for legacy hardware). Enabling `strict_local_llm = true` locks inference exclusively to loopback (`127.0.0.1`) or RFC 1918 LAN endpoints.

### Subscription Quota, Rolling-Window & Free-Tier Resilience

- **Checkpoint & Auto-Sleep on Rolling Caps**: If a flat-rate subscription hits a 5-hour rolling cap or a free tier returns `HTTP 429`, `ulad` checkpoints task state to disk, updates the `i3bar` HUD and `ula status` (`PAUSED — Quota reset at <timestamp>`), and resumes autonomously when the window resets.
- **Multi-Subscription & Tiered Failover Chain**: Supports ordered provider chains (e.g., flat-rate `cli_bridge` -> free-tier `http_api` pool -> `local_lan` Ollama fallback) and routes verbose log, `man`-page, and wiki summarization to cheap/free/local models to conserve primary subscription prompt allowances.
- **Token-Miser Context Compressor & KV-Cache Prompt Layout**: Pre-filters and trims `dmesg`, `man`, and wiki responses locally via `ula-slice` and `ula-doc`, maintains a deterministic `/var/lib/ula/context/` cache (`hw_static.kv`, `os_state.kv`, `fs_map.kv` generated without AI at startup via `ula-fs map --kv`, and `prefs_and_quirks.kv`), and compacts older turns into a 1-line Action Ledger—keeping prompts O(1) (~800–1,200 tokens/turn) with a byte-identical KV-cacheable prefix (see [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md)).

---

## 9. Phased Roadmap & Deployment Targets

### Phase 1: Core Harness, Virtual X11 & Setup Script (Target #1)
- Distro-detecting `install.sh` (Debian/Ubuntu & Arch Linux) deployable directly from the GitHub repository.
- Automated provisioning of `ulad` service user (`GID ula-net`), `ula` worker user, `ula-operator` group, `/run/ula/{operator,worker,doc-proxy}.sock` (kernel `SO_PEERCRED`), `/run/ula/x11` & `/var/lib/ula-net` via `/etc/tmpfiles.d/ula.conf`, `/etc/udev/rules.d/90-ula.rules` (Tier A), Tier B `setcap`/`setgid` binaries and Tier C narrow root helpers under `/usr/local/libexec/ula/` ([PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md)) behind `ula-tierc-broker.service`, `/etc/polkit-1/rules.d/90-ula.rules`, and `systemd` units `ulad.service` (`BindPaths=-/tmp/.X11-unix`) + `ula-worker.service` (`UID ula`, `--x11-session`, `ula-worker.slice`).
- Virtual display service (`Xvfb :99` + `i3` + `tmux` + `x11vnc` + on-demand FFmpeg VLC streamer).
- Core `ulad` daemon, `ula` CLI, and local Web Dashboard (`127.0.0.1:8420`).

### Phase 2: Linux Systems Toolbelt & Reproducibility Engine
- `ula-pkg` adapters for `apt`/`dpkg` and `pacman`/`makepkg` with dry-run dependency validation.
- `ula-hw-probe`, kernel advisor, and offline/online man + wiki lookup utilities.
- `reproduce.sh` compiler and `/etc` patch exporter.

### Phase 3: Container & Prepackaged ISO Builders (Targets #2 & #3)
- **Target #3 — Docker Image (`Dockerfile` + `docker-compose.yml` + Auto-Rebuild Watcher)**:
  - Self-contained Debian image running `Xvfb` + `i3` + `tmux` + `ula-x11-panel.py` + `x11vnc` + `ulad`, configured with `network_mode: host` and `shm_size: "256m"` in `docker-compose.yml` so host nftables firewalls do not block `:8420` (Web UI + `/stream.ts` + `/stream.mjpeg`) or `:5900` (VNC), alongside `develop.watch` and `scripts/watch-poc.sh` (`make watch`, `make sync`, `make docker-watch`) for automatic rebuilds and hot-syncing on source changes.
- **Target #2 — Prepackaged Live/Install Linux ISOs**:
  - **Arch ISO profile (`archiso`)** and **Debian Live profile (`live-build`)** booting directly into a minimal system with the `ula` user, `ulad`, offline man/wiki snapshots, and hardware diagnostic tools pre-configured out of the box.

---

## 10. Cross-Platform & OS-Agnostic Design (Linux, BSD, macOS, Windows)

> **Planning status:** only Linux is implemented. The non-Linux designs below are being re-derived from the hardened Linux design in [`plans/CROSS_PLATFORM_PLAN.md`](plans/CROSS_PLATFORM_PLAN.md) (invariants, per-platform derivation, gaps, readiness gates). Where this section and that plan disagree, the plan wins.

Because the core `ulad` daemon, LLM router, task queue, audit logger, and Web Dashboard compile natively for Linux, BSD, macOS, and Windows, OS differences are isolated inside the **Platform Abstraction Layer (PAL)** (`PrivilegeBackend`, `VirtualDisplayBackend`, `SystemPackageBackend`). Every platform provides user isolation, passwordless administrative execution, an isolated virtual screen streamable in VLC, and deterministic reproducible scripts.

### Cross-Platform Matrix

| Capability | Linux | FreeBSD / OpenBSD | macOS (`Darwin`) | Windows (`Win32 / NT`) |
| :--- | :--- | :--- | :--- | :--- |
| **User Isolation** | `useradd ula` (`passwd -l ula`) | `pw useradd ula` / `useradd ula` | Hidden user via `dscl` / `sysadminctl` (`HiddenUsersList`) | Local account (`net user ula /add`) + Windows Service |
| **Passwordless Privileges** | Tier A (`udev`/groups) + Tier B (22 Landlock/`seccomp`-hardened helpers across 6 domains + ACL-scoped `2750` `setgid`) + `ula-tierc-broker` (8 narrow Tier C helpers, `UID ulad`-only) + scoped Polkit | Tier A (`devfs.rules`) + Capsicum Tier B probes (`doas` only with pinned `args` or a ULA helper) + `ula-tierc-broker` (`rc.d`, `UID ulad`-only; no Tier C `doas` rule) | Tier A/B (TCC + XPC + unprivileged probes) + root `launchd` broker (`UID ulad`-only; no `sudoers` entry for `ula`) + `.mobileconfig` | Tier A/B (non-admin groups, scoped service tokens, RO WMI/PnP/EventLog) + `ulad-svc` Named Pipe (`ulad` service account only) exposing only 8 strict Tier C RPC verbs (no UAC popups) |
| **Package Management** | `apt-get` (`noninteractive`), `pacman --noconfirm`, `makepkg` | `pkg install -y` (FreeBSD), `pkg_add -I` (OpenBSD) | `.pkg` via the broker's `pkg-local` flow (inspect, pin, approve); Homebrew only from a brew-owner account the AI cannot write to (open decision) | `winget download` through `ulad`'s fetch policy, then the `pkg-local` verb (MSI tables inspected, hash pinned, always approved) |
| **Virtual Display** | `Xvfb :99` + `i3wm` + `x11vnc` | `Xvfb :99` + `i3wm` + `x11vnc` | 1. XQuartz / `Xvfb :99` + `i3wm` + `x11vnc`<br>2. Optional background Aqua session + VNC (`screensharingd`)<br>3. `CGVirtualDisplay` | 1. **W1**: Child Session / Local Concurrent RDP<br>2. **W2**: `CreateDesktopW` (`WinSta0\UlaDesktop`)<br>3. **W3**: `IddCx` Virtual Monitor or WSL2 (`Xvfb` + `i3`) |
| **Screen Perception (`ula-see`)** | `i3-msg` / `xwininfo` + AT-SPI2 + `tmux` + `tesseract` OCR + SoM PNG/WebP | `i3-msg` / `xwininfo` + AT-SPI2 + `tmux` + `tesseract` OCR + SoM PNG/WebP | `:99` X11 (`i3-msg` / `xwininfo` + AT-SPI2 + `tmux` + OCR/SoM) or `CGWindowList` + `AXUIElement` + ScreenCaptureKit | `EnumWindows` + Win32 `UIAutomation` + `PrintWindow`/WGC + OCR/SoM (or WSL2 `:99`) |
| **Input Injection** | `ula-gui` (Bézier/Fitts curved path: `XTEST`/`xdotool` → `XWarpPointer`/`xwit` → Tier B `ula-uinput` `seat-ula`), `i3-msg`, `setxkbmap`, `xrandr` | `ula-gui` (Bézier/Fitts curved path: `xdotool` → `XWarpPointer`/`xwit`), `i3-msg` | Curved path via `:99` `XTEST` (`xdotool`) / `XWarpPointer` + `i3-msg` (or `CGEventPost` / `cliclick` + `yabai` in optional Aqua fallback) | Curved path via Child RDP virtual channel or `SendInput` / `PostMessage` on `WinSta0\UlaDesktop` |
| **VLC Stream Output** | On-demand `ffmpeg -f x11grab` (`/stream.ts`) | On-demand `ffmpeg -f x11grab` (`/stream.ts`) | On-demand `ffmpeg -f x11grab` on XQuartz/`:99` (or VNC/ScreenCaptureKit fallback) | On-demand `ffmpeg -f gdigrab` or RDP-to-MPEG-TS bridge (`/stream.ts`) |
| **Reproducibility Output** | `reproduce.sh` + `/etc` diffs | `reproduce.sh` + `/etc` / `/usr/local/etc` diffs | `reproduce.sh` + `Brewfile` + `defaults` diffs | `reproduce.ps1` (PowerShell) + registry/winget manifests |

---

### macOS (`Darwin`) Strategy

macOS is UNIX underneath, so the Go/Rust daemon, POSIX shell tooling, `ula-tierc-broker` (peer credentials via `LOCAL_PEERCRED`), and the `launchd` service model port directly, with **XQuartz / `Xvfb :99` + `i3wm`** reusing the exact Linux/BSD X11 stack and optional Aqua fallback when native Cocoa GUI apps are needed.

1. **User Isolation & Passwordless Privileges**:
   - **Hidden Dedicated User**: Created via `dscl` / `sysadminctl` with `IsHidden 1` (and listed in `/Library/Preferences/com.apple.loginwindow HiddenUsersList`) so `ula` stays out of the standard login screen while keeping a full home directory (`/Users/ula` or `/var/lib/ula`).
   - **Root Broker (same Go `ula-tierc-broker`)**: a root `launchd` daemon (installer-placed plist; `SMJobBless` is deprecated) accepting jobs only from `ulad` over a Unix socket (`LOCAL_PEERCRED`) runs the Tier C helpers ported to macOS; there is no `/etc/sudoers.d` entry for `ula`, which would let the AI skip the operator approval in `ulad`. `ula-fw-install` and `ula-kmod` are not shipped on macOS (third-party kexts need interactive user approval). Homebrew refuses to run as root, and a brew prefix owned by `ula` would let the AI replace programs the human runs, so packages go through the `pkg-local` flow (`.pkg`) or a separate brew-owner account the broker drives (open decision, `plans/CROSS_PLATFORM_PLAN.md` §4.4).
   - **TCC Permission Onboarding**: Needed only if using optional native Aqua/ScreenCaptureKit fallback (Option M2/M3); the primary XQuartz / `Xvfb :99` stack runs completely isolated without touching the human desktop's accessibility permissions.

2. **Virtual Screen Options (XQuartz/`i3` Primary + Optional Native Fallbacks)**:
   - **Option M1 — XQuartz / `Xvfb :99` + `i3wm` (Primary)**: Reuses the exact same ultra-lightweight X11 stack (`Xvfb` / XQuartz headless + `i3wm` + `tmux` + `xterm` + `x11vnc` + `ffmpeg -f x11grab`) on macOS (`<40 MB` RAM) with full `ula-see` / `ula-gui` compatibility.
   - **Option M2 — Background Aqua Session via Fast User Switching + macOS VNC (`screensharingd`) (Optional Fallback)**: For workflows requiring native Cocoa macOS GUI applications, `ulad` can launch an independent background Aqua desktop session for `ula` and proxy its VNC/Screen Sharing framebuffer to VLC (`http://localhost:8420/stream.ts`) and the Web UI.
   - **Option M3 — `CGVirtualDisplay` (Headless Mac Virtual Monitor)** *(dropped: private Apple API, and it extends the console session instead of isolating one; M2's planned design is in `plans/CROSS_PLATFORM_PLAN.md` §4.11)*: Uses Apple's CoreGraphics virtual display API to attach a software-defined display surface when running native Cocoa workloads on headless Mac Minis without a dummy HDMI plug.

3. **Input Injection**:
   - Primary `:99` X11 path uses standard `XTEST` (`xdotool`) / `XWarpPointer` + `i3-msg` (identical to Linux/BSD); optional Cocoa/Aqua sessions fall back to `CGEventPost`, `cliclick`, and optional `yabai` window tiling.

---

### Windows (`Win32 / NT`) Strategy

Windows lacks X11 and traditional `su`/`sudo` semantics, and interactive UAC prompts block automation. `ula` solves both cleanly using native Windows NT subsystem primitives:

1. **User Isolation & Passwordless Privileges (Zero UAC Popups)**:
   - **Dedicated Local Account (`ula`)**: Provisioned via `net user ula /add` (with login restriction/random rotated password managed by `ulad-svc`).
   - **Named-Pipe Broker (`ulad-svc`, [spec](plans/specs/00_core/ulad-svc.md))**: A Windows Service running as `LocalSystem` listens on an ACL-restricted Named Pipe (`\\.\pipe\ula-tier-c`) that only the `ulad` service account (and `SYSTEM`) may open, never the `ula` worker account, so every Tier C call passes the approval gate in `ulad`. Instead of running arbitrary elevated shell commands, it exposes **only** the 8 discrete Tier C RPC verbs (`etc-snapshot`, `etc-patch`, `pkg-install`, `pkg-local`, `fw-install`, `cert-op`, `kmod`, `mount-ctl`)—**never triggering interactive UAC consent popups** while taking pre/post registry and configuration backups.
   - **Non-Interactive Packages & Reproducibility**: Wraps `winget install --silent --accept-package-agreements --accept-source-agreements`, Chocolatey (`choco install -y`), and Scoop (`scoop install`), compiling verified actions into an idempotent PowerShell script **`reproduce.ps1`**.

2. **Solving the Windows Virtual Screen Problem (Three Tiered Modes)**:
   - **Mode W1 — Local Concurrent RDP / Child Session Loopback (Full Session Isolation)** *(client Windows allows only one interactive session at a time, so this is mainly a Windows Server mode; see `plans/CROSS_PLATFORM_PLAN.md` §4.7 and §8)*:
     Uses Windows Terminal Services (`TermService` / `WTSEnableChildSessions` / concurrent loopback session) so the `ula` user logs into its own completely isolated background Windows desktop session with its own Explorer/shell, cursor, clipboard, and keyboard focus. `ulad` connects locally as an internal RDP client (acting as a headless framebuffer source) and serves the desktop on-demand to VLC via an RDP-to-MPEG-TS stream (`http://localhost:8420/stream.ts`) or `ffmpeg -f gdigrab` inside that session.
   - **Mode W2 — Win32 `CreateDesktopW` Off-Screen Desktop (`WinSta0\UlaDesktop`)** *(not isolated: the desktop lives in the human's window station, sharing clipboard and atom tables, and `SendInput` reaches whichever desktop is active; replaced by an opt-in console mode that locks local input while the AI works, see `plans/CROSS_PLATFORM_PLAN.md` §4.7.1)*:
     Uses the built-in Windows NT window-station/desktop API (`CreateDesktopW`, `SetThreadDesktop`, `STARTUPINFO.lpDesktop = "WinSta0\\UlaDesktop"`) available on every Windows edition (including Home editions without RDP Server) to run GUI apps and terminals on a hidden secondary desktop inside the user's session. Windows are captured off-screen via `PrintWindow` / `Windows.Graphics.Capture` and controlled via `PostMessage` / thread-attached `SendInput` **without ever stealing focus or moving the human user's physical mouse cursor**.
   - **Mode W3 — Indirect Display Driver (`IddCx` Virtual Monitor) or WSL2 (`Xvfb` + `i3wm`)**:
     Attaches an open-source `IddCx` software virtual monitor (`\\.\DISPLAY2`) for hardware-accelerated GPU/DirectX rendering on headless Windows machines, **or** delegates Linux-specific administrative tasks directly into a WSL2 instance running the native `Xvfb + i3wm` Linux stack.

---

### FreeBSD / OpenBSD Strategy

FreeBSD and OpenBSD reuse the Linux X11 virtual display stack (`Xvfb :99` + `i3wm` + `tmux` + `xdotool` + `x11vnc` + on-demand `ffmpeg`) directly:
- **Privilege Backend (same broker pattern as Linux)**: Tier C helpers run only through `ula-tierc-broker`, a root `rc.d` daemon that accepts jobs from `UID ulad` alone (peer credentials via `getpeereid`/`LOCAL_PEERCRED` on FreeBSD, `SO_PEERCRED` on OpenBSD), after the approval gate. `UID ula` gets **no** `doas` rule for a Tier C helper: `permit nopass ula as root cmd <helper>` would let the AI run it directly and skip operator approval.
- **`doas` for Tier B only, with pinned arguments**: `/etc/doas.conf` rules for `ula` either run a read-only system command with every argument pinned (`permit nopass ula as root cmd /sbin/pfctl args -sr`; empty `args` means no arguments at all), or run a ULA Tier B helper (`cmd /usr/local/libexec/ula/<helper>`) that validates its own arguments and enters Capsicum / `pledge`+`unveil` before acting. A rule for a raw system binary without `args` is never allowed: `pfctl` would permit `pfctl -d` (firewall off), `kldload` any module, `mount` a filesystem over `/etc`. Kernel modules and mounts are Tier C (`ula-kmod`, `ula-mount-ctl`) through the broker. `install.sh` and `ula doctor` reject any `ula` rule that names neither pinned `args` nor a ULA helper.
- **Tier A** (`devfs.rules`) stays unprivileged.
- **Package Backend**: Wraps `pkg install -y` / `pkg dry-run` (`pkg install -n`) on FreeBSD and `pkg_add -I` on OpenBSD, referencing local `man` pages and the FreeBSD/OpenBSD Handbooks.

---

## 11. References & Status

- **Companion Specifications & Diagrams**: [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md) | [architecture_uml.drawio](uml/architecture_uml.drawio)
- **Current Phase**: Phase 1 Vertical-Slice POC and **Phase 2 MVP Milestones 1 and 2** completed and verified (`ulad` / `ula-worker` / `ula`, 38 Landlock/`seccomp`-hardened C helpers, crash-safe task store, Web UI auth + the ula-dashboard app, approval gate & rollback, `SIGHUP` DLP vault, RFC 8628 OAuth, quota sleep/resume, Docker `:99` sandbox, [AGENT.md](AGENT.md), and [plans/presentation/](plans/presentation/README.md)). Also done: `ula-doc` / `DocProxy`, `ula doctor`, `ula-smart-diag`, `ula-fs-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-crash-irq-diag`, `ula-power-thermal`, `ula-usb-ctl`, `ula-kmod`, `ula-mount-ctl`, `ula-input-diag`, `ula-gpu-diag`, `ula-rt-test`, `ula-time-ctl`, `install.sh --uninstall`. Open in **Milestones 3–5** ([plans/MVP_PLAN.md](plans/MVP_PLAN.md)): the remaining 2 Tier B helpers, FreeBSD/OpenBSD PAL, native packages, and bootable ISOs.
