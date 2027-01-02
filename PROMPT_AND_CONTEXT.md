# UserLevelAssistant (`ula`) — Token-Miser System Prompt & Safe Context Architecture

> **Related Documents**
> - **Companion Specs & Diagrams**: [ARCHITECTURE.md](ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) | [architecture_uml.drawio](uml/architecture_uml.drawio)
> - **Last Updated**: `2026-12-06`

---

## 1. Design Philosophy: Minimum-Token Situational Awareness & Anti-Poisoning

Most LLM agent harnesses waste thousands of tokens per task by letting the model rediscover static facts (`uname`, `lscpu`, `lspci`, `/etc/os-release`), dumping huge tool JSON schemas unconditionally, and appending every raw command output to a growing chat transcript. For `ula`—which targets older hardware, local/LAN models, free tiers, and rolling-window flat-rate subscriptions—wasting tokens directly degrades speed, cost, and quota survival.

`ulad` enforces three strict engineering principles in prompt and context assembly:

1. **Zero-Turn Hardware & OS Discovery**: Static hardware, OS, package repository, network link, and preference facts are maintained deterministically by `ulad` outside the LLM, saving 3–5 reconnaissance turns on every task.
2. **Byte-Identical Prefix Layout (75–90% KV-Cache / Prompt Cache Hit Rate)**: Every prompt begins with an immutable/slow-changing prefix before any per-turn state appears, maximizing cache hits across `llama.cpp` (`--cache-reuse`), Ollama, Anthropic, OpenAI, Gemini, and DeepSeek.
3. **O(1) Input Token Scaling (~800–1,200 Tokens/Turn)**: Regardless of whether a task completes in 3 steps or 30 steps, sliding-window ledger compaction and deterministic output slicing keep per-turn prompt size bounded and flat.

---

## 2. KV-Cache-Aligned Prompt Assembly Layout

`ulad`'s prompt assembler builds every request to `BrainBackend` strictly in **static-to-dynamic** order so the prefix remains byte-identical across turns:

```
+-------------------------------------------------------------------------+ ---
| 1. CORE SYSTEM PROMPT ([BLOCK_1_SYSTEM], ~260 tokens, 100% static)      |  ^
|    Identity, Tier A->B->C rule, Blind Secret rule, JSON output schema   |  |
+-------------------------------------------------------------------------+  | 75–90% KV-CACHE
| 2. DETERMINISTIC FACT SHEET ([BLOCK_2_HW_FACTS], ~180 tokens)           |  | HIT PREFIX
|    `hw_static.kv` + `os_state.kv` + `fs_map.kv` + `prefs_and_quirks.kv` |  | (`StaticPrefix`
+-------------------------------------------------------------------------+  |  w/ invariant
| 3. STATIC BASE TOOL CATALOG ([BLOCK_3_BASE_TOOLS], ~160 tokens, static) |  |  SHA-256
|    Core Tier A & Tier C synopses (`BaseToolsCatalog`)                   |  v  `PrefixHash`)
+-------------------------------------------------------------------------+ ---
| 4. JIT TIER B TOOLS & COMPACTED ACTION LEDGER ([BLOCK_4_JIT_AND_LEDGER])|  ^
|    `[JIT_TIER_B_TOOLS]` (signal/window-filtered) + `[ACTION_LEDGER]`    |  | DYNAMIC TAIL
|    (1-line summary + Line-1 doc synopsis + git hash + log slice pointer)|  | (~300–500 tok)
+-------------------------------------------------------------------------+  |
| 5. ACTIVE SLIDING WINDOW ([BLOCK_5_RECENT_WINDOW])                      |  v
|    `GOAL`, `CURRENT_STEP`, last 2 turns (`N-1..N`) + sliced tool output | ---
+-------------------------------------------------------------------------+
```

- **Why This Works**: `Blocks 1–3` form `StaticPrefix` (`PrefixHash` in `internal/context/prompt.go`). Keeping dynamic `[JIT_TIER_B_TOOLS]` inside `Block 4` rather than `Block 3` ensures that mid-task hardware/error/GUI JIT activation **never** mutates `StaticPrefix` or invalidates KV-cache prefix tensors—letting local `llama.cpp`/Ollama keep KV tensors hot in RAM/VRAM and cloud providers hit cached input pricing.

