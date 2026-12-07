# UserLevelAssistant (`ula`) — Phase 1 Vertical-Slice POC Implementation Plan

> **Related Documents**
> - **Architecture & Privilege Specs**: [ARCHITECTURE.md](../ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](../PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](../PROMPT_AND_CONTEXT.md)
> - **Per-Binary Spec Suite**: [plans/specs/README.md](specs/README.md)
> - **Last Updated**: `2026-11-23`

---

## 1. Locked-In POC Technical Decisions

### A. Language & Binary Architecture
- **Go (`cmd/ulad`, `cmd/ula`, `internal/...`)**:
  - Compiles to static Go binaries (`CGO_ENABLED=0`) for the control plane daemon (`ulad`) and operator CLI (`ula`).
  - Embeds the single-binary Web Dashboard (`127.0.0.1:8420`, including `POST /api/gui` direct `:99` actions and provider submenus), independent reference-counted on-demand FFmpeg streamers (`/stream.ts` `mpegts`/`mpeg1video` + `/stream.mjpeg` `mpjpeg` at `25` fps with `-draw_mouse 1`), Layer 3 Aho-Corasick DLP Scrubber, deterministic KV-cache prompt assembler (`hw_static.kv`, `os_state.kv`, `fs_map.kv` generated on startup via non-AI `ula-fs map --kv`, `prefs_and_quirks.kv`), `BrainBackend` router, and `reproduce.sh` compiler.
- **Tiny Static C Helpers (`helpers/common/ula_sandbox.h` + `helpers/tier_{a,b,c}/`)**:
  - ~30 KB compiled C binaries (`gcc -std=gnu11 -O2 -Wall -Wextra -Werror`, linked with `-lm -ldl`) sharing a common sandbox header/library (`ula_sandbox.h` / `ula_sandbox.c`).
  - Every helper invokes `prctl(PR_SET_NO_NEW_PRIVS, 1)`, drops ambient/bounding capabilities down to its single required bit, negotiates **Landlock LSM** ABI v1–v3 rules (with `#ifndef` fallbacks for `LANDLOCK_ACCESS_FS_REFER`, `TRUNCATE`, `IOCTL_DEV` on Linux 6.1/Debian 12 headers), and installs a **`seccomp-bpf`** (`BPF_PROG`) syscall filter before parsing CLI arguments. `ula-see` and `ula-gui` load `libX11.so.6` and `libXtst.so.6` via `dlopen()` prior to lockdown so X11 inspection and pointer curves run in-process without `execve`.

