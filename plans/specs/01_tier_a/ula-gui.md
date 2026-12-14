# Binary Specification: `ula-gui` (Human-Kinematics Mouse & GUI Input Driver)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-gui` |
| **Privilege Tier** | **Tier A — Unprivileged** *(escalates to Tier B `ula-uinput` only for Layer 3 anti-XTEST fallback)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Translates `ula-see` numbered widget/OCR/SoM target IDs (or fallback coordinates) and keyboard/layout commands into human-realistic pointer trajectories and window actions strictly on `DISPLAY=:99`, logging semantic intent into `reproduce.sh` / `reproduce.ps1` and triggering post-action `ula-see --diff` verification.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula`; dynamically loads `libX11.so.6` and `libXtst.so.6` via `dlopen()` (`-ldl`) **before** Landlock/`seccomp-bpf` lockdown, then connects in-process strictly to `:99` or loopback `127.0.0.1:99` (or triggers `/usr/local/libexec/ula/ula-uinput` when Layer 3 kernel injection is required).
- **Startup Hardening**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on startup and initializes Landlock ABI v1–v3 + `seccomp-bpf`.
- **Landlock LSM**: Permits RO/RW strictly on `/run/ula/Xauthority`, `/tmp/.X11-unix`, `/run/ula/ula-see-cache.json`, `/dev/uinput`, and system shared libraries needed for pre-loaded X11 calls.
- **`seccomp-bpf` Policy**: Blocks `execve`/`execveat`; allows `AF_UNIX` sockets only (plus loopback `AF_INET` strictly when `DISPLAY=127.0.0.1:99` fallback is active), and blocks `AF_INET6`/`AF_NETLINK`.

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2026-12-14):** `click`/`double-click`/`right-click`/`hover` on `#<id>` or coordinates, `move`, `type` and `key` via XTest (pointer also via `XWarpPointer`) are implemented, plus `--dry-run` (`GUI_DRYRUN`). `drag`, `scroll`, `layout`, `mode`, `focus` and the `ula-uinput` layer are not yet: they exit `4`. Without a display every action exits `4`; `type` exits `1` if characters have no key on the keymap.

```text
ula-gui click #<id> [--button left|middle|right]
ula-gui double-click #<id> | right-click #<id> | hover #<id>
ula-gui drag #<id> --dx <int> --dy <int>
ula-gui scroll #<id> --down <1..20> | --up <1..20>
ula-gui move <x> <y> | click <x> <y> [--button left|middle|right]
ula-gui type "<text>" | key "<keysym|Mod+d|Mod+Return>"
ula-gui layout "<keymap>" | mode "<w>x<h>" | focus "<window-id>"
```

- **Human-Kinematics Pointer Engine (Never Linear or Constant Speed)**:
  - **Target Landing**: Picks a randomized coordinate inside the safe inner `60%` of the target widget's bounding box `(x, y, w, h)`.
  - **Curved Path (`60–120 Hz`)**: Synthesizes a **Cubic Bézier / WindMouse** curve using two perpendicular off-axis control points `P1, P2` (`5–15%` of chord distance $D$), physiological micro-jitter (`±1–2 px`), and subtle overshoot + settle when $D > 300\text{ px}$.
  - **Fitts's Law Duration**: Computes travel duration $T = a + b \log_2(1 + D / W)$ (typically `120–450 ms` with small Gaussian variance).
  - **Minimum-Jerk Velocity Curve**: Evaluates position along the curve using $s(t) = 10(t/T)^3 - 15(t/T)^4 + 6(t/T)^5$ ($0 \le t \le T$)—accelerating smoothly from rest, peaking near midpoint, and decelerating onto target.
  - **Click Cadence**: `15–35 ms` pre-click settle, then `45–90 ms` hold between `mousedown` and `mouseup`.
- **3-Layer Injection Escalation**:
  1. **Layer 1 (`XTEST` via `dlopen` `XTestFakeMotionEvent`/`XTestFakeButtonEvent`/`XTestFakeKeyEvent`)** on `:99` / `127.0.0.1:99` (default for GTK/Qt/Tk/Electron).
  2. **Layer 2 (`XWarpPointer`)** along each curved spline point (for legacy Motif/FLTK/Java GUIs needing `MotionNotify`/`EnterNotify` or when `XTEST` is absent).
  3. **Layer 3 (`ula-uinput curve-move`)** via Tier B `/dev/uinput` (`ID_SEAT=seat-ula`) if the target window ignores X11 synthetic input.

## 5. Hardcoded Safety Denylists & Boundaries

- **Display Lock**: Accepts strictly `:99` or loopback `127.0.0.1:99` (`/run/ula/display`); rejects any attempt to target `:0`, `:1`, or Wayland displays.
- **No Secret Leakage**: Never types plaintext secrets unless passed an explicit authorized vault handle resolved securely inside a non-echoed context; `reproduce.sh` records semantic widget intent (`ula-gui click "Apply"`), never raw passwords.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `GUI_OK action=click target=#1("Apply") pos=(457,321) duration_ms=218 layer=XTEST diff=true(3.8%)`
- **Exit Codes**: `0` action succeeded, `1` target ID missing/unclickable, `2` invalid arguments or coordinates out of screen bounds, `3` attempted access outside `:99`, `4` `:99` display or `xdotool` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Human-Kinematics Curved Injection Backend |
| :--- | :--- |
| **Linux / BSD** | `:99` `XTEST` (`xdotool`) → `XWarpPointer` / `xwit` → Tier B `ula-uinput` (`seat-ula`) |
| **macOS** | `:99` XQuartz (`XTEST` / `XWarpPointer` + `i3-msg`), or `CGEventPost` (`cliclick`) in optional Aqua session |
| **Windows** | Loopback Child RDP input channel (W1) or thread-attached `SendInput` / `PostMessage` on `WinSta0\UlaDesktop` (W2) |

## 8. Verification & Security Test Cases

1. **Curved Trajectory & Velocity Test**: Log intermediate cursor coordinates during `ula-gui move 900 500` from `(100, 100)`; verify points deviate off the straight chord (`max_perp_dev > 10 px`), step timestamps follow a bell-shaped speed curve, and total duration scales via Fitts's Law.
2. **Seat-Zero Isolation Test**: Run `ula-gui click 300 300` while monitoring human `seat0` X11/Wayland pointer coordinates; verify `seat0` cursor never moves.
3. **3-Layer Escalation Test**: Run against a test window ignoring `XTEST`; confirm `ula-gui` falls back through `XWarpPointer` to `ula-uinput curve-move` on `seat-ula`.