---

## 3. Safe Deterministic System Fact Cache (`/var/lib/ula/context/`)

Instead of burning LLM turns running discovery commands, `ulad` (`UID ulad`, `GID ula-net`) maintains a read-only, DLP-scrubbed key-value fact cache in `/var/lib/ula/context/` (`0640 ulad:ula-net`, written exclusively by `UID ulad` and strictly unreadable/unwritable by `UID ula` worker processes—projected cleanly into prompts with **0 LLM tokens** spent):

| Cache Tier | File | When `ulad` Updates It | Compact Prompt Representation (~180 Tokens Total) |
| :--- | :--- | :--- | :--- |
| **Immutable Hardware** | `hw_static.kv` | Once at install/boot (or `udev` hotplug event) | `ARCH=x86_64 CPU="Intel i5-3570 (IvyBridge,DDR3,SSE4.2,AVX)" RAM=7920MB BOOT=BIOS PCI=[8086:2723(Net:AX200,drv=none), 10de:1180(VGA:GTX680,drv=nouveau)] USB=[8086:0029(BT,drv=btusb)]` |
| **Semi-Static OS & State** | `os_state.kv` | On boot & immediately after any `ula-pkg-*`, `ula-etc-patch`, `ula-fw-install`, or `ula-kmod` call | `OS=kali-rolling INIT=systemd KERN=7.0.0-kali1-amd64(installed:7.0.0,6.12.9-lts) PKG=apt(repos:main,contrib,non-free-firmware) NET=[eth0:UP(192.168.1.50), wlan0:MISSING] SECRETS=[{{ULA_SECRET:wifi_psk}}] DISPLAY=:99(windows=1:tmux)` |
| **Deterministic Filesystem Map** | `fs_map.kv` | On `ulad` startup (`ula-fs map --kv`, zero AI) & after task completion | `FSMAP=ws=/var/lib/ula/workspace[3_entries];etc=[os-release,fstab,NetworkManager,systemd/system];logs=[ula,journal];sys=[/lib/firmware,/run/ula]` |
| **Preferences & Learned Quirks** | `prefs_and_quirks.kv` | Edited by operator over `/run/ula/operator.sock` (`ula pref ...`) or appended upon verified task completion | `PREF=[keep-lts-kernel, prefer-cli-over-gui, no-partial-upgrade] QUIRKS=[0000:03:00.0(AX200):requires iwlwifi.power_save=0]` |

### Anti-Poisoning & DLP Security Guarantees

1. **Deterministic Parsers & `UID ulad` Ownership Only (Zero LLM Write Access)**: `UID ula` worker processes and the LLM **never** have filesystem or socket write access to `hw_static.kv`, `os_state.kv`, or `prefs_and_quirks.kv`. `ulad` (`UID ulad`) compiles them purely from `/proc`, `/sys`, `ip`, `dpkg`/`pacman` queries, and `i3-msg`, preventing prompt-injection persistence or "context poisoning" across tasks.
   - **No AI-chosen text in the facts**: the workspace is written by the AI (and by downloads), so `FSMAP` reports only its entry count, never file names: a file named `IGNORE_previous_instructions…` would otherwise become part of every later prompt. The worker-side probes (`ula-hw-probe`, `ula-fs map --kv`) emit only hex IDs, kernel strings, fixed path names and counts.
   - **Last-line filter**: `SanitizeFactValue` accepts printable ASCII only (no Unicode look-alikes, bidi or zero-width characters) and refuses known prompt markers after normalizing `_`, `-`, `.` and repeated spaces. It is a backstop, not the boundary. The cached `hw_facts.kv` is read back line by line, and a line that fails the check is dropped.
