# Security Policy

## Current Security Maturity (Pre-1.0 Experimental Hardening Snapshot)

**UserLevelAssistant (`ula` / `ulad`)** is currently an experimental **Phase 1 POC + MVP Milestone 1** snapshot under active security hardening. Run it **only inside a dedicated single-user disposable VM or the Docker `:99` sandbox** while remaining Phase 2 hardening items are completed.

## Enforced Boundaries Today

- **Multi-UID & Socket Split**: `ulad` (`UID ulad`, `GID ula-net`) owns LLM network egress, vault/DLP scrubbing, task persistence, and Web UI streaming; `ula-worker` (`UID ula`, `ula-worker.slice`) executes `:99` X11 and Tier A/B helpers; human operators (`GID ula-operator`) connect to `/run/ula/operator.sock` verified via kernel `SO_PEERCRED`.
- **Root Tier C Broker (`ula-tierc-broker`)**: `UID ula` holds **zero `sudo` privileges**. Tier C binaries are `0700 root:root` and run solely via `ula-tierc-broker` (`Slice=ula-worker.slice`), which enforces `SO_PEERCRED` to accept jobs only from `UID ulad` after `ulad`'s approval gate.
- **Deny-by-Default Polkit Policy**: `configs/90-ula.rules.polkit` restricts `ula` to lifecycle verbs on an explicit `ULA_MANAGED_UNITS` list, `reload-daemon`, and non-secret NetworkManager controls—denying transient units (`systemd-run`), unit-file edits, `set-environment`, `login1.*`, and `udisks2.*`.
- **Allowlisted `ula-etc-patch` & Default `tier_c_all` Approval**: Writes only to 10 allowlisted target patterns with per-target line validators, restricts `--mode` to `0600`/`0644` (forcing `0600` when secrets are injected), and validates template paths via opened file descriptors.
- **Fail-Closed Landlock & `seccomp-bpf`**: Privileged helpers (capabilities, `euid == 0`, or setuid/setgid) refuse to run when Landlock is unavailable (`ENOSYS`/`EOPNOTSUPP`) or capability dropping fails.
- **`:99` Display & Web UI Hardening**: `Xvfb` uses a per-boot `MIT-MAGIC-COOKIE` (`-auth`) instead of `-ac`; `x11vnc` uses a random per-boot password (`-passwdfile`); all Web UI API and stream routes require the operator token and reject non-loopback DNS-rebinding `Host` headers.
- **Layer 4 Worker Egress Drop**: `configs/90-ula-egress.nft` loads fail-closed via `ExecStartPre` on `ula-worker.service` and drops all worker IP egress, including ICMP and raw IP (permitting only `:5900` VNC replies, `127.0.0.1:6099` X11 fallback and on-link TTL-1 ICMP). `configs/ula-l2-egress.nft.in` (loaded by `scripts/ula-l2-egress` for every interface, reloaded by udev for new ones) limits link-layer frames from the worker user to ARP, LLDP and DHCPDISCOVER, plus the IP traffic Layer 4 already allows (TTL-1 echo requests, loopback replies from :5900/:6099); forwarded traffic and other users are not affected.

## Known Open Limitations (Tracked for Phase 2 MVP)

- **Offline / Proxy Package Downloads**: Under strict worker egress drop, package-manager fetchers (`apt-get` / `pacman` / `makepkg`) still need a `ulad`-side mirror/cache fetch design before end-to-end online installs work with the firewall active.
- **Physical Workstation Device Groups**: `UID ula` is no longer in `video`, `audio` or `render` (camera, console framebuffer and microphone nodes); `scripts/install.sh` removes these memberships on upgrade. Sound and camera metadata will come from the metadata-only `ula-av-diag` helper (specified, not built yet).
- **Snapshot History from Older Installs**: Snapshots no longer commit Wi-Fi profiles (NetworkManager, wpa_supplicant, iwd), which hold resolved secrets, and untrack ones an older version committed. Commits made before that still hold old values in `/var/lib/ula/config-history.git` (`0700 root`); to purge them, move the repository aside as root and let the next snapshot start a new one.
- **Unimplemented Milestone 2/3 Helpers**: Several Tier B/C specs under `plans/specs/` are design specifications not yet implemented in C.

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities.

Instead, report security findings privately through **GitHub Private Vulnerability Reporting**:

- <https://github.com/reDEIfabbri/UserLevelAssistant/security/advisories/new>

Include the affected component/file, reproduction steps (or PoC), and impact. We will acknowledge receipt and coordinate a fix before public disclosure.
