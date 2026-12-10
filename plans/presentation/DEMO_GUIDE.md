# UserLevelAssistant (`ula`) — 5-Minute Live Demonstration Guide

This runbook drives a deterministic, **5-minute live demonstration** across four beats matching Slide 10 of [slides.html](slides.html).

---

## Pre-Flight Checklist (2 Minutes Before Presenting)

Choose **one** of the two modes below:

### Option A — Full Visual Docker Mode (`:99` X11 + Web UI + VLC Stream)
Recommended when Docker is available and you want the audience to watch the live `:99` desktop and curved mouse trajectories in real time.

1. Start the sandbox container:
   ```bash
   make docker-up
   # or: docker compose -f deploy/docker/docker-compose.yml up --build -d
   ```
2. Open the Web Dashboard in Firefox:
   - URL: `http://127.0.0.1:8420`
   - Retrieve operator token:
     ```bash
     docker exec ula-poc-sandbox ula token
     ```
3. *(Optional)* Open the live on-demand MPEG-TS stream in VLC:
   ```bash
   vlc http://127.0.0.1:8420/stream.ts &
   ```
4. Launch the interactive demo script:
   ```bash
   ./plans/presentation/run-demo.sh --docker
   ```

### Option B — Zero-Docker Offline Laptop Mode (`--local`, Default)
Zero root, zero containers, zero network required. Builds binaries if needed, starts `Xvfb :99` automatically when `Xvfb` is installed, or falls back smoothly to the Web UI's live `:99` **Telemetry & Kinematics Canvas** when `Xvfb` is absent.

```bash
./plans/presentation/run-demo.sh --local
# Add --keep to leave the temporary Web UI running for Q&A after Beat 4
```

*(For unattended rehearsal or CI verification, add `--auto` to skip interactive pauses.)*

---

## Minute-by-Minute Demo Script (5:00 Total)

### Beat 1 (0:00 – 1:00) — Kernel & Helper Security Boundaries
- **Goal**: Prove `ula`'s least-privilege model rejects out-of-bounds actions deterministically while Tier A collects hardware facts at zero token cost.
- **What runs**:
  - `ula-fs read /etc/shadow` → **Denied** (`exit 3`, Layer 1 path denylist).
  - `ula-svc status ulad.service` → **Denied** (`exit 3`, protected control-plane unit).
  - `ula-dmesg --clear` → **Denied** (`exit 3`, ring-buffer tamper blocked).
  - `ula-hw-probe --kv` → **Succeeds** (`exit 0`, deterministic `ARCH`/`CPU`/`RAM`/`PCI` FactSheet).
- **Talking point**: *"Notice we didn't ask an LLM to behave nicely—these denials are enforced in compiled C binaries with Landlock and seccomp-BPF."*

### Beat 2 (1:00 – 2:30) — Autonomous Diagnostics & `:99` Human-Kinematics GUI
- **Goal**: Run a multi-step diagnostic + GUI workflow without touching the presenter's mouse or keyboard.
- **What runs**:
  - `ula ask --wait "full workstation rescue tour"`
  - `ula logs <task-id>`
  - *(In `--local` headless mode, also prints `ula-gui --trace-kinematics --dry-run` or `ula-hw-probe` trace if `:99` X11 is absent; in `--docker` mode, shows live clicks on `ula-x11-panel.py` in VLC / Web UI.)*
- **Talking point**: *"Every step is logged cleanly for headless operators, and on `:99` the pointer follows a Cubic Bézier + Fitts's Law minimum-jerk curve rather than robotic teleportation."*

### Beat 3 (2:30 – 3:45) — Blind Secret Injection, DLP & Atomic Rollback
- **Goal**: Show how `ula` configures a Wi-Fi credential without ever letting plaintext enter LLM prompts, logs, or replay scripts—and then roll it back atomically.
- **What runs**:
  - `printf '%s' 'DemoSuperSecretWiFi2026!' | ula secret set --stdin --vault-file <vault> wifi_psk`
  - `ula secret list` *(shows `wifi_psk` name only)*
  - `ula ask --wait "patch wifi secret"`
  - `ula approve <task-id>` *(the default `tier_c_all` policy also gates `/etc` patches)*
  - Inspects `wpa_supplicant.conf` (`0600`) to confirm the secret was injected strictly at write time, then greps `ula logs <task-id>` and `reproduce.sh` to prove **0 plaintext matches** (only `{{ULA_SECRET:wifi_psk}}`).
  - `ula rollback <task-id>` → restores pre-task `/etc` state cleanly.
- **Talking point**: *"The AI only ever saw the label on the envelope—never the secret inside—and one command rolls `/etc` back to the pre-task snapshot."*

### Beat 4 (3:45 – 5:00) — Tier C Operator Approval Gate & Reproducible Export
- **Goal**: Demonstrate human-in-the-loop approval for Tier C package actions and export a zero-AI replay bundle.
- **What runs**:
  - `ula ask --wait "install package pipewire"` → pauses in `STATE=awaiting_approval`.
  - `ula status` → shows pending Tier C approval.
  - `ula approve <task-id>` → completes the dry-run/install (`STATE=done`).
  - `ula export <task-id> --out <dir>/bundle.tar.gz` + inspects `reproduce.sh` and bundle contents.
- **Talking point**: *"Because `ula` workers cannot open `/run/ula/operator.sock`, the AI can never self-approve Tier C actions—and once verified, `reproduce.sh` lets us clone the exact fix across a fleet with zero AI."*

---

## Quick Fallbacks
- **Port `8420` already in use in `--local` mode**: `run-demo.sh --local` automatically falls back to an ephemeral loopback port (`127.0.0.1:<port>`) and prints the exact URL and `ula token`.
- **No X11 / Docker on presentation machine**: `--local` runs cleanly without `Xvfb` or Docker and still demonstrates Beats 1–4 end-to-end.
- **Re-running cleanly**: Press `Ctrl+C` at any time; `run-demo.sh --local` deletes its temporary `/tmp/ula-demo-*` workspace automatically on exit.
