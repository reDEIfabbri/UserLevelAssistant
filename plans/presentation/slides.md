---
title: "UserLevelAssistant (ula): Give the AI Its Own Desk, Not Your Chair"
subtitle: "OS-Isolated, Zero-Root-First, Model-Agnostic System Agent"
author: "UserLevelAssistant Project"
theme: "default"
paginate: true
---

<!-- Timing: 0:00 - 0:40 | Slide 1 / 10 -->
# UserLevelAssistant (`ula` / `ulad`)
### *"Give the AI Its Own Desk, Not Your Chair."*

- **OS-Isolated, Zero-Root-First, Model-Agnostic** system engineering agent
- **`<15 MB`** idle daemon RAM • **`0% CPU`** idle video stream
- **5 Layers** secret & DLP defense • **10 + 5 min** talk & live demo

<!--
Speaker Notes (0:00 - 0:40):
Key message: Treat an AI sysadmin like a junior teammate—give it its own OS user account and virtual desk, not your own keyboard and root shell.
- Hook (10s): Today's system assistants either make you copy-paste 30 commands or run inside your own desktop with broad root access.
- What ULA is (20s): A static Go daemon plus 19 compiled C helpers running as its own isolated user (`ula`) on its own virtual monitor (`:99`).
- Footprint: Under 15 MB idle RAM and 0% video CPU when nobody is watching.
Point to: The 4 metric boxes (`<15 MB`, `0% CPU`, `5 Layers`, `10 + 5 min`).
Transition: "To see why we built it this way, let's look at the four failure modes it solves."
-->

---

<!-- Timing: 0:40 - 1:40 | Slide 2 / 10 -->
# Why Today's AI Assistants Struggle with OS Admin

1. **Desktop Hijacking**: Fights over your physical mouse on `:0` / Wayland.
2. **Broad Root Blast Radius**: Unrestricted `sudo` & shell can wipe packages or firewalls.
3. **Credential Leakage**: Reads `/etc/shadow`, `~/.ssh`, or Wi-Fi keys directly.
4. **Quota & Token Bloat**: Dumps 2,000-line logs and stalls on `HTTP 429` caps.

<!--
Speaker Notes (0:40 - 1:40):
Key message: Real OS administration fails when an agent shares your desktop, holds raw root, sees plaintext secrets, and wastes tokens.
- Desktop Hijacking: Clicking buttons on your live `:0`/Wayland session blocks your real work.
- Blast Radius: Giving an LLM raw `sudo`, `apt`, or `bash` means one hallucination or prompt injection can break the host.
- Secret Leakage: Once `~/.ssh` or a Wi-Fi PSK hits stdout, it lands in cloud LLM payloads and log files.
- Token Bloat: Re-running `lscpu` and pasting raw `dmesg` logs burns free/rolling quotas fast.
Point to: Cards 1 -> 4 clockwise (~12 seconds per card).
Transition: "ULA fixes all four by separating who decides, who executes, and who approves."
-->

---

<!-- Timing: 1:40 - 2:50 | Slide 3 / 10 -->
# Split Control Plane, Isolated Worker & Human Gate

![Multi-UID Architecture](diagrams/01_architecture.svg)

- **`UID ulad` Control Plane**: Owns LLM router, DLP & vault
- **`UID ula` Worker**: Zero outbound net, no `ptrace`
- **`SO_PEERCRED` Gate**: AI can never self-approve

<!--
Speaker Notes (1:40 - 2:50):
Key message: ULA splits trust across three OS identities enforced by the Linux kernel, not prompt instructions.
- Human Operator (`ula-operator`): Connects over `operator.sock` using kernel `SO_PEERCRED` checks; AI can never open it or self-approve.
- `ulad` (`UID ulad`, `GID ula-net`): Sole owner of LLM calls, DLP scrubbing, and video streaming.
- `ula-worker` (`UID ula`): Runs inside `ula-worker.slice` with zero outbound TCP/UDP and cannot `ptrace` `ulad`.
Point to: The red dashed UID isolation line between `ulad` and `ula-worker`.
Transition: "Now, how does that isolated worker inspect hardware or fix packages without root?"
-->

---

<!-- Timing: 2:50 - 4:05 | Slide 4 / 10 -->
# Zero-Root-First: 3-Tier Modular Helper Ladder

![3-Tier Privilege Ladder](diagrams/02_privilege_ladder.svg)

> Every C11 helper in `/usr/local/libexec/ula/` self-confines with `PR_SET_NO_NEW_PRIVS`, Landlock & `seccomp-BPF`.

