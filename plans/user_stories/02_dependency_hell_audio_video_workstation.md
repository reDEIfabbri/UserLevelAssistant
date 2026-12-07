# User Story 2: Solving Dependency Hell & Configuring GUI/TUI Mixers on `:99`

- **Persona**: Musician / Linux desktop user setting up low-latency audio & video routing on an older Arch or Debian machine while actively using the computer for something else.
- **Core Capabilities Showcased**: Dependency conflict resolution (`apt-get -s` / `pacman -Sp` + `optdepends`), Virtual Display `:99`, 4-tier `ula-see` screen perception, seat-isolated `ula-uinput`, and zero-idle-CPU VLC monitoring.

---

## Plain-English Story (For Everyone)

Maya wants her older studio PC configured with low-latency audio routing, custom JACK/PipeWire settings, and a legacy visual equalizer utility whose settings only exist inside a graphical window and a terminal menu. In the past, trying to install conflicting audio packages caused "dependency hell" that broke her desktop sound completely—and she doesn't want an AI taking over her mouse and keyboard while she is editing documents.

With `ula`:
1. Maya asks `ula` to install and wire up the audio stack and configure the graphical mixer profile, then keeps working normally on her own screen.
2. Behind the scenes, `ula` simulates every package change *before* touching the system so nothing breaks—even spotting optional add-on packages that fix missing codecs without removing her existing apps.
3. When the graphical mixer opens, it appears inside `ula`'s **own invisible TV screen (`:99`)**—never moving Maya's real mouse cursor or stealing keyboard focus.
4. Maya opens VLC (`http://localhost:8420/stream.ts`) on a corner of her monitor and watches `ula` navigate both the terminal menu and the graphical slider UI cleanly, then closes VLC when satisfied.

---

## Senior Engineer Technical Trace

### 1. Dry-Run Dependency Resolution & Tier B Audio/USB/RT Diagnostics (`Tier A → Tier B → Tier C`)
- Running under `UID ula` (`ula-worker.slice`), `ula` runs unprivileged `apt-cache depends`/`rdepends` + `apt-get -s` (or `pacman -Si`/`pactree`/`pacman -Sp` on Arch) to inspect conflicting PulseAudio vs. PipeWire meta-packages and `optdepends` (`pipewire-jack`, `realtime-privileges`).
- `ula-pkg-install` enforces the internal dry-run cascade check (aborting if a package plan tries to remove core desktop/audio dependencies) and snaps `/etc` via `ula-etc-snapshot` before installing.
- **Tier B Zero-Root Audio & Peripheral Probing**:
  - `ula-proc-diag --locks /dev/snd/pcmC0D0p` reveals if an orphaned process holds an exclusive ALSA hardware lock without touching `/proc/*/mem`.
  - `ula-usb-ctl autosuspend 1-4 on` disables buggy USB autosuspend on an external studio USB audio DAC (while hard-blocking USB HID keyboards/mice), `ula-rt-test latency-probe --prio 70` verifies `SCHED_FIFO` IRQ latency (`rtprio <= 80`), `ula-svc restart pipewire` + `ula-journal --unit pipewire` verify daemon startup cleanly, and `ula-input-diag` can inspect MIDI/control-surface HID descriptors with `seccomp-bpf` blocking `read(2)` so keylogging is impossible.

### 2. Event-Driven JIT Tool Injection & `ula-see` Screen Perception
- The moment `pavucontrol` / `qjackctl` or `alsamixer` launches inside `Xvfb :99` (`1280x720x16` + `i3wm`), `i3-msg -t subscribe '[ "window" ]'` notifies `ulad`, which injects `ula-see` and `ula-gui` signatures into Block 3 of the prompt (saving tokens until GUI interaction is actually needed):
  - **TUI (`alsamixer`)**: `ula-see --pane` runs `tmux -S /run/ula/tmux.sock capture-pane -p -e`, reading the exact dB bars and muted `[MM]` channel flags in pure text without taking a screenshot.
  - **Standard GTK/Qt GUI (`pavucontrol`)**: `ula-see --widgets` queries `ula`'s isolated AT-SPI2 bus and hands even a **text-only** LLM a compact numbered DOM (`[#1 Tab "Configuration"]`, `[#2 ComboBox "Pro Audio"]`), allowing deterministic `ula-gui click #2` actions logged semantically to `reproduce.sh`.
  - **Legacy Custom-Drawn X11 Tool (no AT-SPI2)**: Falls back to `ula-see --ocr` (window-cropped `tesseract --psm 11` TSV bounding boxes) or `ula-see --som` (Set-of-Mark `[1]`, `[2]` overlay snapshot for vision-capable `BrainBackend` models) + `--diff` perceptual verification after each click.

### 3. Human-Kinematics Mouse Control, Seat-Isolated `ula-uinput` & On-Demand VLC Streaming
- Instead of teleporting or moving in a straight robotic line, `ula-gui` moves the visible X11 cursor (`xsetroot -cursor_name left_ptr`) across `:99` along a **Cubic Bézier / WindMouse curved path** modulated by **Fitts's Law duration and a minimum-jerk bell-shaped velocity curve** (`60–120 Hz`), targeting a slightly randomized point inside each mixer button/slider and verifying the drag via `ula-see --diff`.
- `ula-gui` drives standard GTK/Qt tools via `xdotool` (`XTEST`), legacy Motif/Tk tools via `XWarpPointer` / `xwit`, and—if an older audio utility ignores synthetic X11 events—falls back to **Tier B `ula-uinput curve-move`** (`2750 root:ula-uinput` + ACL `u:ula:rx`, hardcoded `ffff:0099` tagged `ID_SEAT=seat-ula` and `LIBINPUT_IGNORE_DEVICE=1`), ensuring `seat0` (Maya's physical keyboard/mouse) never receives synthetic events and `UID ula` can never read `/dev/input/event*`.
- While Maya watches `http://localhost:8420/stream.ts` in VLC, `ulad` streams `ffmpeg -f x11grab -draw_mouse 1 -r 10 -i :99` so she sees the natural curved cursor drags smoothly; the instant she closes VLC, `ulad` terminates FFmpeg (`0%` encoding CPU idle).
