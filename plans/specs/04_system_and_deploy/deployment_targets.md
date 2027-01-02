# System Specification: Deployment Targets (`install.sh`, Prepackaged ISOs & Docker)

> **Scope**: Specification for the three project deliverables defined in [ARCHITECTURE.md §9](../../../ARCHITECTURE.md#9-deployment): automated GitHub setup scripts, bootable Live/Install Linux ISOs, and containerized edge-case images.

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

## 2. Deliverable #2 — Bootable Rescue Images

| Profile | Status |
| :--- | :--- |
| `deploy/iso/debian-live/`: Debian 13, `amd64`, BIOS, UEFI and Secure Boot (`live-build`) | Built by `make iso-debian`, tested with `boot-test.py` |
| `deploy/iso/archiso/`: Arch Linux, `x86_64` | Planned |
| `i386` images | Open: Debian 13 has no `i386` kernel any more |

Nothing is published: a release is the operator's decision. User guide: [rescue-image.md](../../../docs/getting-started/rescue-image.md).

### 2.1 Security decisions

| Question | Decision | Reason |
| :--- | :--- | :--- |
| Who is the operator? | Whoever sits at the computer: every console logs in as `rescue`, in `ula-operator`, with `sudo` without a password | They could read and change the disks with any other stick anyway |
| Passwords | `rescue` and `root` are locked. Debian Live's own user with the known password `live` is not created | `UID ula` could otherwise use `su` to become the operator, and then root |
| Network | No SSH server; Web UI and VNC on loopback, as in every installation | No password protects the image |
| Disks at boot | Not written to, not mounted, no swap, no RAID or LVM start, no background checks. Crash records stay in the firmware (`systemd-pstore` is masked) | The disk may be failing, or be evidence |
| Looking for the boot medium | Only ISO 9660 is mounted (`9999-ula-media.sh`) | `live-boot` tries every file system on every disk, and a read-only mount replays the journal, which writes |
| Repairs and copies | The same helpers, approval rules and defaults (`tier_c_all`) as an installation | A rescue system is no reason to ask less |
| Secrets | None in the image, unless the operator builds in a profile (§2.2): the build stops if it finds a key, token, machine ID or vault entry. At run time they exist only in RAM | Every copy of the image is the same |
| Persistence | None | A vault on a stick would need encryption and a passphrase first |

squashfs does not store ACLs. The build saves those that the package set, and `ula-rescue-acl.service` restores them before ULA starts, so the rules stay in `scripts/install.sh` alone.

### 2.2 Profiles

A profile is a folder with network connections, certificates, vault secrets, ULA's configuration and basic settings ([format](../../../docs/getting-started/rescue-image.md#prepare-it-for-your-own-place)). `scripts/ula-rescue-profile` checks it at build time and loads it in the running image, so the format is described in one program. A file or setting it does not know is an error.

- **Encrypted with `age` and a passphrase** (scrypt, authenticated). It is loaded only when the operator types the passphrase on a console; nothing waits for it. `--unencrypted` must be asked for, and the build warns.
- Only root can read either form in the running image, and secrets reach `ulad` on standard input. The unpacked copy is in a `0700` folder in RAM and is deleted after loading.
- The model is set with a systemd drop-in in `/run`. An HTTP proxy is not supported, because `ulad` would use it only for the model.
- `ula-rescue-profile export` saves the settings of a running system in the same format, and `import` loads such a file without a new image ([spec](rescue_profile_export.md)).

### 2.3 Dashboard on the screen

`ula-rescue-dashboard` shows the Web UI with Firefox ESR in `cage`, which gives one program the whole screen. It is part of every image, but nothing starts it except the person at the console.

- **The login token is never in an argument, an environment variable or a loopback request that `UID ula` could see.** `ula` can read the arguments of all processes, and with the token it could approve its own requests. The program writes the token to a `0700` folder in `/run/user`; `ula-rescue.cfg` reads it inside Firefox, sets the cookie and deletes the file.
- **Only the dashboard.** A policy blocks every other address, and all other traffic goes to a proxy that does not exist, also that of Firefox's own services (`network.proxy.allow_bypass`).
- It runs as `rescue`, draws with the processor, so that a broken graphics card matters less, and keeps its files in RAM until it is closed.
- It refuses to start with less than 700 MB of available memory: without swap, the kernel could otherwise stop a running repair.

### 2.4 Not in the image

- Kernel headers, DKMS and offline wiki snapshots: ULA cannot repair an installed system from outside yet (no helper works on a mounted root), and packages would only be installed in RAM.
- A local LLM: too large for the default image. `local_lan` finds a model server on the network.
- A desktop.

## 3. Deliverable #3 — Container Image (`Dockerfile`, `docker-compose.yml` & Auto-Rebuild Watcher)

- **Base Image**: Multi-stage `golang:1.22-bookworm` builder -> `debian:bookworm-slim` runtime (plus `.dockerignore` and Alpine multi-arch support in Phase 2).
- **Pre-Wired Stack & Host-Mode Networking**: Runs `Xvfb :99` (or `127.0.0.1:99` fallback) + `i3-wm` + `tmux` + `xterm` + `ula-x11-panel.py` (`python3-tk`) + `x11vnc` + `ulad`, configured with `network_mode: host`, build `network: host`, and `shm_size: "256m"` in `deploy/docker/docker-compose.yml` so restrictive host firewalls (e.g., nftables blocking Docker bridge forwarding) do not drop traffic to `127.0.0.1:8420` (Web UI + `/stream.ts` + `/stream.mjpeg`) or `127.0.0.1:5900` (VNC).
- **Auto-Rebuild & Watch Automation**: `scripts/watch-poc.sh` (`make sync`, `make watch`, `make watch-test`, `make docker-up`) computes a SHA-256 fingerprint across source/config/scripts/Dockerfile paths and rebuilds helpers, Go binaries, tests, and containers when changes occur; `docker-compose.yml` also configures `develop.watch` (`make docker-watch`).
- **Capabilities & Security Note**: Standard unprivileged container supports Tier A (`dlopen` X11 + `/run/ula/display`), `ulad` DLP/quota/provider routing, and mock/containerized package workflows (`cap_add: SYSLOG, NET_RAW, NET_ADMIN, SYS_RAWIO` enabled in `docker-compose.yml`); full Tier B `Landlock`/`udev` kernel helpers and Tier C `ula-kmod` target bare-metal/VM hosts (Deliverables #1 and #2).

## 4. Verification Checklist

1. Fresh Debian 12/Kali and Arch VM `install.sh` smoke test (`ula status`, `vlc http://<ip>:8420/stream.ts`, `visudo -c`, `getcap /usr/local/libexec/ula/*`).
2. `deploy/iso/debian-live/boot-test.py IMAGE WORK-DIR` boots the image in QEMU without a network, next to disks with an unclean file system, swap, RAID and LVM. ULA and `ula doctor` must pass, and the disks must be unchanged byte for byte. It also opens the dashboard on the screen, and checks the login, the connections and that `UID ula` cannot see the token. BIOS, UEFI and Secure Boot start from the boot menu.
3. `docker compose up` health check verifying Web UI `:8420` and `/stream.ts` render `:99` with `-draw_mouse 1`.
