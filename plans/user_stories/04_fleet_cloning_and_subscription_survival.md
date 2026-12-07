# User Story 4: Overnight Setup Under a Capped Subscription & 1-Click Fleet Cloning

- **Persona**: Systems administrator / field engineer deploying 20 quirky heterogeneous machines (Linux SBCs, old laptops, and Windows/macOS edge kiosks) without paying extra API fees.
- **Core Capabilities Showcased**: Subscription-agnostic `BrainBackend` (CLI Bridge + OAuth + Local/LAN fallback), rolling-window quota auto-sleep, O(1) Token-Miser prompt & KV-cache engine, Cross-Platform PAL, and AI-free `reproduce.sh` / `reproduce.ps1` fleet cloning.

---

## Plain-English Story (For Everyone)

Jordan manages a lab of 20 older computers—a mix of Debian/Arch mini-PCs, an old Mac Mini, and a couple of Windows kiosks. Jordan already pays for a monthly flat-rate AI subscription and has an older local AI running on a workstation in the corner, **but does not want to pay extra per-token API bills** or babysit installations at midnight.

With `ula`:
1. Jordan installs `ula` on the first machine using a simple script from GitHub (or boots a prepackaged `ula` Live ISO / Docker container), connects the existing flat-rate AI subscription with a quick 8-character login code, and queues a long hardware + software setup job before going to bed.
2. When the monthly subscription hits its 5-hour message limit halfway through the night, `ula` **doesn't crash**—it pauses cleanly (or falls back to Jordan's local LAN AI for reading manuals and logs) and automatically finishes the remaining steps once the 5-hour timer resets.
3. Because `ula` trims logs down to only the error lines and remembers hardware facts without asking every turn, it uses a fraction of the messages a normal AI agent would burn.
4. In the morning, Jordan runs `ula export` to download a single clean setup script (`reproduce.sh` or `reproduce.ps1`) and runs it across the other 19 machines in minutes—**zero AI tokens needed for the rest of the fleet**.

---

## Senior Engineer Technical Trace

### 1. Subscription-Agnostic `BrainBackend` Without Credential Exposure
- Jordan configures a priority failover chain in `/etc/ula/config.toml` (while credentials stay in `/var/lib/ula/secrets.vault` (`0600 ulad`) or `/var/lib/ula-net/` `0700 ulad:ula-net`):
  1. **Primary (`cli_bridge`)**: Flat-rate monthly CLI spawned by `ulad` (`UID ulad`, `GID ula-net`) in **"Brain-Only Mode"** (`--tools ""`, structured JSON output), preventing the external CLI from bypassing `ulad`'s DLP scrubber, `:99`, or Tier A/B/C tools.
  2. **Secondary (`oauth_device` / Free-Tier `http_api`)**: Headless OAuth device-code auth (`sudo ula auth login <provider>`) or free-tier APIs.
  3. **Fallback & Summarizer (`local_lan`)**: LAN `llama-server` / Ollama host handling verbose log/man/wiki condensation (or full offline execution under `strict_local_llm = true`).
- When `cli_bridge` hits a 5-hour rolling window or `HTTP 429`, `ulad`'s Quota Scheduler checkpoints state to disk, updates the `i3bar` HUD (`PAUSED — Quota reset at 04:15`), and wakes automatically at reset.

### 2. Token-Miser O(1) Prompt & KV-Cache Engine (`PROMPT_AND_CONTEXT.md`)
- **Zero Reconnaissance Turns**: `ulad` reads `/var/lib/ula/context/{hw_static.kv,os_state.kv,prefs_and_quirks.kv}` (`0640 ulad:ula-net`, built deterministically from `/proc`/`/sys`/`dpkg`/`pacman`, immune to LLM poisoning).
- **75–90% Prefix Cache Hits**: Every prompt orders `[Core Prompt (~260 tok)] → [Fact Sheet (~180 tok)] → [JIT Tool Signatures]` as a byte-identical prefix before the dynamic Action Ledger (`1 line` per past step `1..N-2`) and last 2 turns—keeping prompts bounded to **~800–1,200 tokens/turn** even on Step 30.
- **Section TOC & Slicing**: `ula-doc` fetches only ~60-token section tables of contents first, and `ulad` auto-slices outputs `> 30 lines` (`step-N.log` read-only via `ula-slice`) before prompting.

### 3. Cross-Platform PAL & 3 Deployment Deliverables
- Across the mixed lab, `ulad` swaps only the PAL backend:
  - **Linux/BSD**: `install.sh`, prepackaged `archiso` / Debian `live-build` ISOs, or Docker image (`8420`/`5900`).
  - **macOS (`Darwin`)**: Hidden user (`HiddenUsersList`), non-interactive Homebrew, XQuartz / `Xvfb :99` + `i3wm` (optional Aqua VNC / `CGVirtualDisplay` fallback).
  - **Windows (`Win32 / NT`)**: `ulad-svc` 6-verb Named Pipe (zero UAC popups), `winget`/`choco`/`scoop`, Child RDP / `CreateDesktopW` / `IddCx` / WSL2 virtual screen.
- Verified state changes compile deterministically into **`reproduce.sh`** (POSIX) or **`reproduce.ps1`** (Windows) with `patches/` unified diffs and `{{ULA_SECRET:<name>}}` handles—replaying cleanly across all 20 fleet machines with zero AI runtime dependency.
