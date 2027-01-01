# UserLevelAssistant (`ula`) — Dual-Audience Overview, Visual Architecture & User Stories

> **Related Documents**
> - **Full Technical Specs**: [ARCHITECTURE.md](../ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](../PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](../PROMPT_AND_CONTEXT.md)
> - **Detailed Engineering UML**: [architecture_uml.drawio](../uml/architecture_uml.drawio)

---

## Part 1: For Everyone — *"Give the AI Its Own Desk, Not Your Chair"*

Modern AI coding and system assistants usually work in one of two frustrating ways: either they act like a chatbot that forces you to copy-paste 40 terminal commands yourself, or they run directly inside *your* desktop session—hijacking your mouse, popping up password prompts, risking your private files, and locking you into one paid AI subscription.

**UserLevelAssistant (`ula`) takes a radically simpler, safer approach: it creates a separate user account on your computer just for the AI.**

### Four Everyday Analogies That Explain Everything

1. **A Separate Bedroom (Dedicated OS User + Virtual Screen)**
   - Just like two people sharing one house can have separate user accounts on the same computer, `ula` gets its own account and its own **invisible virtual monitor** (`:99`).
   - It can open terminals, click buttons in settings apps, install drivers, and reboot services **asynchronously in the background** while you keep using your own mouse, keyboard, and screen uninterrupted.
   - Want to peek at what it's doing? Open **VLC Media Player** (or the built-in Web Dashboard) and tune in like a live TV channel. When nobody is watching, video streaming turns completely off so it uses **0% extra CPU** on older hardware.

2. **Sealed Envelopes (Blind Secret Vault — Zero Password Leakage)**
   - You never give `ula` your Wi-Fi password, your personal SSH keys, your browser passwords, or your private certificates.
   - Instead, you place any password a setup needs into a locked safe (`secrets.vault`) and give the AI only the **label on the outside of the envelope** (like `{{ULA_SECRET:wifi_psk}}`). The AI writes the configuration template using the label, and a tiny trusted lock-keeper on your computer slips the real password into the config file at the last millisecond—so the password **never** touches the AI, the logs, or the internet.

3. **Bring Your Own Brain (Model- & Subscription-Agnostic)**
   - Run a completely free local AI on another PC in your home, plug in an existing monthly AI subscription you already pay for, use free-tier APIs, or mix them together. If a monthly plan hits a 5-hour message cap overnight, `ula` simply pauses, remembers its exact place, and finishes automatically when your limit resets.

4. **A Reusable Recipe Card (`reproduce.sh` / `reproduce.ps1`)**
   - Every time `ula` solves a tricky driver or configuration problem, it records the clean, verified steps into an ordinary setup script. The next time you set up an identical computer, you don't even need the AI—just run the recipe card in seconds.

---

## Part 2: For Senior Engineers — Architectural & Security Highlights

`ula` is a static Go/Rust daemon + modular UNIX toolbelt governed by strict **OS-level privilege isolation**, **O(1) KV-cache prompt engineering**, and a cross-platform **Platform Abstraction Layer (PAL)** spanning Linux, FreeBSD/OpenBSD, macOS, and Windows:

