# System Specification: OS Configurations, Security Policies & Virtual Display Startup

> **Scope**: Exact on-disk specifications for every configuration file, OS access policy, firewall rule, `systemd` unit, and `:99` virtual display script provisioned by `install.sh` (Linux/BSD), `install.ps1` (Windows), and the ISO/Docker builders.

---

## 1. Control Plane Configuration (`/etc/ula/config.toml`)
- **Owner & Mode**: `0644 root:root` *(contains zero secrets; safe for operator inspection)*.
- **Key Sections**:
  - `[daemon]`: `operator_socket = "/run/ula/operator.sock"`, `worker_socket = "/run/ula/worker.sock"`, `doc_proxy_socket = "/run/ula/doc-proxy.sock"`, `listen_http = "127.0.0.1:8420"`.
  - `[brain]`: `backend = "demo"` (runtime-switchable via Web UI provider submenus: **Gemini**, **OpenAI**, **OpenRouter**, **Local LAN**, **CLI Bridge**, **Demo**), `failover_order = ["cli_bridge", "oauth_device", "http_api", "local_lan"]`, `strict_local_llm = false`, per-transport `model`, `base_url`, `cli_binary`, `quota_sleep_enabled = true`.
  - `[display]`: `backend = "xvfb_i3"`, `display = ":99"` (or `/run/ula/x11/display` / `/run/ula/display` loopback fallback `127.0.0.1:99`), `resolution = "1280x720x24"` (`1280x720x16` low-RAM option), `cursor_name = "left_ptr"`, `ffmpeg_draw_mouse = true`, `ffmpeg_fps = 25` (`mpegts`/`mpeg1video` & `mpjpeg`), `pointer_kinematics = "bezier_fitts_minjerk"`.
  - `[doc_proxy]`: `offline_only = false` *(automatically forced `true` whenever `[brain] strict_local_llm = true`)*, `whitelist_domains = ["wiki.archlinux.org", "wiki.debian.org", "wiki.gentoo.org", "docs.freebsd.org", "manpages.debian.org"]`, `max_response_bytes = 524288`.

## 2. Secret Vault (`/var/lib/ula/secrets.vault`, single source of truth)
- **Owner & Mode**: `0600 ulad:ula-net`; never readable by `UID ula`.
- **Writer**: only `ulad` (on behalf of `ula secret set|rm` over `operator.sock`, the Web UI, and `ula auth login`). `ula secret --vault-file` edits the file directly only for offline use while `ulad` is stopped.
- **Readers**: `ulad` (in-memory Aho-Corasick DLP automaton, reloaded on `SIGHUP`) and root Tier C helpers (`ula-etc-patch`) via `ula-tierc-broker`.
- **Structure**: plaintext `name=value` lines. It is **not encrypted**: protection is the file mode plus UID separation. Runtime-only values (Web UI token, API key supplied via config/env) are never written to it.
- **Migration**: `install.sh` merges a legacy `/etc/ula/secrets.vault` into it (existing names win) and deletes the legacy file; `ulad.service` no longer uses `LoadCredential=`.

## 3. Tier C Root Broker (`ula-tierc-broker.service`, replaces `/etc/sudoers.d/90-ula`)
- **Tier C root broker (`ula-tierc-broker`)**: `UID ula` has **no** `sudo` rights. A small root service (`ula-tierc-broker.service`, `Slice=ula-worker.slice` so the Layer 4 egress rules still apply to helpers and package scriptlets) listens on `/run/ula/tierc.sock` and accepts jobs **only** from `UID ulad` (and root) via `SO_PEERCRED`. It runs only the 8 Tier C helpers (`0700 root:root` in `/usr/local/libexec/ula/`, not executable by `UID ula`) with a fixed root environment (`PATH`, `DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none`, `NEEDRESTART_MODE=a`). Because the AI's UID has no path to root, `ulad`'s approval gate is authoritative (an earlier design used `/etc/sudoers.d/90-ula` for `UID ula`, which let the AI bypass the gate from its `:99` shell; `install.sh` now removes that file).
- **Unit**: `configs/ula-tierc-broker.service` (`User=root`, `Slice=ula-worker.slice`, `Requires=`/`After=ula-worker.service` so the egress ruleset is loaded first, `Before=ulad.service`).
- **Protocol**: `POST http://unix/v1/exec` with `{"tool","args","env","timeout_sec"}` → `{"output","exit_code"}`; non-Tier-C tools are refused with exit `3`; only `ULA_TASK_DIR`, `LANG`, `LC_ALL` pass through from the request environment (`internal/tierc`).
- **No `sudoers` entry for `UID ula`**: `install.sh` deletes any legacy `/etc/sudoers.d/90-ula`.