### B. POC Vertical-Slice Binary Scope (24 Executables + Interactive `:99` Panel)
| Layer | Binaries Included in Phase 1 POC | Reference Specs |
| :--- | :--- | :--- |
| **Core (3)** | `ulad`, `ula-worker`, `ula` | [00_core](specs/00_core) |
| **Display `:99` Launcher & Panel (2)** | `ula-x11-session` (`Xvfb` `:99` or `127.0.0.1:99` loopback fallback via `/run/ula/x11/display` + `i3wm` w/ `dmenu_run` & `kitty`/`xterm` bindings + `i3bar` HUD + `tmux` + `xsetroot` + `x11vnc`) & `ula-x11-panel.py` (`tkinter` 5-widget control panel `#1..#5` + live pointer-kinematics trail canvas) | [os_configs_and_policies.md](specs/04_system_and_deploy/os_configs_and_policies.md) |
| **Tier A (7)** | `ula-see` (`--tree` via `XQueryTree`, `--widgets`, `--pane`, `--ocr`, `--som`, `--diff`), `ula-gui` (`dlopen` `XTest`/`XWarpPointer` `60–120 Hz` Cubic Bézier / WindMouse curved path + Fitts's Law duration + Minimum-Jerk velocity + `Mod+d`/`Mod+Return` key chords → `ula-uinput`), `ula-launch` (`:99`-isolated app catalog/launcher blocking shells/SUID/interpreters), `ula-doc`, `ula-slice` (regex `--grep`), `ula-hw-probe`, `ula-fs` (`map`/`ls -R`/`find`/`stat`/`read` + workspace `mkdir`/`write`/`cp`/`mv`/`rm`/`symlink`/`hardlink`) | [01_tier_a](specs/01_tier_a) |
| **Tier B Core Subset (9)** | `ula-dmesg` (`cap_syslog=ep`), `ula-pci-diag` (`cap_sys_rawio=ep`), `ula-net-diag` (`cap_net_raw=ep,cap_net_bind_service=ep`), `ula-net-ctl` (`cap_net_admin=ep`), `ula-sock-diag` (`cap_sys_ptrace=ep,cap_dac_read_search=ep` + Landlock `/proc`), `ula-fw-diag` (`cap_net_admin=ep` read-only `nft`/`iptables`/conntrack), `ula-journal` (`2750 root:systemd-journal` + ACL `u:ula:rx`), `ula-svc` (`list` + System D-Bus / deny-by-default Polkit unit allowlist), `ula-uinput` (`2750 root:ula-uinput` + ACL `u:ula:rx`, `ffff:0099` `ID_SEAT=seat-ula`, supports `curve-move`) | [02_tier_b](specs/02_tier_b) |
| **Tier C Core Subset (3)** | `ula-etc-snapshot` (`/var/lib/ula/config-history.git`), `ula-etc-patch` (blind in-memory `{{ULA_SECRET:<name>}}` substitution from `/var/lib/ula/secrets.vault`), `ula-pkg-install` (mandatory `apt-get -s` / `pacman -Sp` dry-run cascade-removal check) | [03_tier_c](specs/03_tier_c) |

*(Remaining 14 Tier B hardware/storage/RT helpers and 3 Tier C helpers `ula-pkg-local`, `ula-fw-install`, `ula-cert-op` plug into the exact same `ula_sandbox.h` framework in Phase 2.)*

### C. `BrainBackend` Transports & Provider Submenus in POC v0.1
1. **Built-in Deterministic `demo` Brain**: Runs end-to-end self-test and visual demo flows offline with zero API keys (workstation rescue, curved `:99` GUI clicks on `ula-x11-panel.py`, network/socket audit, blind secret injection, Tier C package approval, ArchWiki lookup, and `reproduce.sh` export).
2. **Provider-Specific `http_api` & `local_lan` OpenAI-Compatible Transports**: Dedicated Web UI submenus for **Gemini** (`gemini_api_key`, `/v1beta/openai`), **OpenAI** (`openai_api_key`, `/v1`), **OpenRouter** (`openrouter_api_key`, `/api/v1`), and **Local LAN** (`Ollama` / `llama.cpp`, `strict_local_llm` enforced), using `ResolveChatCompletionsURL` endpoint normalization, isolated vault keys (`provider_keys` status), `ProviderModelBuckets` multi-model 429 quota rotation + cross-provider Vault failover (without silently falling back to `demo`), and dual-format `ParseDecision` (`{"t","cmd","done"}`, verbose `{"thought","tool","args"}`, and CLI JSON envelopes).
3. **Subscription-Agnostic `cli_bridge` Transport**: Invokes flat-rate subscription CLIs (**Google AI Pro** via Antigravity CLI `agy --sandbox -p` OAuth `~/.gemini/antigravity-cli`, **Claude Pro/Max** `claude`, **ChatGPT Plus/Pro** `codex`, legacy workspace `gemini`) and local **`ollama`** strictly inside `ulad` with Web UI presets (`#cliPreset`), `NormalizeCLIBridgeArgs` headless flags (`{{PROMPT}}` arg injection + separate `stdout`/`stderr` capture for `agy`), `filterCLIBridgeEnv` (stripping `GEMINI_API_KEY`/`GOOGLE_API_KEY` so consumer OAuth takes precedence), DLP scrubbing, quota classification (`ErrQuotaExceeded`), and automatic failover to Vault API keys.

### D. Safe Sandbox, Host Networking & Auto-Rebuild Workflow
- **`Dockerfile` + `docker-compose.yml` + `install.sh` + `watch-poc.sh`**: Runs the multi-UID (`ulad`, `ula`, `root`) + `:99` (`Xvfb` + `i3wm` + `tmux` + `ula-x11-panel.py` + `x11vnc`) stack inside a Debian Bookworm container with `network_mode: host` and `shm_size: "256m"` (ensuring host firewalls do not block `127.0.0.1:8420` Web UI/VLC streams or `:5900` VNC). Includes `.dockerignore`, Docker Compose `develop.watch` (`make docker-watch`), and `scripts/watch-poc.sh` (`make sync`, `make watch`, `make watch-test`) for automatic fingerprint-based rebuilds, tests, and container hot-syncing.

---

## 2. POC Repository Directory Tree

```text
UserLevelAssistant/
├── .dockerignore
├── go.mod
├── Makefile                            # build-helpers, build-go, test-poc, sync, watch, watch-test, docker-up, docker-watch
├── cmd/
│   ├── ulad/main.go                    # Control plane daemon entrypoint, SO_PEERCRED sockets & worker RPC queue
│   ├── ula-worker/main.go              # Isolated UID ula helper executor, Tier C sudo bridge & X11 session owner
│   └── ula/main.go                     # Operator CLI client & root vault/auth cmds
├── internal/
│   ├── brain/                          # BrainBackend, ProviderDefaults, ResolveChatCompletionsURL, ParseDecision, quota/failover
│   ├── context/                        # 3-tier hw_static.kv / os_state.kv / prefs_and_quirks.kv compiler & KV-cache prompt builder
│   ├── dlp/                            # In-memory Aho-Corasick matcher, PEM/JWT/hash scrubber
│   ├── ipc/                            # Split Unix sockets with kernel SO_PEERCRED auth (operator/worker/doc-proxy)
│   ├── replay/                         # audit.jsonl, session.log, terminal.cast, reproduce.sh emitter
│   ├── stream/                         # Dual-pipeline on-demand FFmpeg (-draw_mouse 1, 25fps, dynamic DisplayFiles) /stream.ts & /stream.mjpeg
│   └── webui/                          # Embedded single-binary HTML dashboard (:8420), provider submenus, POST /api/gui
├── helpers/
│   ├── common/
│   │   ├── ula_sandbox.h               # Shared NO_NEW_PRIVS, cap drop, Landlock ABI v1-v3 & seccomp-bpf macros + curve math
│   │   └── ula_sandbox.c
│   ├── tier_a/
│   │   ├── ula-see.c                   # Pre-seccomp dlopen XQueryTree + 4-tier :99 perception + 127.0.0.1:99 fallback
│   │   ├── ula-gui.c                   # Pre-seccomp dlopen XTest/XWarpPointer + Bézier/WindMouse/Fitts/Min-Jerk kinematics + Mod+d chords
│   │   ├── ula-launch.c                # :99-locked desktop app/terminal catalog & launcher (shell/SUID/interpreter denylist)
│   │   ├── ula-doc.c                   # AF_UNIX doc-proxy.sock TOC & slice reader
│   │   ├── ula-slice.c                 # Read-only step-N.log slicer (regex --grep)
│   │   ├── ula-hw-probe.c              # Unprivileged HW/ISA/kernel advisor
│   │   └── ula-fs.c                    # Layer 1 & workspace-confined fs ops (ls/stat/read/mkdir/write/cp/mv/rm/symlink/hardlink)
│   ├── tier_b/
│   │   ├── ula-dmesg.c
│   │   ├── ula-pci-diag.c
│   │   ├── ula-net-diag.c
│   │   ├── ula-net-ctl.c
│   │   ├── ula-sock-diag.c
│   │   ├── ula-fw-diag.c
│   │   ├── ula-journal.c
│   │   ├── ula-svc.c
│   │   └── ula-uinput.c
│   └── tier_c/
│       ├── ula-etc-snapshot.c
│       ├── ula-etc-patch.c
│       └── ula-pkg-install.c
├── configs/
│   ├── config.toml                     # Default /etc/ula/config.toml
│   ├── i3.conf                         # Minimal :99 i3wm + i3bar HUD layout
│   ├── 90-ula.sudoers                  # /etc/sudoers.d/90-ula
│   ├── 90-ula.rules.polkit             # /etc/polkit-1/rules.d/90-ula.rules
│   ├── 90-ula.rules.udev               # /etc/udev/rules.d/90-ula.rules
│   ├── 90-ula-egress.nft               # Layer 4 cgroupv2 egress drop
│   ├── ulad.service                    # systemd unit with BindPaths=-/tmp/.X11-unix & RuntimeDirectoryPreserve=yes
│   ├── ula-worker.service              # UID ula worker unit managing ula-x11-session (:99) & /run/ula/worker.sock polling
│   ├── ula-worker.slice                # Worker resource & egress cgroup slice
│   └── ula.tmpfiles                    # /etc/tmpfiles.d/ula.conf (/run/ula, /run/ula/x11, /var/lib/ula-net, workspace)
├── scripts/
│   ├── install.sh                      # Distro-detecting installer (Debian/Kali/Ubuntu & Arch)
│   ├── ula-x11-session                 # :99 Xvfb (with 127.0.0.1:99 fallback) + xsetroot + i3 + tmux + panel + x11vnc
│   ├── ula-x11-panel.py                # Interactive tkinter 5-widget panel & mouse-kinematics trail visualizer
│   └── watch-poc.sh                    # Change-detection rebuild, test-poc & docker compose sync daemon
├── deploy/docker/
│   ├── Dockerfile                      # Disposable Debian Bookworm POC container
│   └── docker-compose.yml              # network_mode: host, shm_size: 256m, develop.watch
└── tests/
    ├── milestone1_helpers_test.sh      # 90 helper build & Landlock/seccomp/ula-fs/kinematics/DLP tests
    ├── milestone2_daemon_test.sh       # 13 ulad/ula socket, fs_map, vault, replay & Web UI integration tests
    ├── security_boundary_test.sh       # 39 UID/socket/ptrace/Landlock/seccomp/ula-fs/DLP negative tests
    └── poc_e2e_test.sh                 # 12 curved mouse, blind secret, demo, HTTP 429 & VLC stream E2E tests
```

---

## 3. Four-Milestone POC Implementation & Verification Sequence *(Completed)*

### Milestone 1 — Sandbox Foundation & Compiled C Helpers
1. Initialized `Makefile` and `helpers/common/ula_sandbox.{h,c}` (`PR_SET_NO_NEW_PRIVS`, cap bounding-set drop, Landlock ABI v1–v3 ruleset builder with Linux 6.1 `#ifndef` guards, `seccomp-bpf` filter builder).
2. Implemented Tier A (`ula-see`, `ula-gui` via pre-`seccomp` `dlopen()` + Cubic Bézier / WindMouse + Fitts's Law + Minimum-Jerk mouse trajectory + `Mod+d` key chords, `ula-launch`, `ula-doc`, `ula-slice` w/ extended regex `--grep`, `ula-hw-probe`, `ula-fs`).
3. Implemented Core Tier B (`ula-dmesg`, `ula-pci-diag`, `ula-net-diag`, `ula-net-ctl`, `ula-sock-diag`, `ula-fw-diag`, `ula-journal`, `ula-svc` w/ `list`, `ula-uinput`) and Core Tier C (`ula-etc-snapshot`, `ula-etc-patch`, `ula-pkg-install`).
- **Verified**: All 19 C helpers compile cleanly with `-Wall -Wextra -Werror` and `milestone1_helpers_test.sh` passes (**90/90**).

### Milestone 2 — Go Control Plane (`ulad`), Isolated Worker (`ula-worker`) & Operator CLI (`ula`)
1. Initialized `go.mod`, split Unix socket servers (`operator.sock`, `worker.sock`, `doc-proxy.sock`) with kernel `SO_PEERCRED` UID/GID policy, `ula-worker` helper dispatch RPC, and `LoadCredential=` secret needle loader.
2. Implemented Layer 3 Aho-Corasick DLP Scrubber, 3-tier `/var/lib/ula/context/*.kv` compiler + non-AI startup `fs_map.kv`, worker fact/map sync, and KV-cache-aligned prompt assembler (`internal/context/prompt.go`).
3. Implemented `BrainBackend` (`demo`, `gemini`/`openai`/`openrouter`/`local_lan` provider presets + `ResolveChatCompletionsURL` + `ProviderModelBuckets` & cross-provider 429 failover, subscription-agnostic `cli_bridge` for Google AI Pro OAuth `agy --sandbox -p`/`claude`/`codex`/`ollama`/legacy `gemini` with `filterCLIBridgeEnv` & separated `stdout`/`stderr`), dual-pipeline FFmpeg (`-draw_mouse 1`, 25 fps, dynamic `DisplayFiles`) `/stream.ts` + `/stream.mjpeg` server, Web UI (`127.0.0.1:8420`) with auto-reconnecting live display + provider/CLI presets + `POST /api/gui`, `reproduce.sh` compiler, and `cmd/ula` CLI.
- **Verified**: `CGO_ENABLED=0 go test -v ./internal/...` and `milestone2_daemon_test.sh` (**13/13**) pass.

### Milestone 3 — System Policies, `install.sh`, `watch-poc.sh` & Disposable Docker Sandbox
1. Authored `configs/*` (`config.toml`, `i3.conf`, `90-ula` sudoers/polkit/udev/nftables, `ulad.service` with `BindPaths=-/tmp/.X11-unix`, `ula-worker.service`, `ula-worker.slice`, `ula.tmpfiles`), `scripts/ula-x11-session` (with stale-socket fallback to `127.0.0.1:99` and `/run/ula/x11/display`), `scripts/ula-x11-panel.py`, `scripts/watch-poc.sh`, and `scripts/install.sh`.
2. Configured `deploy/docker/Dockerfile` & `docker-compose.yml` (`network_mode: host`, `shm_size: "256m"`, `develop.watch`, `cap_add`).
- **Verified**: Container boots with `:99`/`127.0.0.1:99` Xvfb + i3 + tmux + `ula-x11-panel.py` + `ulad`; `security_boundary_test.sh` passes **39/39**.

### Milestone 4 — End-to-End Verification Suite (`make test-poc`)
- **Verified**: `poc_e2e_test.sh` passes **12/12** covering `install.sh --dry-run`/`--destdir`, `:99` Xvfb + i3 + tmux, on-demand `/stream.ts` (`ffmpeg` active only while streaming and 0 viewers cleanly afterward), full multi-step task, HTTP `429` retry + KV-prefix invariance, curved human-kinematics mouse arc, `0600` blind secret injection, sanitized logs/`reproduce.sh`, and `.tar.gz` bundle export.