| Architectural Pillar | How Senior Engineers Should Evaluate It |
| :--- | :--- |
| **1. Multi-UID & Cgroup Isolation** | Separates the control plane (`UID ulad`, `GID ula-net`) from AI workers (`UID ula`, `ula-worker.slice`) and human admins (`ula-operator` on `/run/ula/operator.sock`). Workers can never `ptrace` `ulad`, read `/proc/<ulad-pid>/mem`, or self-approve gated actions (`ula approve`). |
| **2. Zero-Root-First Ladder (`Tier A → B → C`)** | No monolithic root wrapper, no `sudo` rights for the AI user, and no raw `apt`/`pacman`/`dd` as root (Tier C runs only via the `ulad`-only root broker). Workers run unprivileged (**Tier A**: `rfkill` only—explicitly excluding `video`/`audio`/`render`/`input`/`uinput`/`systemd-journal`/`adm`/`disk`), step up to **single-purpose Tier B helpers across 6 domains** hardened at startup with `PR_SET_NO_NEW_PRIVS` + `Landlock LSM` + `seccomp-bpf` (`ula-dmesg`/`ula-crash-irq-diag`/`ula-proc-diag`, filtered `ula-journal`/`ula-svc`, `ula-pci-diag`/`ula-dmi-acpi`/`ula-usb-ctl`/`ula-power-thermal`/`ula-gpu-diag`, `ula-net-diag`/`ula-net-ctl`/`ula-sock-diag`/`ula-fw-diag`/`ula-bt-ctl`, `ula-smart-diag`/`ula-fs-diag`, and `seat-ula`-pinned `ula-uinput`/`ula-input-diag`/`ula-rt-test`/`ula-time-ctl`), and invoke **Tier C** (narrow root helpers, run only by `ula-tierc-broker` for `ulad`) only when `euid == 0` is mandatory. |
| **3. 5-Layer Zero-Secret-Exposure & DLP** | (1) Hard path/API denylist (`/etc/shadow`, human `$HOME`, private keys, `/proc/*/mem`, `/var/lib/ula-net/*`), (2) Blind `{{ULA_SECRET:<name>}}` substitution inside `ula-etc-patch` + `ula-cert-op` returning pubkey/fingerprint only, (3) Pre-Flight DLP Scrubber with in-memory Aho-Corasick vault matching seeded from the single `ulad`-owned vault, (4) `nftables`/`pf` `cgroupv2` worker egress drop (all doc fetches go over `AF_UNIX /run/ula/doc-proxy.sock`), and (5) sanitized `.gitignore` `/etc` git snapshots. |
| **4. Minimal `:99` Display + 4-Tier `ula-see` + Human-Kinematics Mouse** | `Xvfb 1280x720x16` + `i3` + `tmux` (~25–40 MB RAM) with on-demand FFmpeg (`-draw_mouse 1`, `0%` idle CPU) and `x11vnc`. The AI observes `:99` progressively via `ula-see` (`--tree` → `--widgets` AT-SPI2/UIA/AXAPI DOM → `--pane`/`--ocr` → `--som`/`--diff`) and drives pointers via `ula-gui` using **Cubic Bézier / WindMouse curved trajectories + Fitts's Law minimum-jerk velocity** across `XTEST` (`xdotool`) → `XWarpPointer` (`xwit`) → `seat-ula` `ula-uinput` (and native macOS/Windows PAL). |
| **5. Subscription-Agnostic `BrainBackend` + O(1) Prompts** | Supports `http_api`, `oauth_device`, `cli_bridge` (`--tools ""` isolated under `UID ulad`), and `local_lan` (`strict_local_llm = true`), with rolling-window pause/resume. `ulad` compiles `/var/lib/ula/context/*.kv` deterministically (zero discovery turns), JIT-loads GUI tool schemas only when a window opens, slices verbose logs (`ula-slice` / `ula-doc`), and compacts turns `1..N-2` into an O(1) Action Ledger (~800–1,200 tokens/turn, 75–90% KV-cache prefix hit rate). |
| **6. Cross-Platform PAL & Reproducibility** | Same daemon & task flow across Linux, BSD (`ula-tierc-broker` under `rc.d`; `doas` only for pinned read-only Tier B commands), macOS (hidden user + XQuartz/`Xvfb :99` + `i3wm`, optional Aqua fallback), and Windows (`ulad-svc` 8-verb Named Pipe + Child RDP / `CreateDesktopW` / `IddCx` / WSL2), compiling verified actions into idempotent `reproduce.sh` or `reproduce.ps1`. |

---

## Part 3: Visual Diagrams & Real-World User Stories

