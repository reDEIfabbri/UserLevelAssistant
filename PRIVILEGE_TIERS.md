# UserLevelAssistant (`ula`) — Modular Privilege Tiers & Capability Specification

> **Related Documents**
> - **Architecture & Context Specs**: [ARCHITECTURE.md](ARCHITECTURE.md) | [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md)
> - **UML Architecture Diagram**: [architecture_uml.drawio](uml/architecture_uml.drawio)
> - **Last Updated**: `2026-12-14`

---

## 1. Design Philosophy: Zero-Root-First & UNIX Modularity

`ula` strictly follows the classic UNIX philosophy: **build small, composable, single-purpose tools and grant each tool only the minimum OS privilege required for its one job**.

Instead of relying on a single monolithic root wrapper (`ula-root-exec`), every action requested by an AI worker is classified and routed along a strict escalation ladder—never requesting higher privilege when a lower tier can fulfill the task:

1. **Tier A — Unprivileged UNIX Groups, File ACLs & `udev` Rules (Zero `UID 0`, Zero `setcap`)**: Default path for hardware probing, device diagnostics, virtual display observation (`ula-see`), documentation/log slicing (`ula-doc`, `ula-slice`), and unblocking radios.
2. **Tier B — 22 Single-Purpose `setcap` / `setgid` / D-Bus Helpers Across 6 Domains (Zero `UID 0` Elevation)**: Tiny compiled helpers carrying **one** narrow Linux capability (`capabilities(7)`), a scoped `setgid` device/log group (`ula-uinput`, `systemd-journal`, `input`), or a scoped System D-Bus / Polkit client—covering kernel/crash/process diagnostics, filtered journal & service lifecycle, motherboard/ACPI/PCIe/USB/GPU/thermal hardware tooling, networking/socket/firewall/Bluetooth diagnostics, storage/superblock/safe read-only mounts, and input/real-time/RTC utilities—without ever becoming `root`.
3. **Tier C — Narrow Single-Purpose `UID 0` Helpers (Only Where `euid == 0` Is Mandatory)**: Small, discrete helpers, run only by the `ula-tierc-broker` root service on behalf of `ulad`, strictly limited to operations where the Linux kernel or package database mandates `UID 0` (package database locks, `/lib/firmware` writes, `/etc` snapshots/patches, and root-only key operations).

### Universal Invariants for Tier B & Tier C Tools
- **Install Path & Permissions**: Helpers reside in `/usr/local/libexec/ula/` (`0750 root:ula` directory). Standard Tier B `setcap`/D-Bus binaries are owned by `root:ula` with mode **`0750`** (executable strictly by `root` and members of group `ula`, never world-executable and never writable by `ula`). Tier C binaries are **`0700 root:root`**: only `ula-tierc-broker` (root) runs them. Scoped `setgid` Tier B helpers (`ula-uinput`, `ula-journal`, `ula-input-diag`) are owned `root:<target-group>` with mode **`2750`** and an explicit POSIX ACL `u:ula:rx` so `UID ula` can invoke them without gaining direct membership in `input`, `systemd-journal`, or `ula-uinput`.
- **Startup Self-Confinement (`PR_SET_NO_NEW_PRIVS` + `Landlock LSM` + `seccomp-bpf`)**: In the first microseconds of `main()`—before parsing CLI arguments—every compiled Tier B binary executes a 3-step kernel self-sandbox:
  1. **`PR_SET_NO_NEW_PRIVS` & Bounding-Set Drop**: Sets `PR_SET_NO_NEW_PRIVS` and drops all ambient and bounding capabilities except the single required capability bit.
  2. **Landlock LSM (`landlock_restrict_self()`) with ABI Compatibility**: Queries `LANDLOCK_CREATE_RULESET_VERSION` at runtime and negotiates the access rights the running kernel supports (`helpers/common/ula_sandbox.c` defines `#ifndef` bitmask fallbacks for `LANDLOCK_ACCESS_FS_REFER` (ABI v2, Linux 5.19), `LANDLOCK_ACCESS_FS_TRUNCATE` (ABI v3, Linux 6.2), and `LANDLOCK_ACCESS_FS_IOCTL_DEV` (ABI v5, Linux 6.10) so older userspace headers compile cleanly; ABI v1 needs Linux 5.13). **Fails closed**: if Landlock is unavailable (`ENOSYS` / `EOPNOTSUPP`, e.g. not listed in the `lsm=` boot parameter), any privileged helper (holding a capability, running as root, or started setuid/setgid) refuses to run (exit `4`); only unprivileged Tier A helpers continue without it. A failed capability drop is likewise fatal. Confines kernel VFS opens strictly to the helper's one target subtree (e.g., `/sys/firmware/{dmi,acpi,efi}` for `ula-dmi-acpi`, `/var/log/journal` for `ula-journal`). Even a helper carrying `cap_dac_read_search=ep` is blocked by the kernel from opening `/etc/shadow`, `/etc/ula/secrets.vault`, or `/home/*`.
  3. **`seccomp-bpf` Syscall Filter**: Blocks `execve`/`execveat` (no subshell spawning where child execution is unneeded), blocks network socket creation on local diagnostics, leaves `ula-input-diag` with no read-type syscall at all after it opens its one device (ioctl-only allowlist), lets `ula-sock-diag`/`ula-proc-diag` hold `CAP_SYS_PTRACE` only in a scanner child that can open directories only (`openat` requires `O_DIRECTORY`; the parent drops all capabilities), and blocks netlink write message types inside `ula-fw-diag`.
- **Egress Confinement**: Every helper inherits the caller's `ula-worker.slice` `cgroupv2` and lacks `GID ula-net`, keeping even Tier C subprocesses confined behind the Layer 4 Egress Firewall.
- **DLP, Daemon UID Split & Reproducibility Integration**: `ulad` runs under its own `UID ulad` (`UID ulad != UID ula`, blocking worker `ptrace` / `/proc/<ulad-pid>/mem` reads); all stdout/stderr flows back through `ulad`'s Layer 3 Pre-Flight DLP Scrubber, and `ulad` exclusively writes `/var/log/ula/tasks/<id>/*` (`0750 ulad:ula`, `0640` read-only to `ula`) and deterministic `reproduce.sh` / `reproduce.ps1` steps.
- **No Shell Execution Escape**: None of the Tier B or Tier C binaries accept arbitrary shell strings (`sh -c ...`) or arbitrary file paths outside their single validated domain.

---

## 2. Tier A — Unprivileged UNIX Groups, File ACLs & `udev` Rules

**Privilege Level**: Normal unprivileged `UID ula` (`Zero UID 0`, `Zero setcap`).

### 2.1 Granted OS Group Memberships

| Group | Target Device / Resource | Purpose |
| :--- | :--- | :--- |
| `rfkill` | `/dev/rfkill` | Read and toggle Wi-Fi / Bluetooth soft-block states without root |
| `dialout` / `uucp` *(optional)* | `/dev/ttyUSB*`, `/dev/ttyACM*` | Hardware serial console and microcontroller diagnostics when enabled |

*(Note: `video`, `audio`, `render`, `input`, raw `uinput`, `systemd-journal`, `adm`, and `disk` are intentionally **not** granted to `UID ula`. Safely scoped access to those domains is mediated exclusively by the Landlock/`seccomp-bpf`-confined Tier B helpers in Section 3.)*

### 2.2 Explicitly Forbidden Groups
`ula` must **never** be added to any broad-privilege or secret-bearing group:
- `root`, `wheel`, `sudo` — Unrestricted administrative escalation
- `adm`, `systemd-journal` — Unfiltered read access to `/var/log/auth.log` and other users' system/session logs *(mediated instead by filtered Tier B `ula-journal`)*
- `shadow` — Read access to `/etc/shadow`
- `video`, `audio`, `render` — On most distributions these open camera nodes (`/dev/video*`), the physical console framebuffer (`/dev/fb*`) and microphone capture nodes (`/dev/snd/pcmC*D*c`), so `UID ula` could record the operator's room, voice or screen; `render` adds GPU driver attack surface for no diagnostic gain *(mediated instead by metadata-only `ula-av-diag` and `ula-gpu-diag`; `scripts/install.sh` removes these memberships on upgrade)*
- `input`, `uinput` — Direct membership in `input` would allow `UID ula` to read `/dev/input/event*` and keylog a human operator typing passwords on a physical keyboard, while raw `/dev/uinput` access without seat tagging attaches virtual keyboards to `seat0` *(mediated instead by `seccomp`-filtered `ula-input-diag` and seat-isolated `ula-uinput`)*
- `disk`, `kmem` — Raw block-device or kernel memory read/write access *(mediated instead by read-only metadata helpers `ula-smart-diag` and `ula-fs-diag`)*
- `docker`, `lxd` — Trivial host root escape via privileged containers
- `ula-operator` — Operator approval and secret-management group granting `0660` access to `/run/ula/operator.sock` (prevents `UID ula` from self-approving tasks via `ula approve`)
- `ula-net` — Reserved exclusively for the `UID ulad` daemon (blocks AI workers from reading daemon/OAuth credentials or bypassing the `AF_UNIX` Read-Only Documentation Proxy)

### 2.3 Exact `/etc/udev/rules.d/90-ula.rules` Specification
```udev
# Scope /dev/uinput solely to dedicated `ula-uinput` group (not granted directly to UID `ula`;
# accessed only through the Tier B seat-isolated helper `/usr/local/libexec/ula/ula-uinput`)
KERNEL=="uinput", SUBSYSTEM=="misc", GROUP="ula-uinput", MODE="0660"

# Bind ULA virtual input devices (`ffff:0099`) to `seat-ula` so host `seat0` ignores them
SUBSYSTEM=="input", ATTRS{id/vendor}=="ffff", ATTRS{id/product}=="0099", ENV{ID_SEAT}="seat-ula", ENV{LIBINPUT_IGNORE_DEVICE}="1"

# Allow unprivileged radio soft-unblock / status via rfkill group
KERNEL=="rfkill", SUBSYSTEM=="misc", GROUP="rfkill", MODE="0660"
```
*(Installers ensure the `ula-uinput` and `rfkill` system groups exist before reloading `udevadm control --reload-rules && udevadm trigger`.)*

