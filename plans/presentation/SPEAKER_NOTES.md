# UserLevelAssistant (`ula`) — Speaker Notes & Pacing Cheat Sheet

> **Two ways to use notes live:**
> - **Dual screen (recommended):** Open [`slides.html`](slides.html) in Firefox, press **`P`** to open the separate **Presenter Console** window on your laptop screen, then drag the slide window to the projector and press **`F`** (fullscreen).
> - **Single screen / quick check:** Press **`S`** or **`N`** inside [`slides.html`](slides.html) for the inline notes drawer, or keep this file open on a tablet/phone.

---

## Pacing Overview (15:00 Total)

| Section | Time | Cumulative | Focus |
| :--- | :--- | :--- | :--- |
| Slide 1: Title & Vision | `0:40` | `0:40` | Hook: separate OS user & desk |
| Slide 2: The Problem | `1:00` | `1:40` | 4 concrete failures of today's agents |
| Slide 3: Core Architecture | `1:10` | `2:50` | `ulad` vs `ula-worker` vs `SO_PEERCRED` |
| Slide 4: 3-Tier Privilege Ladder | `1:15` | `4:05` | Tier A → B (Landlock/seccomp) → C |
| Slide 5: 5-Layer Secret Defense | `1:10` | `5:15` | Sealed envelopes + DLP + `nftables` |
| Slide 6: Isolated `:99` & GUI | `1:05` | `6:20` | Untouched `:0`, `ula-see`, curved mouse |
| Slide 7: BrainBackend & Prompts | `1:05` | `7:25` | Any LLM + ~1k tok/turn KV-cache |
| Slide 8: Lifecycle & Replay | `0:55` | `8:20` | Snapshots, `rollback`, `reproduce.sh` |
| Slide 9: Status & Roadmap | `0:55` | `9:15` | What runs today vs. M2–M5 & Phase 3 |
| Slide 10: Demo Plan | `0:45` | `10:00` | Transition into 4-beat live terminal demo |
| **Live Demo (Beats 1–4)** | **`5:00`** | **`15:00`** | Kernel denials, `:99` rescue, secret/rollback, approve/export |

---

## Slide-by-Slide Notes

### Slide 1 (0:00–0:40) — Give the AI Its Own Desk, Not Your Chair
- **Key message:** Treat an AI sysadmin like a junior teammate—give it its own OS user account and virtual desk, not your own keyboard and root shell.
- **Talking points:**
  - Today's system assistants either make you copy-paste 30 commands or run inside your own desktop with broad root access.
  - ULA is a static Go daemon plus 19 compiled C helpers that runs as its own isolated user (`ula`) on its own virtual monitor (`:99`).
  - Under 15 MB idle RAM and 0% video CPU when nobody is watching—designed even for older hardware.
- **Point to:** The 4 metric boxes (`<15 MB`, `0% CPU`, `5 Layers`, `10 + 5 min`).
- **Transition:** *"To see why we built it this way, let's look at the four failure modes it solves."*

### Slide 2 (0:40–1:40) — Why Today's AI Assistants Struggle with OS Admin
- **Key message:** Real OS administration fails when an agent shares your desktop, holds raw root, sees plaintext secrets, and wastes tokens.
- **Talking points:**
  - **Desktop Hijacking:** Clicking buttons on your live `:0`/Wayland session blocks your real work.
  - **Blast Radius:** Giving an LLM raw `sudo`, `apt`, or `bash` means one hallucination or prompt injection can break the host.
  - **Secret Leakage:** Once `~/.ssh` or a Wi-Fi PSK hits stdout, it lands in cloud LLM payloads and log files.
  - **Token Bloat:** Re-running `lscpu` and pasting raw `dmesg` logs burns free/rolling quotas fast.
- **Point to:** Cards 1 → 4 clockwise (~12 seconds per card).
- **Transition:** *"ULA fixes all four by separating who decides, who executes, and who approves."*

### Slide 3 (1:40–2:50) — Split Control Plane, Isolated Worker & Human Gate
- **Key message:** ULA splits trust across three OS identities enforced by the Linux kernel, not prompt instructions.
- **Talking points:**
  - **Human Operator (`ula-operator`):** Connects over `operator.sock` using kernel `SO_PEERCRED` UID/GID checks—the AI can never open this socket or self-approve tasks.
  - **`ulad` (`UID ulad`, `GID ula-net`):** The only process allowed to talk to LLMs, scrub secrets via DLP, and stream video.
  - **`ula-worker` (`UID ula`):** Runs inside `ula-worker.slice` with zero outbound TCP/UDP and cannot `ptrace` `ulad` or read its memory.