### Simple UML 2.5 Diagrams (`plans/UML/`)
Open any `.drawio` file in [draw.io / diagrams.net](https://app.diagrams.net/) or the VS Code Draw.io extension:
1. **[01_high_level_overview.drawio](UML/01_high_level_overview.drawio)** — *"The 5-Box Big Picture"*: Component & Deployment view linking Operator, Any AI Brain, Control Plane (`ulad`), AI Co-Worker (`ula` + `:99`), and Audited System Gate (Tier C).
2. **[02_use_case_diagram.drawio](UML/02_use_case_diagram.drawio)** — *UML 2.5 Use Case Diagram*: Shows every operator workflow (`ula ask`, live VLC screen, blind secrets, `reproduce.sh`, hardware/driver repair, `:99` GUI interaction) and their mandatory `«include»`/`«extend»` safety guarantees.
3. **[03_task_lifecycle_sequence.drawio](UML/03_task_lifecycle_sequence.drawio)** — *UML 2.5 Task Lifecycle Sequence*: Step-by-step chronological handoff across Operator → `ulad` → `BrainBackend` → AI Worker (`:99`) → Tier C Vault & Replay.
*(For the full low-level deployment/interface diagram with sockets, UIDs, and cgroup boundaries, see [uml/architecture_uml.drawio](../uml/architecture_uml.drawio).)*

### 4 Dual-Audience User Stories (`plans/user_stories/`)
Each story pairs a plain-English narrative with a step-by-step senior-engineer technical trace:
1. **[01_legacy_hardware_wifi_rescue.md](user_stories/01_legacy_hardware_wifi_rescue.md)** — *Reviving Wi-Fi on an Older DDR3 PC with Kali Kernel 7+ and an Intel AX200 PCIe Card*.
2. **[02_dependency_hell_audio_video_workstation.md](user_stories/02_dependency_hell_audio_video_workstation.md)** — *Solving Dependency Hell & Configuring GUI/TUI Audio Mixers on `:99` While You Watch in VLC*.
3. **[03_zero_leakage_home_server_hardening.md](user_stories/03_zero_leakage_home_server_hardening.md)** — *Setting Up WireGuard VPN, HTTPS Certificates & a Database via a Cloud AI Without Ever Exposing a Secret*.
4. **[04_fleet_cloning_and_subscription_survival.md](user_stories/04_fleet_cloning_and_subscription_survival.md)** — *Overnight Setup Under a Capped AI Subscription & 1-Click Offline Replay Across 20 Machines*.

### Per-Binary & Subsystem Specifications (`plans/specs/`)
Implementation-ready engineering specifications for all executables plus OS policies and deployment targets:
- **[specs/README.md](specs/README.md)** — Master specification index & universal kernel/DLP/exit-code contract
- **[specs/00_core/](specs/00_core)** — Core daemon (`ulad`), Isolated Worker (`ula-worker`), Operator CLI (`ula`), and Windows/macOS elevated broker (`ulad-svc`)
- **[specs/01_tier_a/](specs/01_tier_a)** — Unprivileged Tier A tools (`ula-see`, `ula-gui`, `ula-launch`, `ula-doc`, `ula-slice`, `ula-hw-probe`, `ula-fs`, `ula-pkg-verify`, `ula-sec-audit`, `ula-stress`, `ula-aur`)
- **[specs/02_tier_b/](specs/02_tier_b)** — Landlock/`seccomp`-hardened zero-root Tier B helpers across 6 domains (the domain tables also list Tier C `ula-kmod` and `ula-mount-ctl`)
- **[specs/03_tier_c/](specs/03_tier_c)** — Narrow `UID 0` Tier C helpers (`ula-etc-snapshot`, `ula-etc-patch`, `ula-pkg-install`, `ula-pkg-local`, `ula-fw-install`, `ula-cert-op`, `ula-fsck`, `ula-kmod`, `ula-mount-ctl`, `ula-recover`)
- **[specs/04_system_and_deploy/](specs/04_system_and_deploy)** — OS configurations/policies (Tier C root broker, Polkit, `udev`, `nftables`, `systemd`, `:99` startup) and deployment targets (`install.sh`, ISOs, Docker)

### Phase 1 Vertical-Slice POC Implementation Plan
- **[plans/POC_PLAN.md](POC_PLAN.md)** — Locked-in tech stack (`Go` daemon/CLI + tiny static `C` Landlock/`seccomp` helpers), 24-executable vertical-slice scope (3 Go core + 2 X11 scripts + 19 C helpers), `demo` + `http_api`/`local_lan` `BrainBackend`, disposable Docker sandbox + `install.sh` + `watch-poc.sh`, repository directory tree, and 4-milestone execution & verification sequence.

### Phase 2 Linux + BSD MVP Implementation Plan
- **[plans/CROSS_PLATFORM_PLAN.md](CROSS_PLATFORM_PLAN.md)** — BSD, macOS and Windows plans derived from the hardened Linux design: invariants, per-platform mechanisms and gaps, contradictions in older platform rows, Linux groundwork, readiness gates.
- **[plans/MVP_PLAN.md](MVP_PLAN.md)** — Production hardening roadmap: persistent task recovery, quota pause/resume, Web UI auth & approval/rollback, RFC 8628 `oauth_device`, all Tier A/B/C helpers, FreeBSD/OpenBSD PAL (`doas`/`pf`/`rc.d`), `ula doctor`, `.pkg.tar.zst`/`.deb` packaging, and `archiso`/`debian-live` ISO profiles across 5 milestones.

### Presentation & 5-Minute Live Demo (`plans/presentation/`)
- **[presentation/README.md](presentation/README.md)** — Open Linux presentation & demo quickstart ([`slides.html`](presentation/slides.html) offline 10-min deck with dual-screen Presenter Console `P`, [`slides.md`](presentation/slides.md) Markdown companion, [`SPEAKER_NOTES.md`](presentation/SPEAKER_NOTES.md) cheat sheet, [`diagrams/`](presentation/diagrams) 5 standalone SVG diagrams, [`DEMO_GUIDE.md`](presentation/DEMO_GUIDE.md) 5-min runbook, and [`run-demo.sh`](presentation/run-demo.sh) interactive driver).

### Web Dashboard UX/UI Methodology & Figma Design Plan
- **[UX_UI_GUIDE_HU.md](UX_UI_GUIDE_HU.md)** — Complete Hungarian UX/UI handbook compiled from all 66 non-quiz pages of `https://pte-mik.github.io/info/ux-ui-hu/` (Chapters 1–10, FigJam/Figma labs, homework milestones, and ULA Web Dashboard mapping).
- **Hungarian Course-Compliant FigJam & Figma Deliverables** (research data marked „ILLUSZTRÁCIÓ – nem valós adat” is illustrative example data):
  - **[FigJam Board (`Ztm6iIYTAKTuE2SPQOEb7h`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h)** — Chapters 1, 2, 4, 5: Problem framing & assumption map, Research plan, R1–R3 Affinity Map + Insights, Persona & User Journey Map, Project Brief & Stakeholders, HMWs + 2×2 Priority Matrix, Content Inventory + Card Sorting, Sitemap & User Flow with 4 exception paths.
  - **[Figma Design 1 (`OqHt6CWsPgd2M8RQSxqZyF`)](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF)** — Chapters 3, 6, 8, 9: Annotated Usability & WCAG Audit (`01 Audit`), Monochrome Auto-Layout & Responsive Wireframes (`02 Wireframe`, `02 Jegyzetek`), Variable Collections (Dark/Light), 9 Text Styles, Mini UI Guideline (`03 Mini UI-irányelv`) and 8 `COMPONENT_SET` variant sets with instance-built screens (`03 Design system`).
  - **[Figma Design 2 (`EhIHDJ70C06bBVCRrqBB4L`)](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L)** — Chapters 7–10: Interactive Prototype (`07 Prototípus`, `07 Jegyzetek`), Usability Test (`08 Teszt`), Decision Log & Handoff (`09 Döntésnapló`, `09 Handoff`) and `1920×1080` Presentation slides with speaker notes (`10 Prezentáció`).
  - **[English Hi-Fi Overview (`PRf78GJhIwgozixTkwxAyI`)](https://www.figma.com/design/PRf78GJhIwgozixTkwxAyI)** — English overview board of the shipped UAC-themed dashboard: 12 dark routes, light theme, login gate, forced colours and 390 px mobile.