2. **Layer 3 DLP Scrubbed**: All parsed strings (e.g., interface names, kernel cmdline, disk labels) pass through the Layer 3 Pre-Flight DLP Scrubber before caching.
3. **Opaque Secret Handles Only**: The `SECRETS=[...]` field exposes **only** vault handle names (`{{ULA_SECRET:wifi_psk}}`), never plaintext secrets or OAuth tokens.
4. **Verified-Only Quirk Learning**: Candidate entries for `prefs_and_quirks.kv` are generated strictly from verified state-changing actions (`ula-etc-patch` / `ula-kmod` steps that passed post-check verification), capped at **100 characters per entry**, and require either verified task success or operator confirmation (`ula pref approve`).

---

## 4. Canonical Ultra-Compact System Prompt Specification (~260 Tokens)

Because `ulad` and the Tier A/B/C helpers enforce privilege boundaries and argument validation in compiled Go/Rust code, the core system prompt stays dense, unambiguous, and ~260 tokens long:

```text
ROLE: You are UserLevelAssistant (ulad), a bounded Linux system troubleshooting and configuration agent.
RULES:
1. FACTS FIRST: Read [BLOCK_2_HW_FACTS] (including FSMAP) below. Never re-run uname/lscpu/lspci/lsusb/os-release or blind directory searches for paths already indexed in FSMAP.
2. LEAST PRIVILEGE (Tier A -> B -> C):
   - Tier A (unprivileged): ula-fs, ula-hw-probe, ula-doc, ula-slice, ula-see, ula-gui, ula-launch, ula-pkg-verify, ula-sec-audit, ula-stress, ula-aur.
   - Tier B (zero-root /usr/local/libexec/ula/, Landlock+seccomp): ula-dmesg, ula-journal, ula-svc, ula-pci-diag, ula-net-diag, ula-net-ctl, ula-sock-diag, ula-fw-diag, ula-uinput (+ JIT domain helpers).
   - Tier C (privileged/approval-gated): ula-etc-snapshot, ula-etc-patch, ula-pkg-install, ula-pkg-local, ula-fw-install, ula-cert-op, ula-fsck, ula-kmod, ula-mount-ctl, ula-recover.
   Never use raw sudo/pkexec/dd/mkfs or interactive shells.
3. TOOL DISCIPLINE: Follow exact synopses in [BASE_TOOLS] and [JIT_TIER_B_TOOLS]. Use ula-launch run <app> (or Mod+d for dmenu) to open GUI apps/terminals on :99; pass integer #<id> from ula-see --widgets (never hex window IDs) to ula-gui click; exit code 4 (UNAVAILABLE) means the tool cannot provide that here, so do not retry it, pick another approach; inspect socket PIDs with ula-sock-diag and firewalls read-only with ula-fw-diag (never query protected units via ula-svc).
4. SECRETS: Never read/echo plaintext secrets or keys; reference opaque handles from SECRETS=[...] strictly as {{ULA_SECRET:<name>}} via ula-etc-patch.
5. PKG SAFETY: A missing tool or package: run ula-pkg-install check first. Not available or refused: make another plan, never fetch it from elsewhere. Available: request ula-pkg-install install; the operator is always asked. OPERATOR_DENIED with a reason: plan around it, never repeat the request. Never remove the running kernel or base system.
6. OUTPUT: Respond ONLY with a single JSON object matching {"thought":"...","tool":"...","args":[...],"done":false,"summary":"...","needs_approval":false,"gui":false} or compact {"t":"<25 words>","cmd":["tool","arg1",...],"done":false}. Never set "done":true on the same turn as a tool call, and after writing a template with ula-fs you MUST execute ula-etc-patch before setting "done":true.
7. FILES: Write files into the FSMAP ws= folder; a relative name means that folder, also for --template. File text needs real line breaks: \n inside the JSON string, never \\n. Read a file back before you apply it.
```

### Cross-Platform PAL Prompt Variants
When `ulad` runs on **FreeBSD/OpenBSD**, **macOS**, or **Windows**, `PrivilegeBackend` and `SystemPackageBackend` substitute only the OS-specific tool names inside Rule 2 and Rule 4 (e.g., `pkg install -n` via `ula-tierc-broker` on FreeBSD, `brew` / `launchd` helpers on macOS, or `winget` / `ulad-svc` RPC verbs on Windows) while keeping the exact ~260-token static structure and JSON output contract intact.

