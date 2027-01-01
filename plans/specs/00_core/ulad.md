# Binary Specification: `ulad` (Core Control Plane Daemon)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/sbin/ulad` *(static Go or Rust binary)* |
| **Privilege Tier** | **Core Control Plane** *(Non-root service user)* |
| **Owner : Group** | `root:root` *(runs as `UID ulad`, `GID ula-net`)* |
| **Mode & POSIX ACL** | `0755` *(non-privileged service execution via `ulad.service`)* |
| **Cgroup Slice** | `system.slice` (`ulad.service`, `MemoryHigh=48M`) |
| **Network Egress Policy** | **Sole `GID ula-net` holder** allowed outbound TCP/TLS to configured `BrainBackend` and whitelisted doc hosts (`strict_local_llm` locks to loopback/RFC 1918) |

## 2. Purpose & Single Responsibility

`ulad` is the unprivileged but network-and-credential-isolated control plane that owns the asynchronous task queue, deterministic `/var/lib/ula/context/*.kv` compilation, KV-cache-aligned prompt assembly, Layer 3 Pre-Flight DLP scrubbing, 4-transport `BrainBackend` routing and rolling-window quota scheduling, `AF_UNIX` Read-Only Documentation Proxy, on-demand FFmpeg VLC streaming, audit logging, and `reproduce.sh` / `reproduce.ps1` generation.

## 3. Privilege & Kernel Self-Confinement Contract

- **Process Identity**: Runs strictly as `UID ulad`, `GID ula-net` (`!= UID ula`, `!= UID 0`). Because `UID ulad != UID ula`, AI workers can never `ptrace` `ulad` or inspect `/proc/<ulad-pid>/mem`.
- **Credential Store**: Owns the single vault `/var/lib/ula/secrets.vault` (`0600 ulad`, plaintext, not encrypted) and is its only writer; the Web UI token and config/env API keys are kept as runtime-only (scrubbed, never persisted). `UID ula` cannot read it.
- **Systemd Hardening (`ulad.service` & `ula-worker.service`)**: `ulad.service` enforces `NoNewPrivileges=yes`, `ProtectSystem=strict`, `ProtectHome=yes`, `PrivateTmp=yes` with `BindPaths=-/tmp/.X11-unix` (allowing `ffmpeg` to grab `:99`), `CapabilityBoundingSet=` *(empty)*, `RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6`, `ReadWritePaths=/var/lib/ula /var/lib/ula-net /var/log/ula`, and `RuntimeDirectoryPreserve=yes`. `ula-worker.service` runs under `User=ula`, `Group=ula`, `Slice=ula-worker.slice` to host `/run/ula/x11` and execute helpers cleanly.
- **Worker Dispatch & Kernel `SO_PEERCRED` Auth**: `ulad` enforces kernel `SO_PEERCRED` UID/GID authentication on `/run/ula/{operator,worker,doc-proxy}.sock`. When `/usr/local/sbin/ula-worker` (`UID ula`, inside `ula-worker.slice`, without `GID ula-net`) connects via `GET /v1/jobs/next` & `POST /v1/jobs/result`, `ulad` dispatches Tier A/B/C helper invocations and initial fact/FS-map syncs over `/run/ula/worker.sock` (falling back to local `exec` only in single-user standalone/container mode when no worker is connected).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ulad [--config /etc/ula/config.toml] [--quota-sleep] [--quota-short-max 15s]
     [--web-token-file /run/ula/webui.token] [--disable-web-auth]
```

- **IPC & HTTP Endpoints Hosted**:
  - `/run/ula/operator.sock` (`0660 root:ula-operator`): Accepts `ask`, `status`, `logs`, `approve`, `rollback`, `export`, `pref`, `secret/{set,list,rm}`, and `auth/token` from human admins.
  - `/run/ula/worker.sock` (`ulad:ula-net`, kernel `SO_PEERCRED` restricted to `UID ula`/`root`/`self`): Accepts step telemetry, `/v1/facts`, and long-polled helper execution RPC (`GET /v1/jobs/next`, `POST /v1/jobs/result`) from `ula-worker`.
  - `/run/ula/doc-proxy.sock` (`0660 ulad:ula`, `SO_PEERCRED`-verified): Accepts dual wire framing from `ula-doc`—structured JSON-line requests (`{"op":"man|info|doc|wiki|search",...}\n`) plus backward-compatible legacy `WIKI <src> <topic> [TOC|section]\n`—served by `ulad`'s lazy stdlib `DocEngine` (`compress/gzip`, `man(7)`/`mdoc(7)`/`info`/`/usr/share/doc` + whitelisted wiki normalizer, bounded `<= 8`-doc / `<512 KiB` LRU, zero boot indexing) with offline caching under `/var/lib/ula/docs-offline` (`0700` dir, `0600` files, owner `ulad`; the worker gets excerpts only).
  - `http://127.0.0.1:8420`: Web Dashboard with operator Bearer/cookie authentication (`GET /api/auth/status`, `POST /api/auth/login|logout` protecting all mutating routes and `/api/export`), provider-specific LLM Brain submenus (**Gemini**, **OpenAI**, **OpenRouter**, **Local LAN**, **CLI Bridge**, **Demo**), `GET/POST /api/brain` (reporting vault `provider_keys` presence without secrets), `POST /api/rollback`, `POST /api/gui` (allowing strictly `ula-see`/`ula-gui` for direct `:99` control), live logs, independent `/stream.ts` & `/stream.mjpeg` on-demand FFmpeg endpoints, plus `/api/capabilities` and `/api/events` (SSE) for the ula-dashboard app that `ulad` serves; when `/stream.mjpeg` returns `503` the dashboard shows "no signal".
