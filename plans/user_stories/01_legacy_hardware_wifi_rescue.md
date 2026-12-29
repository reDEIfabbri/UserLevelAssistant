# User Story 1: Reviving Wi-Fi on an Older DDR3 PC (Kali Kernel 7+ & Intel AX200)

- **Persona**: Technician / Tinkerer deploying a bleeding-edge Linux distro onto older 64-bit DDR3 hardware before moving it away from the router.
- **Core Capabilities Showcased**: Hardware/driver diagnostics, Tier A → Tier B → Tier C least privilege, Kernel & PCIe ASPM quirk handling, Blind Secret Injection, and Reusable Recipe Export (`reproduce.sh`).

---

## Plain-English Story (For Everyone)

Alex installs the newest Kali Linux onto a reliable older DDR3 desktop PC for a workshop project. Since the workshop has no Ethernet wall jack, Alex plugs in a modern Intel AX200 Wi-Fi + Bluetooth PCIe card. During setup with an Ethernet cable temporarily attached, Bluetooth shows up—**but Wi-Fi doesn't work at all**, because the bleeding-edge Linux kernel removed or changed the exact driver/firmware setup this older motherboard + new Wi-Fi card needs.

Instead of spending an evening Googling obscure error codes and risking breaking the fresh system:
1. Alex puts the workshop Wi-Fi password into `ula`'s locked safe (`sudo ula secret set wifi_psk`)—knowing the AI will never see the actual password.
2. Alex types one sentence: *"Bluetooth works on my Intel AX200 card, but Wi-Fi doesn't. Fix Wi-Fi, connect it to `MyWorkshopNet` using the `wifi_psk` label, and make sure it works after reboot without Ethernet."*
3. Alex walks away (or casually watches progress in VLC). `ula` discovers why Bluetooth worked while Wi-Fi failed, installs the missing firmware and PCIe motherboard stability tweak without asking for a password, tests the Wi-Fi link while Ethernet is still safely connected, and hands Alex a clean log plus a 1-click setup script (`fix-ddr3-ax200.sh`) for future machines.

---

## Senior Engineer Technical Trace

### 0. Delegation & Fact-Cache Advantage (0 Discovery Turns)
```sh
sudo ula secret set wifi_psk
ula ask "Intel AX200 PCIe on DDR3 + Kali kernel 7+. BT works, Wi-Fi fails. Connect to 'MyWorkshopNet' using {{ULA_SECRET:wifi_psk}} and persist across reboot."
```
- `ulad` (`UID ulad`, `GID ula-net`) starts the prompt with `/var/lib/ula/context/hw_static.kv` & `os_state.kv` already populated (`PCI=[8086:2723(drv=none)] USB=[8086:0029(BT,drv=btusb)] KERN=7.0.0`), so the AI spends **0 turns** on `uname`/`lspci` and immediately spots the bus split (USB BT vs. PCIe Wi-Fi).

### 1. Tier A & Tier B Diagnostics (Zero `UID 0`)
- **Tier A (`rfkill` group `/dev/rfkill` + `ula-doc`)**: Verifies no soft/hard block and pulls only the `OPTIONS/FIRMWARE` slice of `man iwlwifi` and the Debian/Kali `iwlwifi` wiki page over `AF_UNIX /run/ula/doc-proxy.sock` (~60-token TOC + 30-line excerpt).
- **Tier B Hardware, Clock & Ring Buffer (`ula-time-ctl`, `ula-dmesg`, `ula-dmi-acpi`, `ula-pci-diag`, `ula-bt-ctl`, `ula-proc-diag` — all Landlock/`seccomp`-confined)**:
  - `ula-time-ctl --rtc-status` spots a dead CMOS CR2032 battery (booted at `2009-01-01`, which would break `apt` GPG signatures) and steps the system clock forward to NTP time while refusing backward time shifts.
  - `ula-dmesg --level=err,warn` reveals `Direct firmware load for iwlwifi-cc-a0-77.ucode failed (-2)` and `CSR_GP_CNTRL 0xffffffff` (DDR3 PCIe 2.0 root bridge choking on ASPM L1 power-saving).
  - `ula-dmi-acpi --dmi`, `ula-dmi-acpi --gpe` and `ula-pci-diag --device 0000:03:00.0` inspect SMBIOS/ACPI quirks and `/sys/bus/pci/devices/0000:03:00.0/config` (`O_RDONLY`) to confirm L1 ASPM state faults while stripping serial/UUID identifiers.
  - `ula-bt-ctl info hci0` verifies the USB Bluetooth controller health/firmware (with ACL/HID payload packets filtered in-kernel); if a package lock stalls, `ula-proc-diag --locks /var/lib/dpkg/lock-frontend` identifies the holding PID without `SYS_ptrace`.

### 2. Tier C Audited Repairs (`UID 0`, Inheriting `ula-worker.slice`)
- **`ula-etc-patch`**: Snapshots `/etc` via `ula-etc-snapshot` (`/var/lib/ula/config-history.git`), enables `non-free-firmware` in `/etc/apt/sources.list`, and writes `/etc/modprobe.d/iwlwifi-ax200.conf` (`options iwlwifi power_save=0`, `options iwlmvm power_scheme=1`).
- **`ula-pkg-install` / `ula-fw-install`**: Runs `apt-get -s` dry-run validation (guaranteeing essential packages and the active kernel are untouched), installs `firmware-iwlwifi` (or, if the packaged firmware is too old, installs a newer `.ucode` fetched with `ula-fetch` into `/lib/firmware/updates/` after the operator approves it with its provenance and pinned SHA-256, then `update-initramfs -u`, or adds a secondary LTS fallback kernel alongside Kernel 7+ if needed).

### 3. Live Verification, Service Checks & Blind Secret Injection
- **Tier B Reload, Scan & Journal/Service Check (Zero `UID 0`)**: `ula-kmod reload iwlwifi power_save=0` → `ula-svc restart NetworkManager` → `ula-journal --unit NetworkManager --lines 30` (excludes `authpriv`/`sshd`/human logs) → `ula-net-ctl link-up wlan0` → `ula-net-ctl wifi-scan wlan0` confirms `'MyWorkshopNet'` is visible.
- **Tier C Blind PSK Injection**: `ula-etc-patch` writes `/etc/NetworkManager/system-connections/MyWorkshopNet.nmconnection` (`0600 root:root`), substituting `{{ULA_SECRET:wifi_psk}}` strictly in memory while `.gitignore` keeps it out of git snapshots.
- **Scoped Polkit & Tier B Ping**: `nmcli connection up MyWorkshopNet` succeeds without modal password prompts (while `connection.read-secrets` and protected security units remain denied), and `ula-net-diag ping -I wlan0 -c 3 1.1.1.1` verifies live Wi-Fi routing without disconnecting `eth0`.

### 4. Output
- `ula export <task-id> > fix-ddr3-ax200.sh` produces a repeatable setup script retaining `{{ULA_SECRET:wifi_psk}}` so every subsequent DDR3 rig can be provisioned offline in seconds.
