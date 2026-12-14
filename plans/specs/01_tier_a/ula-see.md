# Binary Specification: `ula-see` (4-Tier Virtual Display Perception Helper)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-see` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Implements `ula`'s 4-tier progressive display perception pipeline strictly over `ula`'s isolated virtual display (`DISPLAY=:99`) and private AT-SPI2 bus—enabling both **text-only** and **vision-capable** LLMs to inspect windows, widget trees, `tmux` TUI buffers, OCR text bounding boxes, and Set-of-Mark snapshots without high token waste.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula`; dynamically loads `libX11.so.6` via `dlopen()` (`-ldl`) **before** Landlock/`seccomp-bpf` lockdown to run `XQueryTree`, `XFetchName`, `XGetGeometry`, and `XTranslateCoordinates` in-process with zero `execve` subprocesses.
- **Startup Hardening**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on startup and initializes Landlock ABI v1–v3 + `seccomp-bpf`.
- **Landlock LSM**: Permits access strictly on `/run/ula/` (`/run/ula/Xauthority`, `/run/ula/ula-see-cache.json`, `/run/ula/tmux-pane.txt`, `/run/ula/panel-events.log`), `/tmp/.X11-unix`, `/var/log/ula/tasks/<current-task-id>/` *(RO)*, and RO `/usr/share/tesseract-ocr/`.
- **`seccomp-bpf` Policy**: Blocks `execve`/`execveat`; allows `AF_UNIX` (for X11 `:99`, `i3` IPC, `tmux`, and private AT-SPI2), plus loopback `AF_INET` strictly when `DISPLAY=127.0.0.1:99` fallback is active; blocks `AF_INET6`/`AF_NETLINK`.

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2026-12-14):** `--tree` (live X11 window list) and `--pane` (tmux capture written by the worker) are implemented. `--widgets` and `--diff` only report what an app publishes (today the demo control panel's widget cache and event log, with `source=` and `age_s=`). `--ocr`, `--som` and AT-SPI widget discovery are Phase 3. Anything without real data exits `4` (`UNAVAILABLE`); there are no built-in fallback screens.

```text
ula-see --tree [--json]
ula-see --widgets [--win <id>] [--max-nodes 120]
ula-see --pane [--lines 60]
ula-see --ocr [--win <id>] [--lang eng]
ula-see --som [--win <id>] [--out <task-scratch-webp>]
ula-see --diff [--since <prev-hash>]
```

- **Hardcoded Target Validation**: Accepts only `:99` or loopback `127.0.0.1:99` (reading `/run/ula/display` fallback when needed); rejects `--display` or `DISPLAY` values targeting `:0`, `:1`, or Wayland displays.

## 5. Hardcoded Safety Denylists & Boundaries

- **Session Isolation**: Never attaches to human `:0`, `:1`, `wayland-0`, or the operator's D-Bus session socket.
- **Password Widget Masking**: Any widget reporting `ATSPI_ROLE_PASSWORD_TEXT` or `ATSPI_STATE_SENSITIVE` (or Win32/macOS password-field attributes) is black-boxed in `--som`/`--ocr` captures and replaced with `[MASKED_SECRET_FIELD]` in `--widgets` output.
- **Layer 3 DLP**: All extracted window titles, AT-SPI2 labels, `tmux` cells, and OCR text pass through `ulad`'s Pre-Flight DLP Scrubber before entering LLM context.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Widget/OCR Micro-Grammar**: `[#1 Button "Apply" (420,310 80x28) clickable]`, giving `ula-gui click #1` exact coordinates.
- **`--diff` Output**: `DIFF changed=true pixels_delta=4.2% active_win="pavucontrol"`.
- **Exit Codes**: `0` OK, `1` capture/OCR failure, `2` invalid flags, `3` attempted `:0`/human display access blocked, `4` `:99` / AT-SPI2 / `tesseract` missing.
- Read-only perception tool; never emits entries into `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Tier 1 (`--tree`) | Tier 2 (`--widgets`) | Tier 3 (`--pane`/`--ocr`) | Tier 4 (`--som`/`--diff`) |
| :--- | :--- | :--- | :--- | :--- |
| **Linux / BSD** | `i3-msg -t get_tree`, `xwininfo`, `xprop` on `:99` | Private AT-SPI2 (`org.a11y.atspi`) | `tmux capture-pane` + `tesseract --psm 11` | `import`/`xwd` -> cropped WebP + perceptual diff |
| **macOS** | `:99` XQuartz `i3-msg`/`xwininfo` (or `CGWindowListCopyWindowInfo`) | AT-SPI2 on `:99` (or `AXUIElement` Accessibility API) | `tmux` + `tesseract` / Vision OCR | `import`/`xwd` -> cropped WebP (or ScreenCaptureKit) |
| **Windows** | `EnumWindows` on Child RDP / `WinSta0\UlaDesktop` | Win32 `UIAutomation` (`IUIAutomation`) | ConPTY / `tmux` + OCR | `PrintWindow` / WGC -> SoM WebP |

## 8. Verification & Security Test Cases

1. **Human Display Rejection Test**: Run `DISPLAY=:0 ula-see --tree` as `UID ula`; verify `:0` is ignored/rejected and exit code is `3` or only `:99` is queried.
2. **Password Field Masking Test**: Open a GTK password dialog on `:99` with `testpass123`; verify `ula-see --widgets` emits `[MASKED_SECRET_FIELD]` and `ula-see --ocr` / `--som` blacks out the input box.
3. **4-Tier Functional Test**: Launch `alsamixer` and `pavucontrol` on `:99`; confirm `--pane` outputs TUI dB bars and `--widgets` emits numbered clickable IDs.