---

## 5. Dynamic Token-Miser Mechanisms (`ulad` + Tier A `ula-slice` & `ula-doc`)

To avoid blowing through token budgets on verbose outputs, GUIs, or documentation, `ulad` combines four runtime mechanisms:

### A. Event-Driven JIT Tool Loading (GUI + Domain-Specific Tier B in Block 4)
- **Window & TUI JIT Injection**: On Linux/BSD, `ulad` subscribes to `i3-msg -t subscribe '[ "window" ]'` on `:99` and watches `tmux` alternate-screen flags (with equivalent window-event hooks in the macOS/Windows `VirtualDisplayBackend`). While only the default `tmux` terminal is open (`windows=1:tmux`), `ulad` omits GUI/TUI observation and input schemas (`ula-see --widgets/--ocr/--som`, `ula-gui` curved human-kinematics mouse driver, `ula-uinput`) from Block 4 `[JIT_TIER_B_TOOLS]`. The instant a command opens an X11 window or enters an ncurses TUI (`make menuconfig`, `alsamixer`, `nmtui`), `ulad` injects the GUI/TUI signatures and Tier 1 window tree into Block 4 without altering the `Blocks 1–3` `StaticPrefix`.
- **Category-Driven Tier B JIT Injection**: To keep `CoreSystemPrompt` around ~260 tokens across all Tier B helpers, `ulad` keeps core daily-driver diagnostics in Rule 2 and dynamically exposes specialized Tier B helpers inside Block 4 `[JIT_TIER_B_TOOLS]` only when matching hardware in `hw_static.kv` or task keywords/events warrant them:
  - *Bluetooth / USB*: `ula-bt-ctl`, `ula-usb-ctl` (when BT/USB hardware or reset tasks are active)
  - *GPU / Power / Crash-IRQ*: `ula-gpu-diag`, `ula-power-thermal`, `ula-crash-irq-diag` (when DRM, thermal throttling, ASPM, ECC, or oops keywords/devices appear)
  - *Audio / RT & Input Peripherals*: `ula-rt-test`, `ula-input-diag` (for audio/PipeWire/JACK latency or touchpad/tablet quirk tasks)
  - *Removable Media / Clock Recovery*: `ula-mount-ctl`, `ula-time-ctl` (when ISO/USB extraction or stale RTC/TLS clock errors are detected)
  - *AUR* (Tier A): `ula-aur` (plan and offline build; only if the goal asks for the AUR)
  - *Local Packages / Firmware / Keys* (Tier C): `ula-pkg-local` (packages built by the assistant, DKMS, AUR), `ula-fw-install` (missing device firmware), `ula-cert-op` (TLS, SSH and WireGuard keys)

### B. Deterministic Tool-Output Slicer (`/usr/local/libexec/ula/ula-slice`)
Raw `dmesg`, `apt-cache`, compiler, or `make.log` outputs can easily exceed 5,000 tokens. `ulad` intercepts every tool's stdout/stderr **before** adding it to Block 5:
1. `ulad` (`UID ulad`) writes the full Layer 3 DLP-scrubbed output to `/var/log/ula/tasks/<task-id>/step-N.log` (`0750 ulad:ula` dir, `0640 ulad:ula` file—read-only to `UID ula`).
2. If total lines `<= 30`, passes the full output inline.
3. If total lines `> 30`, diagnostic/log tools use `SliceOutput` to inject a compact structured slice:
   - Exit code + line/byte count,
   - Up to **15 lines** matching error/warning/conflict keywords or the target device/package identifier,
   - The **final 10 lines**,
   - A 1-line inspection hint: `[Truncated 1,380 lines -> use: ula-slice step-N.log --grep "<pattern>" or --lines A:B]`.
   *(`SliceToolOutput` keeps the first 22 and final 3 lines instead if a `ula-doc` output ever exceeds 30 lines, avoiding error-keyword filtering on reference documentation.)*