- **Persistence, Quota Sleep, Rollback & Live Vault Reload**:
  - Persists DLP-scrubbed task state and checkpoints atomically in `/var/lib/ula/tasks/state.json` (`internal/store`), recovering orphaned active tasks as `interrupted` and re-arming `paused_quota` resume timers on restart.
  - Handles `SIGHUP` by reloading `/var/lib/ula/secrets.vault` needles into the in-memory Aho-Corasick DLP automaton without restarting tasks.
  - Brackets mutating Tier C steps with pre/post `ula-etc-snapshot` commits (`hash=`), supports `approval_policy` (`tier_c_all` default, `tier_c_pkg`, `auto`; `ula-pkg-local` and `ula-kmod` always require approval), executes rollback via `RollbackTask`, and publishes `:99` HUD summaries to `/run/ula/x11/hud-status.txt`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Layer 3 Aho-Corasick DLP Scrubber**: Scans every tool stdout/stderr, `/etc` diff, terminal frame, and prompt buffer for PEM and PGP private key blocks (also when the end is cut off), JWTs, Bearer tokens, API keys with a well-known prefix, crypt hashes (`$6$`, `$y$`, `$2b$`), and exact/Base64 matches of all vault secrets (including isolated provider keys `gemini_api_key`, `openai_api_key`, `openrouter_api_key`, `llm_api_key`) before data reaches `BrainBackend`, `:99`, Web UI, or `/var/log/ula/tasks/`.