## 4. Scoped Polkit Rule (`/etc/polkit-1/rules.d/90-ula.rules`)
- **Owner & Mode**: `0644 root:root`.
- **Policy Summary**: deny by default for `UID ula` (polkit authorizes the user, so every grant is also reachable from the AI's `:99` shell):
  - Grants `org.freedesktop.systemd1.manage-units` only for `verb` ∈ {`start`, `stop`, `restart`, `reload`, `try-restart`, `reload-or-restart`, `reload-or-try-restart`} on units listed in `ULA_MANAGED_UNITS`; transient units (`systemd-run`), `debug-shell.service`, `emergency`/`rescue`/`poweroff` targets and every other unit are denied.
  - Grants `systemd1.reload-daemon`, `timedate1.set-timezone`/`set-ntp`, `locale1` and `hostname1` setters, and `NetworkManager` `network-control` / `enable-disable-*` / `wifi.scan` / `reload`.
  - Denies `manage-unit-files`, `set-environment`, `timedate1.set-time`, `NetworkManager.settings.modify.*` (secrets via `GetSecrets`), all `udisks2.*`, `policykit.exec`, and every unlisted action.
  - Operators extend `ULA_MANAGED_UNITS` per host; never add `ula*`, firewall, ssh, polkit, dbus, logind, display manager, getty, journald, auditd or apparmor units.

## 5. `udev` Seat Isolation Rules (`/etc/udev/rules.d/90-ula.rules`)
- **Owner & Mode**: `0644 root:root`.
- Scopes `/dev/uinput` to `GROUP="ula-uinput", MODE="0660"`, tags virtual input `ffff:0099` with `ENV{ID_SEAT}="seat-ula", ENV{LIBINPUT_IGNORE_DEVICE}="1"`, and scopes `/dev/rfkill` to `GROUP="rfkill", MODE="0660"`.

## 6. Layer 4 Worker Egress Firewall (`/etc/nftables.d/90-ula-egress.nft`)
- **Policy**: Attached to `output` hook (`type filter hook output priority 0`):
  - Permits loopback (`oifname "lo"`) reply packets from `tcp sport 5900 ct direction reply accept` so `x11vnc` inside `ula-worker.slice` can answer local VNC client connections without opening worker-initiated egress.
  - Permits loopback X11 over TCP for display `:99` only (`oifname "lo" ip daddr 127.0.0.1 tcp dport 6099 accept` + `tcp sport 6099` replies), used by `ula-x11-session`'s `127.0.0.1:99` fallback when another user owns a stale `/tmp/.X11-unix/X99`; Xvfb requires the MIT-MAGIC-COOKIE. All other localhost TCP stays dropped.
  - Accepts `127.0.0.1:3142` (`ulad` fetch proxy) **after** the `meta skuid "ula"` drop, so only root package jobs in the slice reach it; `tests/security_boundary_test.sh` proves both sides in network namespaces.
  - Drops all outbound IPv4/IPv6 packets from worker sockets, whatever the protocol (TCP, UDP, ICMP, UDP-Lite, SCTP, raw IP; including `127.0.0.1` TCP), from two independent matches, except ICMP with TTL/hop limit 1 (on-link diagnostics; never forwarded by a router), while leaving `AF_UNIX` IPC sockets (`/run/ula/doc-proxy.sock`, `/run/ula/worker.sock`) unaffected:
    - `meta skuid "ula"` → every socket owned by the worker user, in any cgroup (no boot-order dependency).
    - `socket cgroupv2 level 2 "ula.slice/ula-worker.slice"` AND `meta skgid != ula-net` → also catches UID 0 children started through `sudo` (Tier C helpers, package scriptlets). systemd treats `-` as slice hierarchy, so `ula-worker.slice` lives under `ula.slice`, never under `system.slice` (`systemd.slice(5)`).
  - **Loading**: `ula-worker.service` runs `ExecStartPre=+/usr/sbin/nft -f /etc/nftables.d/90-ula-egress.nft` on every start. `nft` resolves `socket cgroupv2` paths to a cgroup inode at load time, so the rules must be (re)loaded once the slice exists; distro default `/etc/nftables.conf` files do not include `nftables.d/` either. The file is idempotent (`table` + `delete table` + redefine), and the worker refuses to start if loading fails.
  - Equivalent rules elsewhere (derivation in `plans/CROSS_PLATFORM_PLAN.md` §4.6): `pf` `block out quick proto {tcp udp} user ula` on FreeBSD/OpenBSD/macOS (`pf` `user` matches TCP/UDP only; ICMP/raw stay closed because unprivileged users cannot open them on the BSDs, while macOS allows unprivileged ICMP, an open decision); persistent WFP filters at the ALE connect/accept layers matching the `ula` user on Windows.

## 6b. Link-Layer Egress (`/etc/nftables.d/91-ula-l2-egress.nft`)
- **Why**: `AF_PACKET` frames skip the `inet` hooks of §6. UID `ula` holds `CAP_NET_RAW` only inside `ula-net-diag`, but what it sends should not depend on that helper's code alone.
- **Policy**: `table netdev ula_l2_egress`, chain `type filter hook egress devices = { "*" }`: frames from sockets not owned by `ula` pass; from `ula` only ARP, LLDP and DHCPDISCOVER (UDP `0.0.0.0:68 → 255.255.255.255:67`, BOOTREQUEST, option 53 = 1 first) pass, everything else is counted and dropped. Kernel-generated frames have no socket owner and are not matched.
- **Loading**: `ula-worker.service` `ExecStartPre=-+/usr/sbin/nft -f /etc/nftables.d/91-ula-l2-egress.nft`, after §6. Non-fatal (`-`): Linux before 5.16 has no egress hook, and wildcard device names need a recent kernel and nft; there the worker still starts and `ula-net-diag`'s link-layer probes stay unavailable (their self-test fails).
- **Test**: `tests/security_boundary_test.sh` loads the file into a throwaway user+network namespace with a veth pair and sends one frame of each kind (skipped where unprivileged namespaces are not available).

## 6a. Fetch Policy (`[fetch]` in `/etc/ula/config.toml`)
- **Modes**: `off` (no downloads), `allowlist` (only `allowed_hosts`), `sources` (default: hosts named in `/etc/apt/sources.list{,.d/*.list,.d/*.sources}`, `/etc/pacman.d/mirrorlist`, `/etc/pacman.conf`, re-read every 30 s, plus `allowed_hosts`), `any` (any public host).
- **Keys**: `allowed_hosts` (exact names, `*.domain` for subdomains, IP literals; listing a host also permits it to resolve to a private address), `allowed_ports` (default `[80, 443]`), `allow_plain_http` (default `true`; apt/pacman verify signatures), `max_bytes` (default 512 MiB per request), `proxy_listen` (default `127.0.0.1:3142`, loopback only).
- **Enforcement** (in `ulad`, `internal/fetch`): GET/HEAD and CONNECT only; every redirect re-checked; DLP check on the full URL; internal addresses refused at connect time unless explicitly allowed; every decision logged (destination only).
- **Consumers**: `ula-tierc-broker --fetch-proxy http://127.0.0.1:3142` (proxy variables for Tier C helpers) and the `ula-fetch` tool (saves to `/var/lib/ula/workspace/downloads/`). Changing the port requires editing `proxy_listen`, `90-ula-egress.nft` and `ula-tierc-broker.service` together.

## 7. `systemd` Units (`ulad.service`, `ula-worker.service`, `ula-worker.slice` & `ula.tmpfiles`)
- **`ula-worker.slice`**: Enforces `CPUQuota=75%`, `MemoryHigh=512M`, `TasksMax=256` (tunable for older hardware) and isolates all `UID ula` shells, `:99` GUI apps, Tier B helpers, and Tier C child subprocesses under one `cgroupv2` tree.
- **`ula-worker.service`**: Runs `/usr/local/sbin/ula-worker` under `User=ula`, `Group=ula`, `Slice=ula-worker.slice` with `RuntimeDirectory=ula/x11`, `RuntimeDirectoryPreserve=yes`, `ULA_ENABLE_VNC=1`, `ULA_LAUNCH_DEMO_TERM=1`, `--x11-session /usr/local/libexec/ula/ula-x11-session`, and `--use-sudo` (owning `:99` inside `ExecStart=`'s cgroup and long-pollling `/run/ula/worker.sock`).
- **`ulad.service`**: Runs `/usr/local/sbin/ulad` as `User=ulad`, `Group=ula-net`, `CapabilityBoundingSet=`, `NoNewPrivileges=yes`, `PrivateTmp=yes`, `BindPaths=-/tmp/.X11-unix`, `ReadWritePaths=/var/lib/ula /var/lib/ula-net /var/log/ula /var/cache/ula/docs-offline`, `RuntimeDirectory=ula`, `RuntimeDirectoryMode=0755`, `RuntimeDirectoryPreserve=yes`.
- **`/etc/tmpfiles.d/ula.conf` (`configs/ula.tmpfiles`)**: Pre-creates `/run/ula`, `/run/ula/x11`, `/var/lib/ula-net` (`0700 ulad:ula-net`), `/var/lib/ula/workspace` (`0770 ula:ula-net`), and `/var/cache/ula/docs-offline` (`0750 ulad:ula`, with cached files written `0640 ulad:ula` so `UID ula` can read offline slices under Landlock without write/poison access).

## 8. Virtual Display `:99` Startup (`/usr/local/libexec/ula/ula-x11-session` & `ula-x11-panel.py`)
- Ensures `/tmp/.X11-unix` (`chmod 1777`) when permitted and launches `Xvfb :99 -screen 0 1280x720x24 -auth <run-dir>/xauth -nolisten tcp`; if `/tmp/.X11-unix` is read-only or restricted inside a sandbox/container, automatically falls back to `Xvfb :99 -screen 0 1280x720x24 -auth <run-dir>/xauth -nolisten unix -listen tcp` and writes the active display string (`:99` or `127.0.0.1:99`) to `/run/ula/x11/display` (native `ula-worker.service`) or `/run/ula/display` (Docker/standalone) for `ulad`, `ula-see`, `ula-gui`, and `ffmpeg`. **Access control**: `ula-x11-session` first writes an MIT-MAGIC-COOKIE (FamilyWild entry, `mcookie` + `xauth`) to `<run-dir>/xauth` (`0600`, owned by `ula`, ACL `u:ulad:r` for the `ffmpeg` live stream) and starts Xvfb with `-auth` instead of `-ac`; it refuses to start without `xauth`. Clients get `XAUTHORITY` from the session, `ula-worker.service`, `ulad`'s helper environment, and `ula-launch`.
- Sets visible cursor (`xsetroot -cursor_name left_ptr -solid "#111827"`), launches `tmux -S /run/ula/x11/tmux.sock` (or `/run/ula/tmux.sock`) + `i3 -c /etc/ula/i3.conf` with bottom `i3bar` HUD, optionally attaches `xterm` and the interactive `tkinter` control panel (`ula-x11-panel.py` when `ULA_LAUNCH_DEMO_TERM=1`, publishing live coordinates `#1..#5` to `ula-see-cache.json` and events to `panel-events.log`), and starts `x11vnc` cleanly via `env -u WAYLAND_DISPLAY -u XDG_SESSION_TYPE -u XAUTHORITY x11vnc -display <display> -auth <run-dir>/xauth -localhost -noxdamage -noshm -rfbport <ULA_VNC_PORT|--vnc-port|5900> -forever -shared -passwdfile <run-dir>/vnc.passwd` (backgrounded by the shell with `</dev/null`, PID recorded in `x11vnc.pid`, verified via TCP connect readiness check, and surfaced with diagnostic tail on failure). x11vnc requires a password: a random 8-character password (the VNC protocol limit) is written per boot to `<run-dir>/vnc.passwd` (`0600` `ula`, ACL `g:ula-operator:r`) and passed with `-passwdfile` (never on the command line); operators read it with `cat /run/ula/x11/vnc.passwd`.