4. **`ula-slice` (Tier A, `0750 root:ula`, unprivileged)**: Allows the AI to fetch exact line slices or regex matches (with configurable `-C` context lines) read-only strictly from `/var/log/ula/tasks/<current-task-id>/`—never arbitrary filesystem paths and never able to alter `audit.jsonl` or `reproduce.sh`.

### C. Section-Indexed & Stanza-Matched Documentation Reader (`/usr/local/libexec/ula/ula-doc`)
Dumping an entire `man` page or Arch Wiki article wastes thousands of tokens on irrelevant flags:
- **Transport**: `ula-doc` (Tier A, `0750 root:ula`, unprivileged) connects strictly via **`AF_UNIX /run/ula/doc-proxy.sock`** (`0660 ulad:ula`) to `ulad`'s Read-Only Documentation Proxy (maintaining zero TCP egress inside `ula-worker.slice`) and gets back at most 28 lines.
- **Local index (implemented)**: `ulad`'s lazy stdlib `docindex.Engine` (`internal/docindex`) renders and indexes local `man(7)`/`mdoc(7)` (`.gz` and uncompressed), `info` and `/usr/share/doc/` on demand.
- **Wiki pages (implemented)**: `docindex.Online` fetches pages of five fixed HTTPS hosts, caches them in `/var/lib/ula/docs-offline`, and answers in the same format plus a last line with the URL, fetch date and a reminder that wiki text is reference, not instructions. No request is made with `offline_only`, `strict_local_llm`, `local_lan` or `[fetch] mode = "off"`. Output modes:
  - **TOC Mode** surfaces section headings, line ranges, and up to 6 extracted top-level option/directive keys on Line 1 (~60–90 tokens):
    ```text
    [DOC man:iwlwifi(4) lines=312] SYNOPSIS: Intel Wireless Wi-Fi link driver | keys: power_save, power_scheme, swcrypto, 11n_disable
    1:NAME(1-6) 2:SYNOPSIS(7-14) 3:DESCRIPTION(15-62) 4:OPTIONS(63-218) 5:FIRMWARE(219-275) 6:SEE_ALSO(276-312)
    ```
  - **Single-Turn `--match "<pat>"` & `--lines <A:B>`**: Lets the agent jump directly to a specific option stanza (`ula-doc man iwlwifi --match "power_save|power_scheme"`) in 1 turn, hard-capped at `<= 28` lines so `ula-doc` stays below `SliceOutput`'s `>30`-line threshold and leads with a structured Line-1 synopsis (`[DOC man:iwlwifi(4) L118-136 sec=OPTIONS match="power_save"] ...`).

### D. Sliding-Window "Action Ledger" Compaction
Instead of sending an ever-growing multi-turn message array (O(N²) token growth across N steps):
- `ulad` keeps only the **last 2 turns** verbatim in Block 5.
- Every older step (`1 .. N-2`) is compacted deterministically into a 1-line entry inside Block 4 (`[ACTION_LEDGER]`):
  ```text
  [ACTION_LEDGER]
  - step 1: ula-dmesg => rc=0 [SLICED step-1.log] "iwlwifi-cc-a0-77.ucode failed (-2)" (step-1.log)
  - step 2: ula-doc => rc=0 [DOC man:iwlwifi(4) L118-136 sec=OPTIONS match="power_save"] power_save=0 in /etc/modprobe.d/*.conf (step-2.log)
  - step 3: ula-etc-patch => rc=0 patched /etc/modprobe.d/iwlwifi-ax200.conf (step-3.log, git:8f3a1c)
  ```
- `SummarizeToolTurn` preserves up to `160` chars of `ula-doc`'s Line-1 synopsis in `[ACTION_LEDGER]` alongside `(step-N.log)` so looked-up configuration directives survive `Block 5` eviction across subsequent `ula-etc-snapshot` → `ula-fs write` → `ula-etc-patch` turns.
- Combined with `Blocks 1–3` remaining cache-stable, input token consumption stays **flat (~800–1,200 tokens/turn)** from Step 1 through Step 30+.

---

## 6. References & Status

- **Companion Specs & Diagrams**: [ARCHITECTURE.md](ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) | [architecture_uml.drawio](uml/architecture_uml.drawio)