- **Point to:** The red dashed **UID isolation line** between `ulad` and `ula-worker`.
- **Transition:** *"Now, how does that isolated worker inspect hardware or fix packages without root?"*

### Slide 4 (2:50–4:05) — Zero-Root-First: 3-Tier Modular Helper Ladder
- **Key message:** Classic UNIX modularity—instead of one big root wrapper, every action takes the lowest privilege tier possible.
- **Talking points:**
  - **Tier A (Default, Unprivileged):** Uses the safe group `rfkill` only (no camera, framebuffer or microphone groups) and probes like `ula-hw-probe`. High-risk groups (`input`, `disk`, `systemd-journal`) are banned.
  - **Tier B (Zero `UID 0`):** Tiny single-purpose C11 binaries with one `setcap` or `setgid`—self-confined at startup with **Landlock** and **seccomp-BPF**.
  - **Tier C (Narrow Root):** Only 8 discrete root helpers exist, run by a root broker that takes jobs from `ulad` alone; the AI user has no `sudo`, and raw `apt`, `pacman`, or `dd` are never allowed.
- **Point to:** The red `No raw apt / pacman / dd` box and the Landlock+seccomp banner at the bottom.
- **Transition:** *"Even with tight privileges, what stops secrets from leaking into prompts or logs?"*

### Slide 5 (4:05–5:15) — 5-Layer Zero-Secret-Exposure ("Sealed Envelopes")
- **Key message:** Give the AI the label on the sealed envelope, never the password inside—even when using a cloud LLM.
- **Talking points:**
  - **Layer 1–2 (Vault + Blind Injection):** You put `wifi_psk` into a root-only vault. The AI only sees `{{ULA_SECRET:wifi_psk}}` and writes a template; `ula-etc-patch` substitutes real bytes strictly in root memory into a `0600` file.
  - **Layer 3 (Pre-Flight DLP):** `ulad` builds an in-memory Aho-Corasick matcher from vaulted values plus PEM/token regexes before prompts, logs, or Web UI.
  - **Layer 4–5 (Egress + Git):** `nftables` drops worker outbound sockets (docs go via an `AF_UNIX` read-only proxy), and git snapshots (root-only) exclude key files.
- **Point to:** The split path in the diagram: *Label Only* going up vs. *Root RAM* going straight to `wpa_supplicant.conf`.
- **Transition:** *"Next, let's see how the AI interacts with terminals and GUIs without touching your screen."*

### Slide 6 (5:15–6:20) — Isolated `:99` Screen, Zero-Idle Stream & Curved Pointer
- **Key message:** Your physical desktop stays 100% yours while the AI works inside a ~30 MB virtual X11 display that you can peek into anytime.
- **Talking points:**
  - **Minimal Stack:** `Xvfb :99` + `i3wm` + `tmux`. `ula-see` and `ula-gui` hard-block `:0` so they can never touch your session.
  - **Works with Text-Only LLMs:** `ula-see` reads window trees and numbered widgets (`#1 Apply`) first, masking password boxes to `[MASKED_FIELD]` before OCR or Set-of-Mark images.
  - **Human-Kinematics Pointer:** Moves along a Cubic Bézier arc with Fitts's Law timing and a minimum-jerk velocity curve—and FFmpeg streams to VLC or the Web UI only while a viewer is connected (**0% idle CPU**).
- **Point to:** Left box (*Your Desktop Untouched*), green dashed curve to `#1 Apply`, and *0% Idle CPU*.
- **Transition:** *"What LLM powers those decisions, and how do we keep token cost flat?"*

### Slide 7 (6:20–7:25) — Any Brain + O(1) KV-Cache Prompts
- **Key message:** Plug in any cloud key, consumer subscription, or local LAN model—and keep every turn around 1,000 tokens.
- **Talking points:**
  - **BrainBackend:** Supports API keys, headless device-code OAuth, existing CLI subscriptions isolated under `UID ulad`, or 100% offline LAN Ollama/llama.cpp. On `HTTP 429` rolling caps, it checkpoints, sleeps, and resumes automatically.
  - **Token-Miser Prompt:** Blocks 1–3 stay byte-identical across turns (pre-computed `FactSheet` saves 3–5 discovery turns; GUI tools load only when a window opens), achieving a **75–90% KV-cache hit rate**.
  - **Bounded Tail:** Older steps collapse to 1-line ledger entries, and outputs over 30 lines are sliced deterministically.