### 2.4 Standard Unprivileged Probing Commands (Direct Execution as `UID ula`)
These commands run natively without `sudo` or capabilities:
- **Hardware & Kernel State**: `lspci -nnk`, `lsusb`, `lsmod`, `modinfo`, `uname -a`, `lscpu`, `lsblk -f`, `/proc/cpuinfo`, `/boot/config-$(uname -r)`
- **Network Inspection**: `ip addr`, `ip route`, `ss -tuln`
- **Virtual Display Observation & X11 Control (`:99` only)**: `ula-see` (`--tree`, `--widgets`, `--pane`, `--ocr`, `--som`, `--diff`), `ula-gui` (`click`, `drag`, `move`, `scroll` via curved Bézier/Fitts trajectory), `i3-msg -t get_tree`, `xwininfo`, `xprop`, `tmux -S /run/ula/x11/tmux.sock capture-pane` (or `/run/ula/tmux.sock` in standalone/Docker), `xdotool`, `xwit` / `XWarpPointer` (targeted strictly at `DISPLAY=:99`)
- **Integrity & Security Audit**: `ula-pkg-verify` (`dpkg --verify` / `pacman -Qkk`) and `ula-sec-audit` (`lynis`) run the stock tool as `UID ula`, confined by `helpers/common/ula_tool.c`: read-only (the audit also writes `/tmp`), no network. `ula-stress` runs `memtester` and `stress-ng` the same way, for short checks within the limits of `ula-worker.slice`; `LimitMEMLOCK=256M` of `ula-worker.service` is for its memory check. `ula-aur` runs `makepkg`, and so the code of an AUR package, with write access to one build folder, without sockets and without signals to other processes; installing the result is Tier C (`ula-pkg-local`) and always asks.
- **Documentation, Output Slicing, Filesystem & Package Inspection**: `ula-doc` (section-indexed `man`/`info`/Wiki TOC & slice reader; connects to `ulad`'s Read-Only Documentation Proxy strictly via `AF_UNIX /run/ula/doc-proxy.sock` `0660 ulad:ula` under zero TCP egress), `ula-slice` (task-scoped read-only log range/regex slicer reading `0640 ulad:ula` files under `/var/log/ula/tasks/<current-task-id>/`), `ula-fs` (Landlock/`seccomp`-confined directory listing, bounded file reads, and workspace-scoped `mkdir`/`write`/`cp`/`mv`/`rm`/`symlink`/`hardlink`), `man`, `info`, `/usr/share/doc/`, `apt-cache` (`policy`, `depends`, `rdepends`), `apt-get -s` (dry-run simulation), `pacman -Si/-Qi/-Sp`, `pactree`, and unprivileged `makepkg` build steps (see [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md))

### 2.5 Tier A Display Observation & GUI Introspection Helper (`ula-see`)
- **Binary**: `/usr/local/libexec/ula/ula-see` (`root:ula` `0750`, unprivileged Tier A — zero `UID 0`, zero `setcap`, linked with `-ldl`).
- **Purpose**: Implements the 4-tier progressive GUI perception pipeline over `ula`'s isolated virtual display (`:99` or loopback fallback `127.0.0.1:99`) and private AT-SPI2 / widget cache (`/run/ula/x11/ula-see-cache.json` or `/run/ula/ula-see-cache.json`) so both **text-only** and **vision-capable** models can inspect and drive TUIs and GUIs deterministically:
  1. **`--tree`**: Dynamically resolves `libX11.so.6` via `dlopen()` prior to Landlock/`seccomp-bpf` lockdown to query live X11 windows in-process (`XQueryTree`, `XFetchName`, `XGetGeometry`, `XTranslateCoordinates`) with zero `execve` subprocesses (or queries `i3-msg`/`xwininfo` on full desktop installs) to return active window titles, modal dialogs, and `(x, y, w, h)` geometry.
  2. **`--widgets`**: Queries `ula`'s private AT-SPI2 bus (`org.a11y.atspi`) or `ula-see-cache.json` (`/run/ula/x11/` or `/run/ula/`) to emit a numbered widget DOM (`[#1 Button "Apply" (680,260 150x34) clickable]`) usable directly by `ula-gui click #1` with zero pixels required.
  3. **`--pane` & `--ocr`**: Reads live TUI/ncurses grids via `/run/ula/x11/tmux-pane.txt` / `/run/ula/tmux-pane.txt` (`tmux -S .../tmux.sock capture-pane`) (`--pane`), and captures window-scoped `import`/`xwd` buffers into local `tesseract --psm 11` TSV OCR (`--ocr`) to emit clickable text bounding boxes for legacy Motif/Tk/FLTK/Java X11 GUIs.
  4. **`--som` & `--diff`**: Generates cropped, low-bandwidth WebP/PNG Set-of-Mark snapshots (`[1]`, `[2]` overlay badges + coordinate border) for Vision LLMs (`--som`) and reads `/run/ula/x11/panel-events.log` / `/run/ula/panel-events.log` or computes perceptual frame diffs after input actions (`--diff`).
- **Hardcoded Isolation & DLP Invariants**:
  - Connects strictly to `ula`'s virtual display (`DISPLAY=:99` or loopback `127.0.0.1:99` written to `/run/ula/x11/display` or `/run/ula/display` when `/tmp/.X11-unix` is read-only) and private D-Bus/AT-SPI2 socket (`seccomp-bpf` permits loopback `AF_INET` strictly in `127.0.0.1:99` fallback mode)—never able to attach to or capture a human user's `:0` / `wayland-0` session.
  - Masks any widget reporting `ATSPI_ROLE_PASSWORD_TEXT` or `ATSPI_STATE_SENSITIVE` (or `password`/`passphrase` labels) to `[MASKED_SECRET_FIELD]` before rendering or serialization.
  - Pipes every extracted window title, widget label, `tmux` cell, and OCR string through `ulad`'s Layer 3 Pre-Flight DLP Scrubber before returning output to the caller or LLM context.

### 2.6 Tier A GUI Action & Human-Kinematics Mouse Driver (`ula-gui`)
- **Binary**: `/usr/local/libexec/ula/ula-gui` (`root:ula` `0750`, unprivileged Tier A — zero `UID 0`, zero `setcap`, linked with `-ldl`).
- **Purpose**: Unified action wrapper that translates `ula-see` target IDs or fallback coordinates into human-realistic mouse, keyboard, and window actions strictly inside `DISPLAY=:99` / `127.0.0.1:99` (or the active PAL virtual display), logging semantic intent into `reproduce.sh` / `reproduce.ps1` and enabling post-action `ula-see --diff` verification.
- **Allowed Subcommands**:
  - `click #N` / `double-click #N` / `right-click #N` / `hover #N` / `drag #N --dx <x> --dy <y>` / `scroll #N --down|--up <steps>`
  - `move <x> <y>` / `click <x> <y> [--button left|middle|right]`
  - `type <text>` / `key <keysym>` / `layout <keymap>` (`setxkbmap`) / `mode <w>x<h>` (`xrandr`) / `focus <win>` (`i3-msg` / `wmctrl`)
- **Human-Kinematics Pointer Profile (Never Linear or Constant Speed)**:
  - Samples a `60–120 Hz` **Cubic Bézier / WindMouse** curved path with perpendicular off-axis control points (`5–15%` chord offset), `±1–2 px` micro-jitter, and slight overshoot + settle for long distances (`D > 300 px`), landing randomly inside the inner `60%` of the target widget's bounding box.
  - Scales movement duration via **Fitts's Law** (`T = a + b * log2(1 + D / W)`, `~120–450 ms`) and modulates instantaneous speed with a **Minimum-Jerk bell-shaped velocity curve** (`s(t) = 10*(t/T)^3 - 15*(t/T)^4 + 6*(t/T)^5`), followed by a `15–35 ms` pre-click settle (`22 ms` default) and `45–90 ms` button hold (`55 ms` default).
- **Pre-`seccomp` `dlopen()` & 3-Layer Injection Escalation Order**:
  0. Dynamically loads `libX11.so.6` and `libXtst.so.6` via `dlopen()` **before** Landlock and `seccomp-bpf` lockdown (`execve` blocked), so pointer trajectories drive X11 completely in-process with zero external child processes.
  1. **X11 `XTEST` (`XTestFakeMotionEvent`, `XTestFakeButtonEvent`, `XTestFakeKeyEvent`)** on `:99` / `127.0.0.1:99` (default for GTK/Qt/Tk/Electron).
  2. **Xlib Pointer Warping (`XWarpPointer`)** along each curved spline step (fallback for Motif/FLTK/Java GUIs needing `MotionNotify`/`EnterNotify` or when `XTEST` is absent).
  3. **Tier B Kernel Virtual Mouse (`ula-uinput curve-move`)** when `/dev/uinput` is writable and a `:99` application ignores X11 synthetic input.
- **Hardcoded Isolation Invariants**: Accepts strictly `:99` or loopback `127.0.0.1:99` (`seccomp-bpf` permits `AF_UNIX`, plus loopback `AF_INET` strictly when `DISPLAY=127.0.0.1:99`); refuses execution against `:0` or any human user Wayland/X11 socket, and accepts `{{ULA_SECRET:<name>}}` handles only when explicitly authorized for password widgets without echoing plaintext to logs.

### 2.7 Tier A Safe Filesystem & Workspace Helper (`ula-fs`)
- **Binary**: `/usr/local/libexec/ula/ula-fs` (`root:ula` `0750`, unprivileged Tier A — zero `UID 0`, zero `setcap`).
- **Purpose**: Gives `ula` a deterministic non-AI startup filesystem map (`map [--kv]`), bounded directory listing (`ls [-a] [-l] [-R]`), bounded pattern search (`find`), metadata inspection (`stat`), and file reads (`read`) on non-denylisted paths plus safe workspace mutations (`mkdir`, `write`, `append`, `cp`, `mv`, `rm`, `symlink`, `hardlink`) confined to `/home/ula`, `/tmp/ula-work`, and `$ULA_FS_WRITE_ROOT`. On startup and task completion, `ulad` runs `ula-fs map --kv` (zero AI) to populate `/var/lib/ula/context/fs_map.kv` (`0640`) and the Turn-1 `FSMAP` prompt block.
- **Hardcoded Safety Boundaries**:
  - Enforces the **Layer 1 Hard Path Denylist** (both lexically and after `realpath(3)`) blocking `/etc/shadow*`, `/etc/gshadow*`, `/etc/sudoers*`, `/etc/ula/*` (`secrets.vault`), `/etc/ssl/private/*`, `/etc/wireguard/*`, `/etc/NetworkManager/system-connections/*`, `/var/lib/iwd/*`, `/var/lib/ula-net/*`, `/root*`, human `/home/<other>*`, `/proc/*/{mem,environ,maps,auxv}`, `audit.jsonl`, `*.key`, `*.psk`, and `privkey*.pem` (`exit 3`).
  - Uses Landlock LSM (with `LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER` strictly on writable workspace rules), `seccomp-bpf` (no `execve`, no network, no `ptrace`), `O_NOFOLLOW` on destination writes, and ancestor `realpath` checks.
  - `hardlink <src> <dst>` verifies `S_ISREG`, blocks symlinks and `S_ISUID`/`S_ISGID` binaries, and requires `src` to be owned by `euid` or world-readable (`S_IROTH`).
  - Mutating subcommands are recorded in `reproduce.sh`, while read-only `map`/`ls`/`find`/`stat`/`read` are omitted.

### 2.8 Tier A Virtual Display App & Terminal Launcher (`ula-launch`)
- **Binary**: `/usr/local/libexec/ula/ula-launch` (`root:ula` `0750`, unprivileged Tier A — zero `UID 0`, zero `setcap`).
- **Purpose**: Lists `.desktop`/GUI binaries (`ula-launch list`) and spawns terminals/GUI apps (`kitty`, `xterm`, `dmenu_run`, `rofi`, browsers) strictly on `DISPLAY=:99` / `127.0.0.1:99` (`ula-launch run <app>`), cleanly closing the blind shortcut gap seen in `i3`.
- **Hardcoded Safety Boundaries**: Enforces `PR_SET_NO_NEW_PRIVS`, locks targets strictly to `/usr/bin`, `/usr/local/bin`, `/bin` non-SUID regular files, strips sensitive env vars (`ULA_VAULT_PATH`, `LD_PRELOAD`), and hard-blocks shells (`bash`/`sh`/`fish`), escalators (`sudo`/`su`/`pkexec`), script interpreters (`python*`/`perl`/`node`), exfil tools (`curl`/`wget`/`ssh`/`nc`), and package/disk admin binaries (`exit 3`).
- **Threat Model — the denylist is not a boundary**: Terminal emulators (`xterm`, `kitty`, `alacritty`) are allowed on purpose, and each one starts the user's login shell; `ula-gui type`/`key` can then type any command into it. Browsers and many GUI apps can also run programs. ULA therefore **assumes the AI has an arbitrary interactive shell as `UID ula` on `:99`**. The denylist only keeps routine steps in typed helpers, so they show up as named steps in the audit trail and in `reproduce.sh`; a command typed into a terminal is recorded only as `ula-gui` keystrokes and screenshots. Containment comes from what `UID ula` cannot do, whatever program it runs:
  - no root path: no sudoers entry, Tier C helpers are `0700 root:root` and only `ula-tierc-broker` runs them, for `UID ulad` only, after the approval gate;
  - polkit deny-by-default for `ula` (`configs/90-ula.rules.polkit`): only listed units and verbs, no `udisks2.*`, `set-time`, unit files or `pkexec`;
  - no network except the `ulad` fetch proxy (nftables cgroup match on `ula-worker.slice`);
  - no secrets: the vault and `operator.sock` are not readable by `ula`, and `ulad` scrubs vault values from every output it records;
  - X11/VNC access control, so other local users cannot drive the `:99` shell.
  Any new grant to `UID ula` (group, capability, polkit action, sudo rule) must be safe when used from that shell directly, not only through its helper.

---

### 2.9 The User `ula-app` (ULA Connect, Preview)

An AI provider's own app runs as `ula-app`, never as `ula`, `ulad` or an operator. The user is in no other group. It reaches `/run/ula/connect/connect.sock`, where `ulad` accepts only the read-only calls of `internal/helpers/reads.go` (Tier A and B), and the internet on ports 80 and 443, but not this computer or private networks (`configs/91-ula-connect.nft`). Confinement: [ula_connect.md](plans/specs/04_system_and_deploy/ula_connect.md) section 3.

---

## 3. Tier B — 22 Single-Purpose `setcap` / `setgid` / D-Bus Helpers (Zero `UID 0` Elevation)

**Privilege Level**: Unprivileged `UID ula` (`euid != 0`), granted one narrow Linux capability (`capabilities(7)`), a POSIX-ACL-scoped `setgid` device/journal group, or a Polkit-scoped D-Bus client per binary in `/usr/local/libexec/ula/`, and hardened at startup with `PR_SET_NO_NEW_PRIVS` + `Landlock LSM` + `seccomp-bpf`.

### 3.1 Tier B Capability Matrix (6 Domains)

**Counting note**: the domain tables below also list `ula-kmod` (B3) and `ula-mount-ctl` (B5) so each domain is complete, but both are **Tier C** helpers (`0700 root:root`, run only by `ula-tierc-broker`): loading kernel code and mounting need root, and a file capability or polkit grant would let `UID ula` bypass `ulad`'s approval gate. The toolbelt is 11 Tier A + 22 Tier B + 10 Tier C = 43 helpers.

| Domain | Binary | Path | Owner & Mode | Mechanism & Kernel Confinement | Single Purpose |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **B1: Kernel, Crash & Locks** | `ula-dmesg` | `/usr/local/libexec/ula/ula-dmesg` | `root:ula` `0750` | `cap_syslog=ep` + `seccomp-bpf` | Read kernel hardware ring buffer |
| **B1: Kernel, Crash & Locks** | `ula-crash-irq-diag` | `/usr/local/libexec/ula/ula-crash-irq-diag` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only while crash records are copied into memory; other modes capability-free; Landlock RO | Read pstore panics, ECC DIMM errors, per-CPU IRQs |
| **B1: Kernel, Crash & Locks** | `ula-proc-diag` | `/usr/local/libexec/ula/ula-proc-diag` | `root:ula` `0750` | `cap_sys_ptrace,cap_dac_read_search=p`, effective only in a directory-only scanner child (`--holders`); other modes capability-free | Lock owners and holders (`dpkg`/`pacman`/dev), `D`-state tasks, PSI |
| **B2: Services & Journal** | `ula-journal` | `/usr/local/libexec/ula/ula-journal` | `root:systemd-journal` `2750` + ACL `u:ula:rx` | `setgid systemd-journal` + Landlock RO (`/var/log/journal`, `/run/log/journal`) | Filtered `--unit`/`--kernel`/`--boot` journal reader (blocks auth/human logs) |
| **B2: Services & Journal** | `ula-svc` | `/usr/local/libexec/ula/ula-svc` | `root:ula` `0750` | System D-Bus `org.freedesktop.systemd1` + deny-by-default Polkit rule | Service lifecycle (`status`/`start`/`stop`/`restart`/`reload`) on polkit-allowlisted units only |
| **B3: Board, ACPI, USB & Power** | `ula-pci-diag` | `/usr/local/libexec/ula/ula-pci-diag` | `root:ula` `0750` | `cap_sys_admin=ep`, effective only while opening `config` files (the kernel checks the opener), then dropped + Landlock RO (`/sys/bus/pci/devices`) | Read PCIe extended 4096B config space (ASPM/AER/BARs) |
| **B3: Board, ACPI, USB & Power** | `ula-dmi-acpi` | `/usr/local/libexec/ula/ula-dmi-acpi` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only while the DMI/ACPI tables are copied into memory; other modes capability-free; Landlock RO | Inspect SMBIOS/DMI, ACPI tables/GPE storms, RO EFI vars |
| **B3: Board, ACPI, USB & Power** | `ula-usb-ctl` | `/usr/local/libexec/ula/ula-usb-ctl` | `root:ula` `0750` | `cap_dac_override=p`, effective only while the files of one action on one checked device are opened; Landlock single-file rules; one ioctl | List and reset USB devices, switch autosuspend, unbind/bind drivers |
| **B3: Board, ACPI, USB & Power** | `ula-power-thermal` | `/usr/local/libexec/ula/ula-power-thermal` | `root:ula` `0750` | `cap_dac_override=p`, effective only while the files of one setting are opened; Landlock (sysfs read-only, plus those files); no CPU register access | Temperatures, throttling, power limits, battery; governor, turbo, ASPM policy until reboot |
| **B3: Board, ACPI, USB & Power** | `ula-gpu-diag` | `/usr/local/libexec/ula/ula-gpu-diag` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only for one open + Landlock RO (`/sys/class/drm`, single-file rules for allowlisted debugfs text files; never `amdgpu_vram`) | Inspect GPU ring hangs, KMS clocks, debugfs & EDID state |
| **B3: Board, ACPI, USB & Power** | `ula-kmod` | `/usr/local/libexec/ula/ula-kmod` | `root:root` `0700` | **Tier C** via `ula-tierc-broker`, always asks the operator; keeps only `CAP_SYS_MODULE` + Landlock RO + `seccomp-bpf` (no forced load or removal) | Load/reload installed `root:root` kernel modules with params |
| **B4: Net, Sockets, FW & BT** | `ula-net-diag` | `/usr/local/libexec/ula/ula-net-diag` | `root:ula` `0750` | `cap_net_raw=ep,cap_net_bind_service=ep` | ICMP echo, ARP, Path-MTU blackhole probe, DHCP dry-run, LLDP/CDP |
| **B4: Net, Sockets, FW & BT** | `ula-net-ctl` | `/usr/local/libexec/ula/ula-net-ctl` | `root:ula` `0750` | `cap_net_admin=ep` + Landlock (`/proc/sys/net/{ipv4,core}`) | Link up/down, Wi-Fi scan, ethtool, whitelisted net sysctl tests |
| **B4: Net, Sockets, FW & BT** | `ula-sock-diag` | `/usr/local/libexec/ula/ula-sock-diag` | `root:ula` `0750` | `cap_sys_ptrace,cap_dac_read_search=ep`, effective only in a directory-only scanner child; parent capability-free + Landlock | Map listening/active sockets to owning PID/unit (`NETLINK_SOCK_DIAG`) |
| **B4: Net, Sockets, FW & BT** | `ula-fw-diag` | `/usr/local/libexec/ula/ula-fw-diag` | `root:ula` `0750` | `cap_net_admin=ep` + `seccomp-bpf` RO netlink filter | Read-only `nftables`/`iptables`/conntrack ruleset & counter dump |
| **B4: Net, Sockets, FW & BT** | `ula-bt-ctl` | `/usr/local/libexec/ula/ula-bt-ctl` | `root:ula` `0750` | `cap_net_admin=p`, effective only to switch the adapter or bind the scan socket + `seccomp-bpf` (raw HCI sockets only) + locked socket filter (no pairing keys) | Adapter state, restart, power, named devices nearby |
| **B5: Storage, FS & Mounts** | `ula-smart-diag` | `/usr/local/libexec/ula/ula-smart-diag` | `root:ula` `0750` | `cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep`, one at a time: open, then one in a command child that sends only fixed commands; capless parent decodes | Read-only SATA/NVMe SMART health, temps & error logs |
| **B5: Storage, FS & Mounts** | `ula-fs-diag` | `/usr/local/libexec/ula/ula-fs-diag` | `root:ula` `0750` | `cap_dac_read_search=ep` for the one `open()`; capless reader child limited by seccomp to `pread64` in the first 1 MiB; capless parent decodes | Read UUIDs (`blkid`), superblocks, MD-RAID & LVM headers |
| **B5: Storage, FS & Mounts** | `ula-mount-ctl` | `/usr/local/libexec/ula/ula-mount-ctl` | `root:root` `0700` | **Tier C** via `ula-tierc-broker`; RO loop/removable mounts by two processes: a worker under Landlock + `seccomp-bpf`, and one that can only attach and detach (no udisks polkit grant) | Mount `.iso`/images/USB strictly under `/run/ula/mounts/<name>` (`ro,nosuid,nodev,noexec`) |
| **B6: Input, RT & RTC Clock** | `ula-uinput` | `/usr/local/libexec/ula/ula-uinput` | `root:ula-uinput` `2750` + ACL `u:ula:rx` | `setgid ula-uinput` + Landlock (`/dev/uinput`) | Seat-isolated virtual **pointer** on `seat-ula` (`ffff:0099`; no keyboard) |
| **B6: Input, RT & RTC Clock** | `ula-input-diag` | `/usr/local/libexec/ula/ula-input-diag` | `root:input` `2750` + ACL `u:ula:rx` | `setgid input`; one open (only for `--abs`), drop the group, then a `seccomp-bpf` allowlist of `EVIOCGID`, `EVIOCGABS`, `write`, `exit_group` | Physical input capability/quirk `ioctl` inspection (zero keylogging) |
| **B6: Input, RT & RTC Clock** | `ula-rt-test` | `/usr/local/libexec/ula/ula-rt-test` | `root:ula` `0750` | `cap_sys_nice=p` (dropped after setup; `ioprio` and higher nice values never use it) + `seccomp-bpf` pinning `setpriority` to the validated PID and value | Real-time `SCHED_FIFO`/`SCHED_RR` audio latency test & `UID ula` nice |
| **B6: Input, RT & RTC Clock** | `ula-av-diag` | `/usr/local/libexec/ula/ula-av-diag` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only while the nodes are opened + Landlock per-file (`/dev/snd/controlC*`, `/dev/video*`; never PCM/framebuffer) + phase-2 `seccomp-bpf` (seven queries, everything else kills) | Sound card, mixer, jack and camera metadata; cannot capture audio or images |
| **B6: Input, RT & RTC Clock** | `ula-time-ctl` | `/usr/local/libexec/ula/ula-time-ctl` | `root:ula` `0750` | `cap_sys_time=p` + Landlock RO (`/sys/class/rtc` and single files) + a filter for one `clock_settime` | Clock and RTC status, forward-only clock step |

---

### 3.2 Per-Binary Specifications

#### Domain B1 — Kernel Ring Buffer, Crash/ECC, IRQ & Process/Lock Diagnostics

##### 1. `/usr/local/libexec/ula/ula-dmesg`
- **Capability & Confinement**: `cap_syslog=ep` + `PR_SET_NO_NEW_PRIVS` + `seccomp-bpf` (no `execve`, no network sockets).
- **Purpose**: Reads the kernel ring buffer (`/dev/kmsg` / `syslog(2)`) when `kernel.dmesg_restrict = 1`.
- **Allowed Arguments**: `--level=...`, `--facility=...`, `--since=...`, `--follow` (time/line bounded).
- **Hardcoded Restrictions & What It Cannot Do**:
  - Rejects `-C` / `--clear` and `-c` / `--read-clear` (cannot wipe kernel audit evidence).
  - Rejects `--console-off` / `--console-on` / `--console-level` (cannot alter console logging).
  - Strips or masks raw kernel pointer addresses (`%pK`) and streams stdout through the Layer 3 DLP Scrubber; cannot read arbitrary files or inspect user processes.

##### 2. `/usr/local/libexec/ula/ula-crash-irq-diag`
- **Capability & Confinement**: File capability `cap_dac_read_search=p` (permitted, not effective). `--pstore` raises it after Landlock (only `/sys/fs/pstore`, `/var/lib/systemd/pstore` and the backend name) and `seccomp-bpf` are active, copies the records, and drops it for good before parsing. `--edac` and `--irq` read world-readable files without it.
- **Purpose**: Inspects previous-boot pstore kernel panics, oopses, and Machine Check Exceptions (MCEs), DIMM slot ECC correctable/uncorrectable error counts, and per-CPU IRQ storm / MSI-X affinity state.
- **Allowed Arguments**: `--pstore`, `--edac`, `--irq [num]`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Strictly `O_RDONLY`; never deletes or clears `/sys/fs/pstore` records and never opens `/etc`, `/home`, or `/proc/<pid>/mem`.
  - Leaves out kernel addresses, register dumps, code bytes and the kernel command line, and routes output through the Layer 3 DLP Scrubber.

##### 3. `/usr/local/libexec/ula/ula-proc-diag`
- **Capability & Confinement**: File capabilities `cap_sys_ptrace,cap_dac_read_search=p` (permitted, not effective). `--locks`, `--dstate` and `--psi` drop all capabilities first and read only world-readable files (`/proc/locks`, `/proc/<pid>/{stat,comm,status}`, PSI). Only `--holders` forks a scanner child that stacks `ULA_SECCOMP_OPEN_DIRS_ONLY` (`openat` requires `O_DIRECTORY`), raises the two capabilities, readlinks `/proc/<pid>/fd/*`, and sends only the PIDs whose link equals the requested path; the parent drops every capability right after `fork`, then applies Landlock.
- **Purpose**: Identifies which PID holds a lock on `/var/lib/dpkg/lock-frontend` or `/var/lib/pacman/db.lck` (`--locks`), which processes have a whitelisted device or lock file open (`--holders`, e.g. `/dev/snd/pcmC0D0p`), which tasks are stuck in `D` state (`--dstate`), and cgroupv2 CPU/memory/IO PSI stalls (`--psi`).
- **Allowed Arguments**: `--locks <path>`, `--holders <path>`, `--dstate`, `--psi [<cgroup>]`. No argument names a PID.
- **Hardcoded Restrictions & What It Cannot Do**:
  - While capabilities are effective no regular file can be opened, so `/proc/<pid>/{environ,mem,maps,auxv,cmdline}` are out of reach structurally; `ptrace`, `process_vm_*` and signals are denied throughout. (Landlock cannot express "allow `/proc/*/fd`, deny `/proc/*/environ`", and blocking `ptrace(2)` does not stop `open()` with `CAP_SYS_PTRACE`, so the earlier design could not hold.)
  - No kernel stacks: `/proc/<pid>/stack` needs `CAP_SYS_ADMIN`; hung-task traces come from `ula-dmesg`.
  - Paths are canonicalized and must match a whitelist (`/var/lib/dpkg/lock*`, apt list/archive locks, `/var/lib/pacman/db.lck`, `/run/lock/*`, `/var/lock/*`, `/dev/snd/*`, `/dev/dri/*`, `/dev/video*`, `/dev/ttyUSB*`, `/dev/ttyACM*`, `/dev/rfkill`).

---

#### Domain B2 — Service Lifecycle & Filtered System Logs *(Compensating for Banning `systemd-journal` / `adm`)*

##### 4. `/usr/local/libexec/ula/ula-journal`
- **Mechanism & Confinement**: `2750 root:systemd-journal` + POSIX ACL `u:ula:rx` + Landlock RO (`/var/log/journal`, `/run/log/journal`, `/etc/machine-id`) + `seccomp-bpf`.
- **Purpose**: Compiled `sd_journal_*` reader allowing `ula` to inspect why a service (`NetworkManager`, `bluetooth`, `nginx`, `pipewire`, `postgresql`) failed or crashed without granting `ula` the `systemd-journal` or `adm` group.
- **Allowed Arguments**: `--unit <service>`, `--kernel`, `--boot 0|-1`, `--since <ts>`, `--lines <N>`, `--priority <lvl>`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Hard-blocks `SYSLOG_FACILITY=4/10` (`auth`/`authpriv`), `_COMM=sshd`, `sudo`, `su`, `polkitd`, `ulad`, `login`, `passwd`, and any `_UID` belonging to the human operator's interactive desktop session.
  - For protected units (`ssh.service`, `ulad.service` and others) it shows only what systemd (`_PID=1`) says about them.
  - Pipes every journal line through the Layer 3 DLP Scrubber before returning stdout.

##### 5. `/usr/local/libexec/ula/ula-svc`
- **Mechanism & Confinement**: `0750 root:ula` (System D-Bus `org.freedesktop.systemd1` / `systemctl` client governed by `/etc/polkit-1/rules.d/90-ula.rules`) + Landlock + `seccomp-bpf` (`AF_UNIX` only).
- **Purpose**: Lists non-sensitive unit state (`list [--active|--failed|--all]`) and manages system service lifecycle (`status`, `start`, `stop`, `restart`, `reload`, `daemon-reload`) after configuration patches, recording verified `start`/`restart` state transitions into `reproduce.sh`. `enable`/`disable` return `POLICY_DENY` (exit 3): polkit does not grant `manage-unit-files` to `ula`, so the operator runs them.
- **Allowed Arguments**: `list [--active|--failed|--all] [--dry-run]`, `<status|start|stop|restart|reload> <unit> [--dry-run]`, `daemon-reload [--dry-run]`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - The boundary is `polkitd`, not `ula-svc`: `UID ula` can call `systemctl` directly from `:99`, so the polkit rule grants `manage-units` only for lifecycle verbs on the explicit `ULA_MANAGED_UNITS` list and denies everything else (transient units, `debug-shell`, `emergency`/`poweroff` targets, unit files, `set-environment`).
  - `ula-svc` additionally rejects changes to protected units (`ulad.service`, `nftables.service`, `iptables.service`, `ufw.service`, `sshd.service`, `polkit.service`, `dbus.service`, `systemd-logind.service`, `display-manager.service`, `getty@*`) early with a clear `SECURITY_DENY` message.

---

#### Domain B3 — Motherboard, BIOS/ACPI, PCIe, USB Quirks, GPU Debugfs & Power/Thermals

##### 6. `/usr/local/libexec/ula/ula-pci-diag`
- **Capability & Confinement**: `cap_sys_admin=ep`, raised only for the `openat` of the requested `config` files and dropped before the first read (the kernel decides the readable size from the opener's credentials; `CAP_SYS_RAWIO` yields only 64 bytes) + Landlock RO (`/sys/bus/pci/devices`) + `seccomp-bpf` installed first.
- **Purpose**: Read-only inspection of `/sys/bus/pci/devices/*/config` (256-byte and 4096-byte PCIe config space for ASPM, AER, L1 substates, and BAR allocation on older motherboards—matching `lspci -vvv`).
- **Allowed Arguments**: `--device <BDF>` (e.g., `0000:03:00.0`) or `--all`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Opens PCI sysfs `config` nodes strictly with `O_RDONLY` (never `O_WRONLY` or `O_RDWR`).
  - Never opens `/dev/mem`, `/dev/kmem`, or `/dev/port`; cannot alter device registers or kernel memory.

##### 7. `/usr/local/libexec/ula/ula-dmi-acpi`
- **Capability & Confinement**: File capability `cap_dac_read_search=p` (permitted, not effective). `--dmi` and `--acpi-tables` raise it after Landlock (only `/sys/firmware/{dmi,acpi}/tables`) and `seccomp-bpf` (`openat` for reading only) are active, copy the tables, and drop it for good before parsing. `--gpe` and `--efi-vars` run without it.
- **Purpose**: Inspects SMBIOS/DMI tables (DDR2/DDR3/DDR4 DIMM slot population, SPD speeds, BIOS version quirks), ACPI tables (`DSDT`, `FACP`, `MCFG`, `HPET`, `APIC`), `/sys/firmware/acpi/interrupts/*` (detecting ACPI GPE interrupt storms pegging a CPU core at 100% on older boards/laptops), and read-only EFI boot variables.
- **Allowed Arguments**: `--dmi`, `--acpi-tables`, `--gpe`, `--efi-vars`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Never prints serial numbers, UUIDs or asset tags, nor the Windows licence tables (`MSDM`, `SLIC`); redacts likely disk serial numbers and MAC addresses in boot entry titles.
  - Strictly `O_RDONLY`; never writes EFI boot variables (`efivarfs` writes blocked) or ACPI overrides.

##### 8. `/usr/local/libexec/ula/ula-usb-ctl`
- **Capability & Confinement**: File capability `cap_dac_override=p` (permitted, not effective). `list` drops it first. An action checks the device without it, then Landlock leaves only the files of that action writable (the device node, its `power/control`, or the driver's `bind`/`unbind`), the capability is effective while they are opened, and is dropped for good. The checks then run again before anything happens. `seccomp-bpf` allows no ioctl but `USBDEVFS_RESET`.
- **Purpose**: Lists USB devices; restarts a hung Wi-Fi or Bluetooth dongle, sound card, serial adapter or tuner; switches autosuspend; unbinds and binds a driver.
- **Allowed Arguments**: `list`, `reset <bus:dev|bus-port>`, `autosuspend <bus-port> <on|auto>`, `rebind <bus-port> <driver>`.
- **Hardcoded Restrictions & What It Cannot Do** (each refused with exit 3):
  - Hubs, and devices with an input interface (class `0x03`) or an input device behind them. A Bluetooth adapter is refused while any Bluetooth keyboard, mouse or controller is connected.
  - Devices without interfaces: the system (e.g. USBGuard) has blocked them, so they could be a keyboard.
  - Devices another program drives through `usbfs`.
  - Disks in use: they are opened with `O_EXCL`, which sees mounts in every mount namespace, LVM, RAID, encryption and swap, and keeps new ones out until the action is done. A disk that cannot be checked counts as in use.
  - The drivers `usbhid`, `hid-generic`, `usbkbd`, `usbmouse`, `hub`, `usb` and `usbfs`. No raw USB transfers, no `authorized`, no new device IDs.

##### 9. `/usr/local/libexec/ula/ula-power-thermal`
- **Capability & Confinement**: File capability `cap_dac_override=p` (permitted, not effective). `--thermal` and `--battery` drop it first: everything they read is world-readable. A setting raises it after Landlock (sysfs read-only, write access only to the files of that one setting) while it opens them, and drops it for good before it writes. `seccomp-bpf` blocks `execve`, sockets, `ptrace`, and mount/module calls.
- **Purpose**: Shows temperatures, fans, CPU throttling, frequency, power limits and battery wear; tests a CPU governor, turbo or PCIe ASPM policy until the next reboot.
- **Allowed Arguments**: `--thermal`, `--battery`, `--governor <performance|schedutil|powersave|ondemand|conservative>`, `--turbo <0|1>`, `--aspm <default|performance|powersave|powersupersave>`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - No access to CPU registers (`/dev/cpu/*/msr`), and no `cap_sys_rawio`: the kernel's own counters show throttling. Voltage, power limits, frequency limits and fan speeds cannot be changed.
  - If one CPU refuses a setting, the others get their old value back. Never prints battery serial numbers.

##### 10. `/usr/local/libexec/ula/ula-gpu-diag`
- **Capability & Confinement**: `cap_dac_read_search=p`, effective only while the Landlock rules are made and one debugfs file is opened, then dropped. Landlock RO: `/sys/class/drm`, `/sys/devices` and **single-file rules** for allowlisted debugfs text files (a rule for all of `/sys/kernel/debug/dri` would expose raw video memory) + `seccomp-bpf`.
- **Purpose**: Connectors, monitor EDID errors, clocks and throttling (from world-readable sysfs, without the capability), stuck GPU rings and the active planes and modes (debugfs, `0700 root:root`).
- **Allowed Arguments**: `--list`, `--card <0..7>`, and one of `--clocks`, `--edid`, `--hangcheck`, `--framebuffer`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Never opens for writing, and never opens `amdgpu_gpu_recover` (reading it resets the card), `i915_wedged`, video memory or saved error states (they contain buffer contents).
  - Monitor serial numbers, names of programs that own a framebuffer, and kernel addresses are not printed.

##### 11. `/usr/local/libexec/ula/ula-kmod`
- **Mechanism & Confinement**: A **Tier C** helper (`0700 root:root`) run only by `ula-tierc-broker` on behalf of `ulad`, and one of the helpers `ulad` always holds for the operator (`Ask: Always` in `internal/helpers`, under every `approval_policy`, including `auto`). A `cap_sys_module` file capability is not used: `UID ula` could run it from its `:99` shell and load modules without any approval. At start the helper drops every capability except `CAP_SYS_MODULE`, then applies Landlock (read-only: the running kernel's module directory, `modprobe.d`, module and device information) and `seccomp-bpf` (the flags that skip version checks or force a removal, and `init_module`, end the process).
- **Purpose**: Loads, unloads or reloads installed kernel modules until the next boot, e.g. to test `power_save=0` for `iwlwifi`.
- **Allowed Arguments**: `load <module> [param=val ...]`, `unload <module>`, `reload <module> [param=val ...]`; `--dry-run` shows the plan. `ulad` runs the dry run itself, so the operator sees which modules go and come and which connections drop; what the helper refuses is not asked.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Module files only through `modules.dep` in `/lib/modules/$(uname -r)/`; every directory and the file must be `root:root` and not writable by others, and no symlink is followed.
  - Applies the options in `modprobe.d` and on the kernel command line like `modprobe`, and refuses a module that the administrator turned off with an `install` line.
  - Never loads `evbug`, `lkdtm`, `mce_inject` or `netconsole`.
  - Never unloads a driver with a disk, keyboard, mouse or power button behind it, a storage module in use, or Bluetooth modules while a Bluetooth input device is connected.
  - `reload` opens every file before it unloads anything, loads the driver again without the new parameters if they are refused, and finishes even if the task is cancelled.

---

#### Domain B4 — Networking, Port Ownership, Read-Only Firewall Diagnostics & Bluetooth HCI

##### 12. `/usr/local/libexec/ula/ula-net-diag` *(Expanded)*
- **Capability & Confinement**: `cap_net_raw=ep,cap_net_bind_service=ep` + `PR_SET_NO_NEW_PRIVS` + `seccomp-bpf` (socket family/protocol) + locked classic-BPF receive filters on packet sockets (`SO_LOCK_FILTER`, then no further `bind`/`setsockopt`).
- **Purpose**: Performs ICMP echo (`ping -I <iface>`), ARP/neighbor link-layer checks, Path-MTU (`IP_PMTUDISC_DO`) blackhole discovery (for broken PPPoE/WireGuard/router MTUs), non-destructive port-68 DHCP `DHCPOFFER` dry-run discovery, and passive LLDP/CDP switch-port discovery while confined inside `ula-worker.slice`.
- **Allowed Arguments**: `ping -I <iface> [-c <N>] [-W <sec>] <target>`, `arp <iface> <target>`, `pmtud -I <iface> <target>`, `dhcp-probe <iface> [--timeout <1..10>]`, `lldp <iface> [--timeout <5..65>]`, `sandbox-check`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Blocks raw packet capture (`AF_PACKET` sniffing) on `lo` or non-LLDP/DHCP user traffic; `dhcp-probe` never sends `DHCPREQUEST` or alters active routes/IPs.
  - Packet sockets bypass the `inet` egress rules. the link-layer egress table (`configs/ula-l2-egress.nft.in`, a `netdev` egress chain loaded by `ula-l2-egress` for every interface and reloaded by udev when one appears) lets only ARP, LLDP and DHCPDISCOVER frames from `skuid ula` out (plus the IP Layer 4 already allows: TTL-1 echo requests and loopback replies from 5900/6099), with or without `PACKET_QDISC_BYPASS`; forwarded traffic and other users are not affected. `arp` and `dhcp-probe` send a frame the table must drop before every probe and refuse (exit `4`) unless it is dropped; `lldp` only listens and cannot send (seccomp). Receive filters are locked before the socket is bound. Details in [ula-net-diag.md](plans/specs/02_tier_b/ula-net-diag.md).

##### 13. `/usr/local/libexec/ula/ula-net-ctl`
- **Capability & Confinement**: `cap_net_admin=ep` + Landlock (`/proc/sys/net/ipv4`, `/proc/sys/net/core`) + `seccomp-bpf`.
- **Purpose**: Brings network interfaces up or down (`ip link set <iface> up/down`), lists nearby Wi-Fi networks (`nl80211` scan), inspects link/driver state (`ethtool`), and tests whitelisted runtime `/proc/sys/net/{ipv4,core}/*` sysctls (e.g., `ip_forward`, `rp_filter`, `tcp_mtu_probing`).
- **Allowed Arguments**: `link-up <iface>`, `link-down <iface>`, `wifi-scan <iface>`, `ethtool-info <iface>`, `sysctl-test <whitelisted-key> <val>`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Explicitly refuses `NETLINK_NETFILTER` (`NFT_MSG_*`) and `iptables` `SO_SET_REPLACE` operations so it can **never** weaken or alter the Layer 4 Egress Firewall.
  - Refuses creating outbound tunnels (`tun`/`tap`/`wireguard` peer endpoints) to external hosts or renaming/deleting interfaces.
  - Refuses `link-down` on the only connection of the computer, which would cut the assistant off from its AI model.

##### 14. `/usr/local/libexec/ula/ula-sock-diag`
- **Capability & Confinement**: `cap_sys_ptrace=ep,cap_dac_read_search=ep`, effective only in a forked scanner child that stacks `ULA_SECCOMP_OPEN_DIRS_ONLY` (directories only) and sends back only `pid inode` pairs for sockets in the parsed table; the parent clears its effective set at start, drops every capability right after `fork`, then applies Landlock RO `/proc`. Base `seccomp-bpf` denies `execve`, non-netlink sockets, `ptrace` and `process_vm_*`.
- **Purpose**: Uses `NETLINK_SOCK_DIAG` + `/proc/<pid>/fd/*` socket-inode matching to report `(proto, local_addr:port, peer_addr:port, state, pid, comm, unit)` when unprivileged `ss -tulnp` hides which daemon owns a conflicting port (e.g., port 53 `systemd-resolved` vs `dnsmasq`, or port 80 `apache2` vs `nginx`).
- **Allowed Arguments**: `--listen`, `--tcp`, `--udp`, `--port <N>`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Cannot open `/proc/<pid>/{environ,mem,maps,auxv}` or any regular file while capabilities are effective, and never reads socket payloads. (The scan runs before Landlock because a Landlock domain also blocks ptrace-mode access to `/proc/<pid>/fd` of every outside process; until 2026-12-14 that hid every socket owner.)

##### 15. `/usr/local/libexec/ula/ula-fw-diag`
- **Capability & Confinement**: `cap_net_admin=ep` + `seccomp-bpf` (netlink family limited to `NETLINK_NETFILTER`, iptables `SO_SET_*` options denied) + Landlock. seccomp cannot read netlink payloads, so `GET`-only is enforced by fixed request code, not by the kernel.
- **Purpose**: Read-only host firewall inspector dumping active `nftables`/`iptables` rulesets, packet/byte drop counters, and conntrack summaries so `ula` can diagnose why host firewall rules are dropping LAN or service traffic without opening mutation capability in `ula-net-ctl`.
- **Allowed Arguments**: `--nft`, `--iptables`, `--conntrack-summary`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Builds only `GET` requests from fixed code (the only AI input is a validated table name), so it cannot add, modify, or flush Layer 4 Egress Firewall or host firewall rules; seccomp additionally denies iptables `SO_SET_REPLACE` and non-netfilter netlink families.

##### 16. `/usr/local/libexec/ula/ula-bt-ctl`
- **Capability & Confinement**: `cap_net_admin=p`, effective only while the adapter is switched or the scan socket is bound, then dropped + `seccomp-bpf` (only raw HCI sockets, listed ioctls) + Landlock RO (`/sys`, the parts about Bluetooth, rfkill and input devices). `info` uses no capability.
- **Purpose**: Shows the adapter state (on, blocked, hanging, version), restarts a hung adapter, switches it on or off, and lists the named devices nearby.
- **Allowed Arguments**: `info [hciN]`, `reset <hciN>`, `power <hciN> <on|off>`, `scan <hciN> [--timeout <1..15>]`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Never sees what Bluetooth devices send, nor pairing keys: it has no `cap_net_raw`, and a locked socket filter makes the kernel drop everything but scan results.
  - Refuses to cut off a connected Bluetooth keyboard or mouse, or to switch Bluetooth off when no other keyboard exists.
  - Cannot pair, connect or read stored keys. See [ula-bt-ctl.md](plans/specs/02_tier_b/ula-bt-ctl.md).

---

#### Domain B5 — Storage SMART, Filesystem Superblocks & Safe Diagnostic Mounts *(Compensating for Banning `disk`)*

##### 17. `/usr/local/libexec/ula/ula-smart-diag`
- **Capability & Confinement**: `cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep`, never effective together: `cap_dac_read_search` for the one `open()` of the validated node (Landlock single-file rule), then `cap_sys_rawio` (SATA) **or** `cap_sys_admin` (NVMe; the kernel requires it for Get Log Page) in a command child that sends only built-in read commands and does not decode the answers (seccomp: one `ioctl` request on the device fd, `write` to its pipe, `exit_group`; anything else kills it). The parent drops all capabilities and decodes. seccomp cannot inspect the ATA command or NVMe opcode, hence the split.
- **Purpose**: Reads disk health, attributes, error counters and temperature of SATA and NVMe disks without adding `ula` to the `disk` group.
- **Allowed Arguments**: `--device /dev/sdX` or `/dev/nvmeX[nY]`, `--health`, `--attributes`, `--error-log`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - No raw sector reads, writes, self-tests, erase, format or firmware commands; no partitions, `sg` or device-mapper nodes.
  - Never prints the serial number; the model name is reduced to harmless characters.

##### 18. `/usr/local/libexec/ula/ula-fs-diag`
- **Capability & Confinement**: `cap_dac_read_search=ep`, effective only for the one `open()` of the validated node, under Landlock (`/sys` and a single-file rule for that node; never all of `/dev`, which with this capability would expose `/dev/input/event*` keystrokes). A reader child without capabilities then copies the header into a pipe (seccomp: `pread64` on the device fd with `offset + count <= 1 MiB`, `write` to the pipe, `exit_group`; anything else kills it). The parent drops all capabilities and the device, keeps only `/sys`, and decodes.
- **Purpose**: Reports partition type, UUID and label, ext4/XFS/Btrfs superblock health and error counts, MD-RAID state, and LVM volume names without adding `ula` to `disk`.
- **Allowed Arguments**: `--probe <dev>` or `--superblock <dev>` (disk, partition, `md`, `loop`, `dm` or `/dev/mapper` name), `--raid`, `--lvm`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Reads **only** fixed-offset filesystem magic/superblock and LVM/MD header regions (`<= 1 MiB` metadata header offsets) and emits structured fields—never reads arbitrary disk sectors or unmounted user file contents.

##### 19. `/usr/local/libexec/ula/ula-mount-ctl`
- **Mechanism & Confinement**: A Tier C helper (`0700 root:root`) run only by `ula-tierc-broker` on behalf of `ulad`; `mount` follows the approval policy, `list` and `umount` never ask. Two processes, because the kernel refuses to attach or detach a mount from a process under Landlock:
  - the **worker** (Landlock + `seccomp-bpf`) checks the source, reads its type and creates the detached read-only mount;
  - the **attacher** (no Landlock; `CAP_SYS_ADMIN` only) can attach the mount it is handed below `/run/ula/mounts` and detach from there. Its `seccomp-bpf` allowlist has 9 system calls and none that opens a file, starts a program or reaches the network.
  Must **not** use `udisks2` via polkit: polkit cannot force `ro`, and any `udisks2` grant is also usable by `UID ula` directly (`udisksctl mount` rw, outside `/run/ula/mounts/`), so the polkit rule denies all `udisks2.*` actions.
- **Purpose**: Temporarily mounts vendor driver `.iso` images, disk images and USB media so `ula` can extract firmware blobs or inspect packages.
- **Allowed Arguments**: `mount [--dry-run] <image|/dev/disk> <name>`, `umount <name>`, `list`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Mounts only on `/run/ula/mounts/<safe-name>`, always `ro,nosuid,nodev,noexec` (checked again in the kernel's mount list); never read-write, never over a system directory, at most 8 at a time.
  - Sources: `.iso`/`.img` files below `/var/lib/ula/workspace` that belong to `ula` or `ulad`, and removable USB/SD disks or their partitions. Refuses fixed disks, device-mapper, symbolic links, and anything mounted or used as swap elsewhere.
  - The kernel parses the image, so it must not change meanwhile: its file belongs to root while it is mounted, and an image somebody still has open for writing is refused.
  - File permissions on the medium stay in force: `ula` cannot read a private file of another user on an ext4 stick.

---

#### Domain B6 — Virtual/Physical Input Peripherals, Real-Time Audio Scheduling & Hardware RTC Clock *(Compensating for Banning `input`)*

##### 20. `/usr/local/libexec/ula/ula-uinput`
- **Mechanism & Confinement**: `2750 root:ula-uinput` + POSIX ACL `u:ula:rx` + Landlock (`/dev/uinput`) + `seccomp-bpf` *(alternatively `root:ula` `0750` with `cap_dac_override=ep` Landlock-pinned to `/dev/uinput`)*.
- **Purpose**: Injects kernel-level synthetic input (`evemu` / `uinput`) exclusively into `ula`'s virtual seat (`ID_SEAT=seat-ula`) when an application inside `:99` ignores synthetic X11 XTEST (`xdotool`) or `XWarpPointer` events, including streaming curved relative mouse trajectories generated by `ula-gui`'s human-kinematics engine.
- **Allowed Arguments**: `click <button>`, `scroll <steps>`, `move <dx> <dy>`, `curve-move <dx> <dy> [--target-width <W>]` (`click`/`scroll` are currently stubs).
- **Hardcoded Restrictions & What It Cannot Do**:
  - Never opens `/dev/input/event*` for reading (cannot keylog physical keyboards or mice).
  - Seat tagging (`ID_SEAT`, `LIBINPUT_IGNORE_DEVICE`) only affects libinput/logind consumers: the kernel VT console still receives `EV_KEY` events from every input device, so a uinput keyboard could switch to and type on physical text consoles, trigger Magic SysRq, or send Ctrl+Alt+Del. The helper is therefore **pointer-only**: it registers only `EV_REL` and `BTN_*` codes, and `type`/`key` exit `3` (`POLICY_DENY`); keyboard input for `:99` goes through `ula-gui type`/`key` (XTest).
  - Hardcodes virtual device USB/input IDs (`id.vendor=0xffff`, `id.product=0x0099`, matched by `/etc/udev/rules.d/90-ula.rules` to `ENV{ID_SEAT}="seat-ula"`, `ENV{LIBINPUT_IGNORE_DEVICE}="1"`) so synthetic events can never target the human operator's physical `seat0` console, Xorg, or Wayland session.

##### 21. `/usr/local/libexec/ula/ula-input-diag`
- **Mechanism & Confinement**: `2750 root:input` + POSIX ACL `u:ula:rx`. Names, IDs, properties and supported codes are read from world-readable sysfs without the group. Only `--abs` (axis ranges) opens a device: Landlock allows that single node from the start, the group is given up for good right after the open, and a `seccomp-bpf` allowlist then leaves four things: `EVIOCGID`, `EVIOCGABS`, `write` to fd 1/2 and `exit_group`. Anything else kills the process. The caller has the same UID, so the process is not dumpable: `ula` cannot trace it or copy its open device.
- **Purpose**: Inspects physical touchpad, trackpoint, graphics tablet, or mouse hardware capability bits (`libinput` quirks / `evdev` properties) on laptops without adding `ula` to the `input` group.
- **Allowed Arguments**: `--list`, `--device /dev/input/eventN [--bits] [--props] [--abs]`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Cannot read input events, poll held keys/switches/LEDs/multitouch slots or grab a device. `EVIOCGABS` also returns the axis' current position: it is erased and never printed.
  - Serial numbers are never shown and Bluetooth addresses are hidden.

##### 22. `/usr/local/libexec/ula/ula-rt-test`
- **Capability & Confinement**: `cap_sys_nice=p` + Landlock without any rule + `seccomp-bpf`. One process per CPU sets its limit, then its priority, drops the capability, and is left with `clock_nanosleep`, `clock_gettime` and `exit_group`.
- **Purpose**: Measures how late a `SCHED_FIFO` thread wakes up on each CPU (`cyclictest` style, for PipeWire/JACK dropouts) and adjusts `nice`/`ioprio` of `UID ula` processes.
- **Allowed Arguments**: `latency-probe [--duration <1..10>] [--prio <1..80>] [--interval-us <200..2000>]`, `renice <pid> <-10..19>`, `ioprio <pid> <be:0..7|idle>`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Never a priority above 80, and never a freeze: a hard `RLIMIT_RTTIME` kills a measuring process that uses the CPU for 200 ms without sleeping. The CPU quota of `ula-worker.slice` does not apply to real-time threads, and an administrator may have switched off the kernel's own throttling, so neither is relied on.
  - Only processes of `UID ula`. The capability is used only to lower a nice value, behind a filter that allows that one `setpriority` call; otherwise it is dropped first and the kernel refuses other users' processes.

##### 23. `/usr/local/libexec/ula/ula-time-ctl`
- **Capability & Confinement**: `cap_sys_time=p`, dropped at once by `--rtc-status`. Landlock RO: `/sys/class/rtc`, `/sys/devices`, the hint, the boot ID, `systemd-timesyncd`'s clock file and `/etc/adjtime`. No sockets. The last `seccomp-bpf` filter leaves `clock_settime(CLOCK_REALTIME)`, `clock_gettime`, `write` and `exit_group`.
- **Purpose**: Shows system clock, hardware clock and network time, and recovers machines with an empty CMOS battery (they boot in 1970 or 2009 and fail every TLS and package signature check).
- **Allowed Arguments**: `--rtc-status`, `--step-forward <rfc3339-or-epoch>`, `--step-to-floor`. Network time is started with `ula-svc restart systemd-timesyncd.service`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - The new time is never the argument. It is the time `ulad` learned in this boot (`/run/ula/time-hint`; the argument must agree within 300 s), or the floor (build day or the last synchronisation of `systemd-timesyncd`), and only if the clock is behind it. An arbitrary future date would be irreversible.
  - **Never backward**, so expired certificates cannot be made valid again and audit timestamps stay in order.
  - Never the hardware clock (it follows network time), and no step while network time keeps the clock.

##### 24. `/usr/local/libexec/ula/ula-av-diag`
- **Capability & Confinement**: `cap_dac_read_search=p`, effective only while the nodes are opened + Landlock with one rule per device file (`/dev/snd/controlC<N>`, `/dev/video<N>`) and RO `/proc/asound` and `/sys`. Once a device is open, a second `seccomp-bpf` filter allows exit, output and seven metadata queries; everything else (`read`, `mmap`, `REQBUFS`, `ELEM_WRITE`, ...) kills the process.
- **Purpose**: Replaces `UID ula`'s former `video`/`audio`/`render` memberships for "no sound" and "camera not found" diagnosis: card/codec identity, PCM list, mixer switch/volume state, jack detection, camera capabilities and formats.
- **Allowed Arguments**: `snd [--card <N>]`, `mixer --card <N>`, `cam [--dev <N>]`.
- **Hardcoded Restrictions & What It Cannot Do**:
  - Cannot open PCM, framebuffer, DRM or HID nodes (no Landlock rule), cannot read device data or start a camera stream (phase-2 filter), and changes no mixer value. See [ula-av-diag.md](plans/specs/02_tier_b/ula-av-diag.md).

---

## 4. Tier C — Narrow Single-Purpose `UID 0` Helpers

**Privilege Level**: `euid == 0` via `ula-tierc-broker` (jobs only from `UID ulad`), restricted solely to operations where the Linux kernel or distro package manager strictly requires `UID 0` (locking `/var/lib/dpkg/lock` / `/var/lib/pacman/db.lck`, writing `root:root` files under `/etc` or `/lib/firmware`, and managing `0600` private key files).

### 4.1 Tier C Root Broker (`ula-tierc-broker`)
**Tier C root broker (`ula-tierc-broker`)**: `UID ula` has **no** `sudo` rights. A small root service (`ula-tierc-broker.service`, `Slice=ula-worker.slice` so the Layer 4 egress rules still apply to helpers and package scriptlets) listens on `/run/ula/tierc.sock` and accepts jobs **only** from `UID ulad` (and root) via `SO_PEERCRED`. It runs only the 10 Tier C helpers (`0700 root:root` in `/usr/local/libexec/ula/`, not executable by `UID ula`) with a fixed root environment (`PATH`, `DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none`, `NEEDRESTART_MODE=a`). Because the AI's UID has no path to root, `ulad`'s approval gate is authoritative (an earlier design used `/etc/sudoers.d/90-ula` for `UID ula`, which let the AI bypass the gate from its `:99` shell; `install.sh` now removes that file).

### 4.2 Tier C Helper Matrix & Per-Binary Specifications

| Helper | Path | Owner & Mode | Single Responsibility |
| :--- | :--- | :--- | :--- |
| `ula-etc-snapshot` | `/usr/local/libexec/ula/ula-etc-snapshot` | `root:root` `0700` | Sanitized `/etc` & pkg-list git commit/rollback |
| `ula-etc-patch` | `/usr/local/libexec/ula/ula-etc-patch` | `root:root` `0700` | Allowlisted, content-validated `/etc` edit + blind secret injection |
| `ula-pkg-install` | `/usr/local/libexec/ula/ula-pkg-install` | `root:root` `0700` | Dry-run-checked repo package install/upgrade |
| `ula-pkg-local` | `/usr/local/libexec/ula/ula-pkg-local` | `root:root` `0700` | Inspected, SHA-256-pinned local DKMS/AUR package install (always approved) |
| `ula-fw-install` | `/usr/local/libexec/ula/ula-fw-install` | `root:root` `0700` | Inspected, SHA-256-pinned firmware install into `<fwroot>/updates/` (always approved) |
| `ula-cert-op` | `/usr/local/libexec/ula/ula-cert-op` | `root:root` `0700` | Root-side TLS/SSH/WG keygen returning pubkey/hash only |
| `ula-fsck` | `/usr/local/libexec/ula/ula-fsck` | `root:root` `0700` | Check/repair one unmounted file system with the confined stock tool (repair always approved) |
| `ula-kmod` | `/usr/local/libexec/ula/ula-kmod` | `root:root` `0700` | Load/unload/reload installed kernel modules with params (always asks; see §3.2 #11) |
| `ula-mount-ctl` | `/usr/local/libexec/ula/ula-mount-ctl` | `root:root` `0700` | `ro,nosuid,nodev,noexec` mounts under `/run/ula/mounts/` (see §3.2 #19) |
| `ula-recover` | `/usr/local/libexec/ula/ula-recover` | `root:root` `0700` | Copy a disk to `/var/lib/ula-recover/<name>` and find files in the copy, with the confined stock tools (always approved) |

#### 1. `/usr/local/libexec/ula/ula-etc-snapshot`
- **Purpose**: Commits or restores sanitized `/etc` configurations and installed-package manifests (`dpkg -l` / `pacman -Q`) in `/var/lib/ula/config-history.git`.
- **Hardcoded Restrictions**: Enforces Layer 5 `.gitignore` rules so `/etc/shadow*`, `/etc/gshadow*`, `/etc/ssl/private/*`, `*.key`, `*.psk`, and every Wi-Fi profile (NetworkManager `system-connections/`, `wpa_supplicant.conf`, `wpa_supplicant/`, `iwd/`, which hold secrets resolved by `ula-etc-patch`) are never staged, committed, or printed in diffs; profiles an older snapshot tracked are untracked on the next commit, so rotating a secret leaves no old value in new history. Task rollback still works for them: each commit copies the Wi-Fi profiles into `config-history.git/ula-profile-backups/<commit>/` (inside the `0700 root` git dir), kept for the newest 10 snapshots only, and `rollback --file` restores from there (or removes a profile that did not exist at that snapshot).

#### 2. `/usr/local/libexec/ula/ula-etc-patch`
- **Purpose**: Applies a validated configuration template to an allowlisted file under `/etc/`, performs in-memory `{{ULA_SECRET:<name>}}` substitution from `/var/lib/ula/secrets.vault` (`0600 ulad`, the single vault; read here as root), and invokes `ula-etc-snapshot` automatically before and after writing.
- **Hardcoded Restrictions**:
  - Writes only allowlisted targets, each with a line-level content validator: `NetworkManager/system-connections/*.nmconnection` (keyfile, no `[vpn]`, forced `0600`), `wpa_supplicant.conf` / `wpa_supplicant/*.conf` (no `pkcs11_*`/`opensc_*`/`load_dynamic_eap`, fixed `ctrl_interface`, forced `0600`), `modprobe.d/*.conf` (`options`/`blacklist` only), `sysctl.d/*.conf` (`net.*`, `vm.*`, `fs.inotify.*`, `fs.file-max`), `resolv.conf` (resolver directives), `apt/sources.list` + `apt/sources.list.d/*.list` (`deb`/`deb-src` over `http(s)`, no `trusted=`/`allow-insecure`, every `signed-by` file directly in a system keyring dir), `apt/sources.list.d/*.sources` (deb822 with the same rules, known fields only), `systemd/network/*.network` (address, route, DNS and DHCP client settings from a fixed list; no `NFTSet=`, DHCP server or forwarding; forced `0644`), `pacman.d/mirrorlist` (`Server = http(s)://`), and `default/grub` (known `GRUB_*` keys, no shell metacharacters, unquoted values without whitespace, no `init=`/`rdinit=`/`lsm=`/`security=`/`systemd.*`/`rd.break`/`single`/`emergency` kernel parameters).
  - `--mode` only `0644`/`0600` (forced `0600` with secrets); templates must resolve under `/home/ula/`, `/tmp/ula-work/`, `/var/log/ula/tasks/` or `/var/lib/ula/workspace/` (there only single-link files owned by `ula` or `ulad`).
  - Secret placement: `{{ULA_SECRET:<name>}}` placeholders are accepted only in the Wi-Fi targets (NetworkManager keyfiles, wpa_supplicant) and only as the entire value of a password-type key (`psk`, `password`, `sae_password`, `wep_key*`/`wep-key*`, `private_key_passwd`, `pin`, …): a secret in a module option, sysctl or kernel command line would become world-readable via `/sys/module`, `/proc/sys` or `/proc/cmdline`, and one in `identity`/`ssid` would be sent in clear to whichever network the profile names.
  - Per-secret binding: the operator binds each secret to `/etc` target globs and a Wi-Fi SSID (`ula secret bind`, `/var/lib/ula/secrets.bind`); a placeholder is injected only into a matching file whose profile SSID equals the bound SSID, and unbound secrets are refused, so the AI cannot aim a stored password at a network of its choosing. Enterprise (EAP) secrets (`password`/`private_key_passwd` in a wpa_supplicant block, any secret in a NetworkManager `[802-1x]` section) also need a bound server domain (`--eap-domain`): the profile must verify the server against the system CA store (`ca_cert`/`ca-cert`/`ca_path` under `/etc/ssl/certs/`, `/etc/ca-certificates/`, `/etc/pki/`, `/usr/share/ca-certificates/` or `/usr/local/share/ca-certificates/`, or NetworkManager `system-ca-certs=true`) and carry a single `domain_suffix_match`/`domain_match` equal to the bound domain; otherwise a rogue access point with the same SSID could present any certificate and collect the password.
  - Requires operator approval under the default `approval_policy = tier_c_all`; the approval request shows `ulad`'s `--diff` preview (secret values hidden) and pins the template's SHA-256, so a template swapped after approval is refused.
  - Defense-in-depth path denylist blocks `/etc/shadow*`, `/etc/gshadow*`, `/etc/sudoers*`, `/etc/polkit-1/*`, `/etc/pam.d/*`, `/etc/ula/*`, and `/etc/ssl/private/*`.
  - Cannot execute shell commands or read back plaintext secrets from the vault to stdout.
  - Emits the sanitized template patch (retaining `{{ULA_SECRET:<name>}}`) into `patches/` and `reproduce.sh`.

#### 3. `/usr/local/libexec/ula/ula-pkg-install`
- **Purpose**: Executes non-interactive repository package installations or upgrades (`apt-get` / `pacman -S`) after running an internal dry-run dependency check.
- **Hardcoded Restrictions**:
  - Enforces non-interactive environment variables (`DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none`, `NEEDRESTART_MODE=a`) and safe conffile defaults (`--force-confdef`, `--force-confold`).
  - Parses the dry-run plan and aborts immediately if it proposes removing essential base packages (`systemd`, active `linux-image-*` / `linux`, `sudo`, `openssh-server`, core networking).
  - Blocks `Pre-Invoke`/`Post-Invoke` override flags and records the verified install command to `reproduce.sh`.
  - Downloads first through the fetch proxy (`--download-only` / `pacman -Sw`), then installs from the cache with no proxy variables in an empty network namespace, so package scripts have no network at all.

#### 4. `/usr/local/libexec/ula/ula-pkg-local`
- **Purpose**: Installs one package archive that `ula` built unprivileged (DKMS `.deb`, AUR `.pkg.tar.zst`, built with `makepkg` without `-s`/`-i`; dependencies come from the repositories through `ula-pkg-install`). `inspect <archive>` reports metadata, a file summary and the full text of every install script; `install --sha256 <hex> <archive>` installs the root-owned staged copy with that hash.
- **Boundary**: the package's scripts run as root, so the operator's approval is the boundary. `ulad` always asks, under every `approval_policy`. It runs `inspect` itself first, shows that report in the approval request and pins the SHA-256, so a different archive cannot be installed after approval.
- **Hardcoded Restrictions**:
  - The archive must be a regular, single-link file owned by `ula` under `/home/ula`, `/tmp/ula-work` or `/var/lib/ula/workspace`. It is opened `O_PATH|O_NOFOLLOW` and parsed by `dpkg-deb`/`bsdtar` running as `nobody`.
  - Refuses (exit `3`) setuid/setgid files, files in protected paths (sudoers, polkit, PAM, `passwd`/`shadow`, `ld.so.preload`, ULA's own files and units) and `..` paths. A script-text tripwire (`secrets.vault`, `/dev/tcp/`, ...) catches careless scripts only.
  - `.deb` installs use `apt-get install --no-download`, which simulates first (essential-package removal refused) and never leaves a half-configured package; Arch uses `pacman -U --needed`. Both run with no proxy variables in an empty network namespace, so install scripts have no network.

#### 5. `/usr/local/libexec/ula/ula-fw-install`
- **Purpose**: Installs one firmware file a driver requests (`inspect --dest <name> <file>`, then `install --sha256 <hex> --dest <name> <file>`), optionally rebuilding the initramfs (`update-initramfs`, `mkinitcpio` or `dracut`).
- **Boundary**: firmware runs on devices that can usually reach host memory (DMA), so the operator's approval is the boundary. `ulad` always asks. It shows its own inspect report and the file's provenance (`downloaded by ula-fetch from <url>`, or "NOT downloaded by ula-fetch"), and pins the SHA-256.
- **Hardcoded Restrictions**:
  - Writes only to `<firmware root>/updates/<name>` (`0644 root:root`, created with `O_NOFOLLOW`), which the kernel searches first and no package owns: distribution files are never overwritten, and `remove` / `ula rollback` undoes the install.
  - Refuses CPU microcode (`intel-ucode/`, `amd-ucode/`), AMD PSP firmware (`amd/`) and `regulatory.db`: those come from packages only. The source must be a regular, single-link file owned by `ula` or `ulad` in the AI's workspace.

#### 6. `/usr/local/libexec/ula/ula-cert-op`
- **Purpose**: Generates TLS keys (self-signed certificate or CSR), SSH keys and WireGuard keypairs on the root side, with `0600 root:root` private keys at fixed, ULA-prefixed paths: `/etc/wireguard/<iface>.key`, `/etc/ssl/private/ula-<name>.key` and `/etc/ssh/ula_<name>.key`. The `/etc` snapshot excludes all of them.
- **Hardcoded Restrictions**:
  - Never returns private key bytes or PEM private key blocks; returns **only** the public key, certificate path and SHA-256 fingerprint, or the CSR. Generation tools' output is discarded, and the helper checks its own output before printing it.
  - Never touches system host keys or existing keys. `--rotate` keeps the old key as `*.old-<time>.key`, and symlinked targets are refused. The CN is restricted to a DNS name, so it cannot inject subject fields.

#### 7. `/usr/local/libexec/ula/ula-fsck`
- **Purpose**: Checks ext, XFS, FAT and Btrfs file systems and repairs ext, XFS and FAT, with `e2fsck`, `xfs_repair`, `fsck.fat` and `btrfs`.
- **Hardcoded Restrictions**:
  - The tool runs as `UID 0` without capabilities or network, with Landlock access to the one device and the undo directory only (`helpers/common/ula_tool.c`). No option from the AI reaches it.
  - `repair` always asks, needs the file system's UUID, and refuses devices in use, RAID members and disks that report they are failing. It first saves what it overwrites, or the approval request says that there is no undo.

#### 8. `/usr/local/libexec/ula/ula-recover`
- **Purpose**: Copies a failing or damaged disk once with `ddrescue`, lists its partitions with `testdisk`, and finds files in the copy with `photorec`.
- **Hardcoded Restrictions**:
  - The tools run as `UID 0` without capabilities or network (`helpers/common/ula_tool.c`). `ddrescue` can read the one device and write the one result directory. `photorec` and `testdisk`, which parse whatever is on the disk, get no device, and the copy read-only.
  - `image`, `retry` and `files` always ask. `status`, `stop` and `partitions` do not.
  - Results go to `/var/lib/ula-recover/<name>` (`0700 root`) only. The output has numbers: no labels, file names or content.
  - The source is opened with `O_EXCL` for the whole copy, so it is not in use and nobody can mount it meanwhile. A target on the same disk is refused through partitions, LVM, RAID, LUKS and Btrfs.
  - A copy is continued only from the same disk (size, model and serial number, stored as a hash).
  - The helper never deletes a copy or recovered files, and neither does `install.sh --uninstall --purge`.

---

## 5. Cross-Platform PAL Mapping of Tiers A, B, and C

The `PrivilegeBackend` in `ulad`'s Platform Abstraction Layer (PAL) maps the exact same three-tier least-privilege boundary onto each supported OS across all 6 Tier B domains:

| Tier | Linux | FreeBSD / OpenBSD | macOS (`Darwin`) | Windows (`Win32 / NT`) |
| :--- | :--- | :--- | :--- | :--- |
| **Tier A** *(Unprivileged)* | OS group `rfkill` (no `video`/`audio`/`render`) + `/etc/udev/rules.d/90-ula.rules` + `:99` `ula-see` (`--tree`/`--widgets`/`--pane`/`--ocr`/`--som`), `ula-gui`, `ula-launch`, `ula-doc`, `ula-slice`, `ula-fs` | OS groups (`video`, `wheel`-excluded, `dialer`) + `/etc/devfs.rules` device ACLs + `:99` `ula-see`, `ula-gui`, `ula-launch`, `ula-doc`, `ula-slice`, `ula-fs` | Hidden `ula` user + non-privileged groups + unprivileged CLI/X11 probes (`ula-see` on XQuartz/`Xvfb`) | Local `ula` user + standard device read ACLs + non-elevated `winget`/`scoop` queries |
| **Tier B** *(Zero-Root Scoped Capabilities — 6 Domains)* | **Single-purpose binaries** in `/usr/local/libexec/ula/` hardened with `PR_SET_NO_NEW_PRIVS` + `Landlock LSM` + `seccomp-bpf` (`setcap` bits, POSIX-ACL `2750` `setgid` helpers for `ula-journal`/`ula-input-diag`/`ula-uinput`, and the Polkit-allowlisted `ula-svc`) | Capsicum-sandboxed helpers + `doas` rules that either pin every argument of a read-only command (`cmd /sbin/dmesg args`, `cmd /usr/sbin/acpidump args -t`, `cmd /sbin/pfctl args -sr`) or run a ULA helper that validates its arguments (`usbconfig`, `ifconfig`, `rtprio`, …); never a raw binary without `args` (`pfctl -d` disables the firewall); `kldload` and `mount` are Tier C | Unprivileged XPC helpers + TCC-scoped Accessibility/Screen Recording entitlements (`ula-see` `CGWindowList`/`AXUIElement`/ScreenCaptureKit, `CGEventPost`, `CGVirtualDisplay`) + unprivileged `ioreg`/`log show`/`pfctl -sr` RO/`networksetup`/`hdiutil attach -readonly` | Dedicated non-admin Windows service/token privileges (`ula-see` `EnumWindows`/UIAutomation/`PrintWindow`, `CreateDesktopW`, `IddCx`, Event Log reader scoped to non-Security channels, WMI/PnP/ACPI/SMART RO queries, `NetCfg`/read-only `Get-NetFirewallRule`). Windows has no per-binary privilege (`setcap`): a privilege on the `ula` token is usable by every process `ula` starts, so privileged Tier B work (`SeSystemtimePrivilege`, `SeIncreaseBasePriorityPrivilege`) runs as typed verbs on a separate `ula-tierb-svc` service account, never on the `ula` token; `SeLoadDriverPrivilege` is Tier C only (`ulad-svc` `kmod`/`fw-install`, always approved). See `plans/CROSS_PLATFORM_PLAN.md` §4.9 |
| **Tier C** *(Narrow Elevated Helpers)* | Discrete `/usr/local/libexec/ula/ula-*` binaries (`0700 root:root`) run only by `ula-tierc-broker` for `UID ulad` | Same helpers via `ula-tierc-broker` as a root `rc.d` daemon (`UID ulad` only); **no** `doas` rule for a Tier C helper (it would skip operator approval) | Same helpers via a root `launchd` broker that accepts `ulad` only (no `sudoers` entry for `ula`, no arbitrary shell execution; Homebrew installs stay unprivileged where supported) | `ulad-svc` Named Pipe (`\\.\pipe\ula-tier-c`) (openable by the `ulad` service account only, never by `ula`) exposing **only** strict RPC verbs (`etc-snapshot`, `etc-patch`, `pkg-install`, `pkg-local`, `fw-install`, `cert-op`, `kmod`, `mount-ctl`)—no raw `cmd.exe`/`powershell.exe` elevation |

---

## 6. References & Status

- **Companion Specs & Diagrams**: [ARCHITECTURE.md](ARCHITECTURE.md) | [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md) | [architecture_uml.drawio](uml/architecture_uml.drawio)
