# System Specification: Deployment Targets (`install.sh`, Prepackaged ISOs & Docker)

> **Scope**: Specification for the three project deliverables defined in [ARCHITECTURE.md §9](../../../ARCHITECTURE.md#L452-L471): automated GitHub setup scripts, bootable Live/Install Linux ISOs, and containerized edge-case images.

---

## 1. Deliverable #1 — Distro-Detecting Repository Installer (`install.sh` / `install.ps1`)

### Linux / BSD (`install.sh`, POSIX `sh`)
- **Supported Targets**: Debian / Ubuntu / Kali (`apt-get`/`dpkg`) and Arch / Artix / Manjaro (`pacman`/`makepkg`) in Phase 1; Alpine (`apk`), Void (`xbps`), Fedora (`dnf`), FreeBSD (`pkg`), OpenBSD (`pkg_add`) via PAL detection (`/etc/os-release`, `uname -s`).
- **Execution Sequence (Idempotent)**:
  1. Verify `euid == 0` and detect OS/distro, init system (`systemd` / `OpenRC` / `runit` / `rc.d`), and CPU architecture (`x86_64`, `i686`, `armv7l`, `aarch64`, `riscv64`).
  2. Provision system users & groups: `ulad` (primary group `ula-net`, locked shell), `ula` (primary group `ula`; added strictly to `rfkill`, never `video`/`audio`/`render`), and `ula-operator`, `ula-uinput`.
  3. Install minimal runtime dependencies (`xvfb`, `i3-wm`, `i3status`, `xterm`, `tmux`, `x11vnc`, `xdotool`, `xwit`, `x11-xserver-utils`, `wmctrl`, `ffmpeg`, `tesseract-ocr`, `at-spi2-core`, `git`, `nftables`, `acl`).
  4. Install `/usr/local/sbin/ulad`, `/usr/local/bin/ula`, and `/usr/local/libexec/ula/*` with exact `0750 root:ula` and `2750` + `setfacl -m u:ula:rx` permissions, and apply exact `setcap` bits.
  5. Deploy `/etc/ula/config.toml`, initialize `/var/lib/ula/secrets.vault` (`0600 ulad`; a legacy `/etc/ula/secrets.vault` is merged in and removed), `/var/lib/ula/config-history.git`, `ula-tierc-broker.service` (replacing the legacy `/etc/sudoers.d/90-ula`, which is removed; previously verified via `visudo -c`), `/etc/polkit-1/rules.d/90-ula.rules`, `/etc/udev/rules.d/90-ula.rules` (`udevadm control --reload-rules`), and `nftables` worker egress rules.
  6. Enable and start `ula-worker.slice`, `ula-worker.service` (which owns `ula-x11-session` `:99` under `/run/ula/x11`), `/etc/tmpfiles.d/ula.conf`, and `ulad.service`, then compile initial `hw_static.kv` & `os_state.kv`.
- **Windows (`install.ps1`) & macOS (`install-macos.sh`)**: Provisions hidden/local `ula` user, installs `ulad` & `ulad-svc.exe` / `launchd` XPC helpers, initializes DPAPI/Keychain vault, configures Mode W1/W2/M1/M2 virtual display, and installs WFP/PF egress rules.

## 2. Deliverable #2 — Prepackaged Linux Live / Install ISOs (`archiso` & `live-build`)

- **Profiles**:
  - `deploy/iso/archiso/` — Minimal Arch Linux Live/Install ISO (`i686` / `x86_64`).
  - `deploy/iso/debian-live/` — Debian `live-build` ISO (`amd64` / `i386` for legacy DDR2/DDR3/BIOS systems).
- **Prepackaged Contents**:
  - Full 41-binary UNIX toolbelt (`ulad` / `ula-worker` / `ula-tierc-broker` / `ula` + 37 Tier A/B/C helpers) pre-installed and active on boot.
  - Offline kernel headers, DKMS toolchain (`gcc`, `make`, `dkms`, `linux-headers`), `linux-firmware` blobs, and offline snapshots of `man-pages`, Arch Wiki (`arch-wiki-docs`), and Debian Wiki caches so `ula` can diagnose hardware and repair drivers even **without an internet connection**.
  - Optional local quantized LLM sidecar (`llama-server` + small 1.5B–3B GGUF model) or auto-discovery of a LAN inference server (`local_lan`), plus `127.0.0.1:8420` Web UI & `:5900` VNC / `/stream.ts` available from first boot.

## 3. Deliverable #3 — Container Image (`Dockerfile`, `docker-compose.yml` & Auto-Rebuild Watcher)

- **Base Image**: Multi-stage `golang:1.22-bookworm` builder -> `debian:bookworm-slim` runtime (plus `.dockerignore` and Alpine multi-arch support in Phase 2).
- **Pre-Wired Stack & Host-Mode Networking**: Runs `Xvfb :99` (or `127.0.0.1:99` fallback) + `i3-wm` + `tmux` + `xterm` + `ula-x11-panel.py` (`python3-tk`) + `x11vnc` + `ulad`, configured with `network_mode: host`, build `network: host`, and `shm_size: "256m"` in `deploy/docker/docker-compose.yml` so restrictive host firewalls (e.g., nftables blocking Docker bridge forwarding) do not drop traffic to `127.0.0.1:8420` (Web UI + `/stream.ts` + `/stream.mjpeg`) or `127.0.0.1:5900` (VNC).
- **Auto-Rebuild & Watch Automation**: `scripts/watch-poc.sh` (`make sync`, `make watch`, `make watch-test`, `make docker-up`) computes a SHA-256 fingerprint across source/config/scripts/Dockerfile paths and rebuilds helpers, Go binaries, tests, and containers when changes occur; `docker-compose.yml` also configures `develop.watch` (`make docker-watch`).
- **Capabilities & Security Note**: Standard unprivileged container supports Tier A (`dlopen` X11 + `/run/ula/display`), `ulad` DLP/quota/provider routing, and mock/containerized package workflows (`cap_add: SYSLOG, NET_RAW, NET_ADMIN, SYS_RAWIO` enabled in `docker-compose.yml`); full Tier B `Landlock`/`udev` kernel helpers and Tier C `ula-kmod` target bare-metal/VM hosts (Deliverables #1 and #2).

## 4. Verification Checklist

1. Fresh Debian 12/Kali and Arch VM `install.sh` smoke test (`ula status`, `vlc http://<ip>:8420/stream.ts`, `visudo -c`, `getcap /usr/local/libexec/ula/*`).
2. ISO boot verification in QEMU (`-m 512M` legacy BIOS and UEFI) confirming `Xvfb :99`, `ulad`, and offline `ula-doc` work with zero network attached.
3. `docker compose up` health check verifying Web UI `:8420` and `/stream.ts` render `:99` with `-draw_mouse 1`.