<!--
Speaker Notes (2:50 - 4:05):
Key message: Classic UNIX modularity—instead of one big root wrapper, every action takes the lowest privilege tier possible.
- Tier A (Default): Safe groups (`video`, `audio`, `rfkill`) + `ula-hw-probe`; explicitly bans `input`, `disk`, `systemd-journal`.
- Tier B (Zero UID 0): Single-purpose C11 binaries with one `setcap` or `setgid`, self-confined at startup via Landlock + seccomp-BPF.
- Tier C (Narrow Root): Only 6 discrete helpers, run by a `ulad`-only root broker; no `sudo` for the AI, zero raw `apt`, `pacman`, or `dd`.
Point to: `No raw apt / pacman / dd` and the Landlock+seccomp banner.
Transition: "Even with tight privileges, what stops secrets from leaking into prompts or logs?"
-->

---

<!-- Timing: 4:05 - 5:15 | Slide 5 / 10 -->
# 5-Layer Zero-Secret-Exposure ("Sealed Envelopes")

![Blind Secret Injection and DLP Shield](diagrams/03_secret_shield.svg)

- **Aho-Corasick DLP**: Scrubs prompts, logs & Web UI
- **`nftables` Drop**: Docs via `AF_UNIX` proxy only
- **Sanitized Replay**: Placeholders only in logs & scripts

<!--
Speaker Notes (4:05 - 5:15):
Key message: Give the AI the label on the sealed envelope, never the password inside—even when using a cloud LLM.
- Layer 1-2: AI sees only `{{ULA_SECRET:wifi_psk}}`; `ula-etc-patch` injects plaintext strictly in root RAM into a `0600` file.
- Layer 3: `ulad`'s Aho-Corasick DLP matcher + PEM/token regexes scrub accidents before prompts, logs, or Web UI.
- Layer 4-5: `nftables` drops worker egress (docs via `AF_UNIX` proxy only), and git snapshots (root-only) exclude key files.
Point to: Split path (Label Only going up vs. Root RAM going straight to `wpa_supplicant.conf`).
Transition: "Next, let's see how the AI interacts with terminals and GUIs without touching your screen."
-->

---

<!-- Timing: 5:15 - 6:20 | Slide 6 / 10 -->
# Isolated `:99` Screen, Zero-Idle Stream & Curved Pointer

![Isolated X11 :99 Virtual Screen and Curved Mouse](diagrams/04_virtual_desktop_loop.svg)

- **~30 MB RAM**: `Xvfb :99` + `i3wm` + `tmux`
- **4-Tier `ula-see`**: Tree → Widgets → OCR → SoM
- **Human Kinematics**: Bézier + Fitts + `seat-ula`

<!--
Speaker Notes (5:15 - 6:20):
Key message: Your physical desktop stays 100% yours while the AI works inside a ~30 MB virtual X11 display that you can peek into anytime.
- Minimal Stack: `Xvfb :99` + `i3wm` + `tmux`; helpers hard-block `:0`.
- Text-Only LLMs Supported: `ula-see` reads trees & numbered widgets (`#1 Apply`), masking password fields to `[MASKED_FIELD]`.
- Curved Pointer & Streaming: Cubic Bézier + Fitts's Law + minimum-jerk velocity; FFmpeg runs only when a viewer connects (0% idle CPU).
Point to: Untouched `:0` box, green curved pointer arc to `#1 Apply`, and `0% Idle CPU`.
Transition: "What LLM powers those decisions, and how do we keep token cost flat?"
-->

---

<!-- Timing: 6:20 - 7:25 | Slide 7 / 10 -->
# Any Brain + O(1) KV-Cache Prompts

### 4 Brain Transports
- `http_api` — Gemini, OpenAI, OpenRouter
- `oauth_device` — Headless RFC 8628
- `cli_bridge` — `agy` / `claude` / `codex`
- `local_lan` — Ollama / `llama-server`
- **Auto-Sleep** on `HTTP 429` reset

### Static-to-Dynamic Prefix (`75–90%` Cache Hit • `~1k` tok/turn)
1. **Static Core** (`~260` tok)
2. **FactSheet** — 0 discovery turns (`~180` tok)
3. **JIT Tools** — Event-filtered (`~150` tok)
4. **1-Line Action Ledger** (`~20` tok/step)
5. **2-Turn Window** + `ula-slice` (`~350` tok)

<!--
Speaker Notes (6:20 - 7:25):
Key message: Plug in any cloud key, consumer subscription, or local LAN model—and keep every turn around 1,000 tokens.
- BrainBackend: API keys, headless RFC 8628 OAuth, CLI subscriptions under `UID ulad`, or offline LAN Ollama; auto-sleeps on 429 caps.
- KV-Cache Prompt: Static prefix (Blocks 1-3) + pre-computed FactSheet saves 3-5 discovery turns (75-90% cache hit rate).
- Bounded Tail: Older steps compact to 1-line ledger entries; >30-line outputs slice deterministically.
Point to: Green static prefix bars vs. amber dynamic tail.
Transition: "Now let's trace what happens from task start to rollback and fleet replay."
-->