- **Point to:** Green static prefix bars (1–3) vs. amber dynamic tail (4–5).
- **Transition:** *"Now let's trace what happens from task start to rollback and fleet replay."*

### Slide 8 (7:25–8:20) — Task Lifecycle, Atomic Rollback & Fleet Replay
- **Key message:** Every state change is persisted, snapshot-backed, human-gated when needed, and compiled into a zero-AI script.
- **Talking points:**
  - **Steps 1–2:** Tasks persist atomically in `state.json`; before touching `/etc`, ULA commits a sanitized pre-task git snapshot.
  - **Steps 3–4:** Tier C actions pause at `ula approve` for human sign-off, then execute with full DLP-scrubbed logs and Asciinema `terminal.cast`.
  - **Step 5 + Rollback:** `ula rollback <task-id>` reverts `/etc` cleanly; `reproduce.sh` clones the exact fix across machines with zero AI.
- **Point to:** Steps 1 → 5 left-to-right, then trace the red dashed `ula rollback` arc.
- **Transition:** *"Here is what is already built and verified today versus what comes next."*

### Slide 9 (8:20–9:15) — Verified Today vs. Roadmap
- **Key message:** The core architecture, security boundaries, and control plane are already working and tested—not just a slide deck.
- **Talking points:**
  - **Today:** Phase 1 POC + MVP Milestone 1 complete—4 static Go binaries, 19 Landlock/seccomp C helpers, Web UI token auth, Tier C approval gate, rollback, SIGHUP DLP reload, and Docker `:99` sandbox.
  - **Next:** Milestones 2–5 add the remaining 18 helpers, FreeBSD/OpenBSD PAL (`doas`/`pf`/Capsicum), `ula doctor`, native Arch/Debian packages, and bootable rescue ISOs, followed by macOS & Windows PALs.
- **Point to:** Left column (*Built Today*) first, briefly scan Right column (*Next*).
- **Transition:** *"Let's prove all of this live in five minutes."*

### Slide 10 (9:15–10:00) — 5-Minute Live Demo (4 Beats)
- **Key message:** Four quick, concrete proofs in five minutes—no hand-waving.
- **Beats:**
  1. **Beat 1 (1:00):** `ula-fs`, `ula-svc`, `ula-dmesg` deny forbidden actions; `ula-hw-probe` succeeds at zero token cost.
  2. **Beat 2 (1:30):** 8-step workstation rescue + curved `:99` pointer trace.
  3. **Beat 3 (1:15):** Blind `wifi_psk` injection into `0600` config, zero plaintext in logs, then `ula rollback`.
  4. **Beat 4 (1:15):** `awaiting_approval` -> `ula approve` -> sanitized `ula export` + `reproduce.sh`.
- **Action:** Switch to terminal and run `./plans/presentation/run-demo.sh --local` (or `--docker`).

---

## Anticipated Q&A (Quick Answers)

- **Why Go + C instead of Python for the core & helpers?**
  Static `CGO_ENABLED=0` Go binaries give `<15 MB` RAM with zero runtime dependencies across minimal/rescue systems, while tiny C11 helpers let us apply `PR_SET_NO_NEW_PRIVS`, Landlock, `seccomp-BPF`, and pre-sandbox `dlopen` cleanly in `main()`.
- **What if a malicious README or webpage prompt-injects the LLM?**
  Even if the model is tricked, `ula-worker` sits behind the Layer 4 `nftables` egress drop (no outbound TCP/UDP), cannot read Layer 1 denylisted paths or `secrets.vault`, cannot self-approve over `operator.sock`, and every Tier B/C binary enforces kernel confinement and argument allowlists.
- **Can I run it 100% offline with no cloud subscription?**
  Yes—set `backend = "local_lan"` with `strict_local_llm = true` pointing to Ollama or `llama.cpp` on localhost or your LAN, and `reproduce.sh` replays verified fixes without any LLM at all.
- **Why Xvfb `:99` (X11) instead of Wayland for the virtual screen?**
  `Xvfb` + `i3` + `x11vnc` + `x11grab` runs in ~25–40 MB RAM everywhere (including containers, older hardware, and FreeBSD/OpenBSD) with zero GPU/DRM requirement, while remaining completely isolated from the human user's `:0` or Wayland session.
- **How do I get the Web UI token?**
  Run `ula token` (requires membership in `ula-operator` on native installs, or `docker exec ula-poc-sandbox ula token` in Docker).