- **Endpoint Normalization & Dual Decision Parser**: `ResolveChatCompletionsURL` resolves `/v1` (OpenAI/Ollama), `/api/v1` (OpenRouter), and `/v1beta/openai` (Gemini) base URLs to `/chat/completions` without doubling `/v1`, while `ParseDecision` accepts both compact (`{"t","cmd","done"}`) and verbose (`{"thought","tool","args","gui_mode","done","summary"}`) JSON schemas.
- **Doc Proxy Whitelist & Air-Gap Enforcement**: Restricts upstream wiki/manual fetches strictly to canonical allowlisted hosts (`wiki.archlinux.org`, `wiki.debian.org`, `wiki.gentoo.org`, `docs.freebsd.org`, `manpages.debian.org`), rejects `POST`/`PUT`/`DELETE`, arbitrary hostnames, query-string exfiltration payloads, and cross-domain HTTP redirects, enforces pre-flight `scrubber.Scrub(topic) == topic` DLP slug validation, confines local filesystem lookups via `filepath.EvalSymlinks` strictly inside public doc roots, caps upstream responses at 1 MiB, and performs zero outbound WAN requests whenever `strict_local_llm = true` or `offline_only = true`.
- **`cli_bridge` Subscription Isolation & Failover**: Spawns official subscription and local CLIs (**Antigravity CLI `agy --sandbox -p`** for Google AI Pro / individual OAuth `~/.gemini/antigravity-cli`, `claude`, `codex`, `ollama`, legacy workspace `gemini`) strictly under `UID ulad`, `GID ula-net` with `HOME=/var/lib/ula-net/` (`0700 ulad:ula-net`), `NormalizeCLIBridgeArgs` headless flags (`{{PROMPT}}` arg injection and separate `stdout`/`stderr` capture), and `filterCLIBridgeEnv` (stripping `GEMINI_API_KEY` / `GOOGLE_API_KEY` so OAuth takes precedence over free-tier API keys). Unwraps CLI JSON envelopes (`response`/`result`) cleanly, classifies quota/rate-limit failures as `ErrQuotaExceeded`, and chains cross-provider Vault API buckets behind `cli_bridge` via `FailoverBrain` (plus `ProviderModelBuckets` 429 rotation across `gemini-2.5-flash` → `flash-lite` → `pro` → `2.0-flash` → `2.0-flash-lite` → `gemma-3-27b-it`).
- **Fact-Cache Integrity**: `/var/lib/ula/context/{hw_static.kv,os_state.kv,prefs_and_quirks.kv}` (`0640 ulad:ula-net`) are written deterministically by `ulad` from OS probes—never writable by LLM output or `UID ula`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Prompt & Context Assembly**: Emits static-to-dynamic blocks (`Blocks 1–3` static prefix: `Core ~260 tok` → `Fact Sheet ~180 tok` → `BaseToolsCatalog` → `Block 4`: `JIT Tier B Tools` + `O(1) [ACTION_LEDGER]` with `SummarizeToolTurn` Line-1 doc-synopsis retention → `Block 5`: `Last 2 Turns + <=30-line SliceOutput/SliceToolOutput Slices`) maintaining 75–90% KV-cache prefix hits.
- **Task Artifacts (`/var/log/ula/tasks/<id>/`, `0750 ulad:ula`)**: Writes `audit.jsonl`, `session.log`, `terminal.cast`, `step-N.log` (`0640 ulad:ula`), `patches/`, and idempotent `reproduce.sh` / `reproduce.ps1` retaining unexpanded `{{ULA_SECRET:<name>}}` handles.
- **On-Demand Dual-Pipeline Streaming**: Reads the active display (`/run/ula/x11/display`, `/run/ula/display`, or `:99` fallback via dynamic `DisplayFiles`) with `BindPaths=-/tmp/.X11-unix` inside `ulad.service` and maintains independent, reference-counted FFmpeg processes per format (`mpegts` with `mpeg1video` for `/stream.ts` and `mpjpeg` with `mjpeg` for `/stream.mjpeg`, defaulting to `25` fps for MPEG-1 compatibility and `-draw_mouse 1`), terminating each format's FFmpeg process 1.5 s after its last viewer leaves (`0%` idle CPU; the delay lets a player reconnect). `Streamer.ServeHTTP` waits for the first frame chunk before writing `200 OK` and returns `HTTP 503 Service Unavailable` if capture terminates with `0` bytes.
- **Daemon Exit Codes**: `0` clean shutdown, `1` fatal runtime/socket bind error, `2` invalid `/etc/ula/config.toml`, `3` missing/insecure credential permissions, `4` required OS backend/display unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Process Isolation & IPC | Streaming & Brain Routing |
| :--- | :--- | :--- |
| **Linux** | `UID ulad`, `GID ula-net`, Unix sockets `/run/ula/*.sock`, `/var/lib/ula/secrets.vault` | `ffmpeg -f x11grab -draw_mouse 1` on `:99` + 4 `BrainBackend` transports |
| **FreeBSD / OpenBSD** | `_ulad` service user, `rc.d` daemon, Unix sockets `/var/run/ula/*.sock` | `ffmpeg -f x11grab -draw_mouse 1` on `:99` + `pf` egress rules |
| **macOS** | `_ulad` `launchd` daemon, Unix sockets `/var/run/ula/*.sock`, Keychain/vault FD | `ffmpeg -f x11grab -draw_mouse 1` on XQuartz/`:99` (optional Aqua VNC / ScreenCaptureKit fallback) |
| **Windows** | Non-admin service / `ulad` account, ACL-restricted Named Pipes (`\\.\pipe\ula-*`) | `ffmpeg -f gdigrab` or loopback Child RDP MPEG-TS bridge |

## 8. Verification & Security Test Cases

1. **UID/Memory Isolation Test**: Attempt `gdb -p $(pidof ulad)` or `cat /proc/$(pidof ulad)/mem` as `UID ula`; verify `EPERM` (`Operation not permitted`).
2. **Zero-Idle-CPU & HTTP `503` Stream Test**: Start `ulad` with `:99` active and confirm `pgrep ffmpeg` returns empty; open `curl -s http://127.0.0.1:8420/stream.ts | head -c 65536`, verify `ffmpeg` runs with `-draw_mouse 1`, then close connection and confirm `ffmpeg` exits within 2 s. Separately, verify `Streamer.ServeHTTP` returns `HTTP 503` when capture terminates with `0` bytes (`TestStreamerServeHTTPReturns503WhenCaptureFails`).
3. **DLP Scrubbing & Quota Sleep Test**: Inject a synthetic vault secret into a simulated `step-N.log` buffer and mock HTTP `429` from `BrainBackend`; verify the secret is replaced with `{{ULA_SECRET:<name>}}` before prompt serialization and task state checkpoints cleanly until reset.