---

<!-- Timing: 7:25 - 8:20 | Slide 8 / 10 -->
# Task Lifecycle, Atomic Rollback & Fleet Replay

![Task Lifecycle, Rollback, and Replay Pipeline](diagrams/05_lifecycle_replay.svg)

- **Crash-Safe Store**: Survives daemon restarts
- **1-Command Rollback**: Restores pre-task `/etc`
- **Zero-AI Replay**: Idempotent `reproduce.sh`

<!--
Speaker Notes (7:25 - 8:20):
Key message: Every state change is persisted, snapshot-backed, human-gated when needed, and compiled into a zero-AI script.
- Steps 1-2: Atomic `state.json` persistence + pre-task sanitized `/etc` git snapshot.
- Steps 3-4: Tier C mutations pause at `ula approve`, then log DLP-scrubbed output + Asciinema `terminal.cast`.
- Step 5 + Rollback: `ula rollback <task-id>` reverts `/etc` cleanly; `reproduce.sh` clones the fix with zero AI.
Point to: Steps 1 -> 5 left-to-right, then the red `ula rollback` return arc.
Transition: "Here is what is already built and verified today versus what comes next."
-->

---

<!-- Timing: 8:20 - 9:15 | Slide 9 / 10 -->
# Verified Today vs. Roadmap

### Built Today (POC + MVP M1)
- **4 Go Binaries**: `ulad`, `ula-worker`, `ula-tierc-broker`, `ula`
- **19 C11 Helpers**: Landlock + `seccomp-BPF`
- **MVP M1**: Web auth, approval gate, `rollback`, `SIGHUP` DLP, quota sleep
- **Docker `:99` Sandbox** + automated tests

### Next (MVP M2–M5 & Phase 3)
- **M2–M3**: +3 Tier C & +14 Tier B helpers
- **M4**: FreeBSD / OpenBSD (`doas`, `pf`, Capsicum)
- **M5**: `ula doctor`, `.pkg.tar.zst`/`.deb`, live ISOs
- **Phase 3**: macOS & Windows PAL backends

<!--
Speaker Notes (8:20 - 9:15):
Key message: The core architecture, security boundaries, and control plane are already working and tested—not just a slide deck.
- Today: Phase 1 POC + MVP Milestone 1 complete (4 Go binaries, 19 Landlock/seccomp C helpers, Web auth, approval gate, rollback, SIGHUP DLP, Docker `:99`).
- Next: M2-M5 add remaining 17 helpers, FreeBSD/OpenBSD PAL, `ula doctor`, native packages, and rescue ISOs; Phase 3 adds macOS & Windows PALs.
Point to: Left column first, briefly scan Right column.
Transition: "Let's prove all of this live in five minutes."
-->

---

<!-- Timing: 9:15 - 10:00 | Slide 10 / 10 -->
# 5-Minute Live Demo (4 Beats)

1. **Beat 1 (1:00) — Kernel Security Boundaries**: `/etc/shadow`, `ulad.service` & `dmesg --clear` denied; `ula-hw-probe` passes.
2. **Beat 2 (1:30) — Rescue & `:99` Curved GUI**: `ula ask --wait "full workstation rescue tour"` + mouse trace.
3. **Beat 3 (1:15) — Blind Secret & Rollback**: Vault `wifi_psk` → `0600` patch → 0 log leaks → `ula rollback`.
4. **Beat 4 (1:15) — Approval Gate & Export**: `awaiting_approval` → `ula approve` → `ula export` + `reproduce.sh`.

```bash
./plans/presentation/run-demo.sh --local   # or --docker for live :99 + VLC
```

<!--
Speaker Notes (9:15 - 10:00):
Key message: Four quick, concrete proofs in five minutes—no hand-waving.
- Beat 1: Kernel denials (`ula-fs`, `ula-svc`, `ula-dmesg`) vs. `ula-hw-probe`.
- Beat 2: 8-step rescue tour + curved `:99` pointer kinematics.
- Beat 3: Blind `wifi_psk` injection + zero DLP leaks + `ula rollback`.
- Beat 4: Tier C `awaiting_approval` -> `ula approve` -> `ula export` + `reproduce.sh`.
Action: Switch to terminal and run `./plans/presentation/run-demo.sh --local` (or `--docker`).
-->
