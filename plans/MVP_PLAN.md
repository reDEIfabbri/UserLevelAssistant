# UserLevelAssistant (`ula`) — Phase 2 Linux + BSD MVP Implementation Plan

> **Related Documents**
> - **Architecture & Privilege Specs**: [ARCHITECTURE.md](../ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](../PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](../PROMPT_AND_CONTEXT.md)
> - **Phase 1 POC Plan**: [plans/POC_PLAN.md](POC_PLAN.md)
> - **Per-Binary Spec Suite**: [plans/specs/README.md](specs/README.md)
> - **Last Updated**: `2026-12-29`
> - **Status**: Milestones 1 and 2 done. Milestone 3: 13 of 15 helpers done (`ula-smart-diag`, `ula-fs-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-crash-irq-diag`, `ula-power-thermal`, `ula-usb-ctl`, `ula-kmod`, `ula-mount-ctl`, `ula-input-diag`, `ula-gpu-diag`, `ula-rt-test`, `ula-time-ctl`). Milestone 4: not started. Milestone 5: `ula doctor` done

---

## 1. MVP Scope & Locked Decisions

### A. Target Platforms
- **Linux (Primary Native & Container Target)**: Arch Linux / Manjaro / Artix (`pacman` / `makepkg`) and Debian / Ubuntu / Kali (`apt-get` / `dpkg`) running native `systemd` (`ulad.service` + `ula-worker.service` + `ula-worker.slice`) as well as the `deploy/docker` sandbox.
- **FreeBSD & OpenBSD**: Native BSD `Platform Abstraction Layer (PAL)` backends supporting `doas` (`/etc/doas.conf`), `pkg` (FreeBSD) / `pkg_add` (OpenBSD), `pf` egress confinement, `rc.d` service scripts, and Capsicum (`cap_enter`) / `pledge`+`unveil` sandboxing in `ula_sandbox.{h,c}`.

### B. In-Scope MVP Pillars
1. **Control Plane & Security Hardening**:
   - **Persistent Task Store & Crash Recovery (`internal/store`)**: Atomic JSON/WAL persistence under `/var/lib/ula/tasks/` so queued, paused, or running tasks survive `ulad` restarts (resuming or cleanly marking interrupted tasks instead of losing state in memory).
   - **Rolling-Window Quota Pause/Resume & HUD Feed**: Automatic checkpointing on sustained `429` / rolling subscription caps (`PAUSED — Quota reset at <timestamp>`), scheduled autonomous resume, and live status publishing to the `:99` `i3bar` HUD and `ula status`.
   - **Web UI Operator Token Authentication**: Constant-time bearer/session token protection on mutating Web UI/HTTP routes (`approve`, `secret`, `brain`, `config`, `pref`, `/api/gui`) stored outside `/etc/ula/config.toml` and scoped to `ula-operator`.
   - **Tier C Approval Gate & Atomic Rollback**: Configurable pre-execution approval workflow for Tier C mutations (`awaiting_approval` <-> `ula approve [--deny] <task-id>`), automatic pre/post `ula-etc-snapshot` commits, and `ula rollback <task-id>` restoring `/etc` state cleanly.
   - **Vault (`ula secret set/list/rm`) & `SIGHUP` DLP Reload**: Interactive / stdin secret ingestion through `ulad` into the single `0600 ulad` `/var/lib/ula/secrets.vault` (never echoing values) and triggering `SIGHUP` to rebuild `ulad`'s in-memory Aho-Corasick DLP automaton.
   - **RFC 8628 OAuth Device-Code Flow (`internal/auth`, `ula auth login`)**: Headless device-code login storing refresh/access tokens exclusively inside `/var/lib/ula/secrets.vault` (written by `ulad`), refreshed inside `ulad` (`GID ula-net`) only.
   - **Smarter `ula-doc` & `DocProxy` Context-Retention Pipeline (`internal/docindex`, `internal/ipc`, `internal/context`, `helpers/tier_a/ula-doc.c`)**: Zero-dependency Go `compress/gzip` + `man(7)`/`mdoc(7)`/`info`/`/usr/share/doc`/whitelisted-wiki indexer behind `/run/ula/doc-proxy.sock` (dual JSON-line + legacy `WIKI` framing, `<= 8`-doc / `<512 KiB` lazy LRU, `strict_local_llm` zero-WAN air-gap & pre-flight DLP slug guard, `0700/0600 ulad` `/var/lib/ula/docs-offline`), paired with single-turn `--match <pat>` / `--lines <A:B>` stanzas (`<= 28` lines), `SliceToolOutput` doc-safe fallback, and `SummarizeToolTurn` Line-1 synopsis retention in `[ACTION_LEDGER]`.
2. **Full Linux + BSD Toolbelt (4 Go Core Binaries + All C Helpers)**:
   - **Remaining 3 Tier C Helpers**: `ula-pkg-local` (done: inspect report + SHA-256-pinned offline install of a locally built `.deb` / AUR package; no `makepkg` shim), `ula-fw-install` (done: provenance + pinned SHA-256, installs into `/lib/firmware/updates/`, undone by rollback), and `ula-cert-op` (done: TLS/SSH/WireGuard keys at fixed ULA paths, public material only, `--rotate` keeps the old key).
   - **15 Domain Helpers Across B1/B3/B4/B5/B6 (13 Tier B + Tier C `ula-kmod` and `ula-mount-ctl`)**: `ula-crash-irq-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-usb-ctl`, `ula-power-thermal`, `ula-gpu-diag`, `ula-kmod`, `ula-bt-ctl`, `ula-smart-diag`, `ula-fs-diag`, `ula-mount-ctl`, `ula-input-diag`, `ula-rt-test`, `ula-time-ctl`, and `ula-av-diag` (sound/camera metadata, replacing the `video`/`audio`/`render` groups).
   - **Go PAL Abstraction (`internal/pal/`) & BSD Configs**: Clean `PrivilegeBackend`, `VirtualDisplayBackend`, and `SystemPackageBackend` interfaces covering Linux and FreeBSD/OpenBSD (`90-ula.doas`, `90-ula-egress.pf`, `rc.d` units, and BSD `ula_sandbox` compilation paths).
3. **Packaging, Self-Diagnostics & Bootable ISOs**:
   - **`ula doctor`**: Pre-flight health & security check validating `systemd`/`rc.d` units, `SO_PEERCRED` sockets, `:99` Xvfb + `x11vnc`, absence of any `UID ula` `sudoers`/`doas` entry, `ula-tierc-broker` health, Polkit, `udev`, `nftables`/`pf`, and `setcap`/ACL bits on `/usr/local/libexec/ula/*`.
   - **Hardened `scripts/install.sh`**: Supports `--uninstall`, `--with-egress-firewall`, idempotent upgrades, and FreeBSD/OpenBSD provisioning.
   - **Native Packages & Bootable ISO Profiles**: Arch `packaging/arch/` (done: `make arch`), Debian `packaging/debian/` (done: `make deb`), `deploy/iso/archiso/`, and `deploy/iso/debian-live/` offline-ready rescue images.

### C. Explicitly Deferred (Post-MVP / Phase 3+)
- Live AT-SPI2 bus introspection, `tesseract` TSV OCR, and Set-of-Mark (`--som`) vision LLM image attachments inside [`ula-see`](specs/01_tier_a/ula-see.md) (keeps POC `:99` tree/cache/pane perception).
- Arbitrary third-party web browsing or client-rendered JS documentation scraping outside whitelisted distro wikis/manuals in [`ula-doc`](specs/01_tier_a/ula-doc.md) (Phase 2 MVP ships local `.gz`/uncompressed `man`/`mdoc`/`info`/`doc` indexing, whitelisted HTML-to-text wiki slicing, and `/var/lib/ula/docs-offline` caching behind `doc-proxy.sock`).
- macOS (`Darwin` XQuartz / `Xvfb :99` + `i3wm` PAL, plus optional native Aqua fallback for Cocoa apps) and Windows (`Win32 / NT`, [`ulad-svc.exe`](specs/00_core/ulad-svc.md), Child RDP / `CreateDesktopW` / `reproduce.ps1`) PAL implementations.

---

## 2. MVP Additions to Repository Layout

```text
UserLevelAssistant/
├── cmd/
│   ├── ula/                            # + secret set/rm, auth login, rollback, doctor
│   ├── ula-tierc-broker/               # root Tier C broker in ula-worker.slice (ulad-only SO_PEERCRED)
│   ├── ula-worker/                     # + full helper allowlist, PAL dispatch
│   └── ulad/                           # + store recovery, quota sleep, SIGHUP DLP, Web UI auth
├── internal/
│   ├── auth/                           # RFC 8628 OAuth device-code flow & token vault refresh
│   ├── context/                        # SummarizeToolTurn ledger retention & SliceToolOutput doc-safe slicer
│   ├── docindex/                       # Lazy stdlib man(7)/mdoc(7)/info/doc/wiki indexer & bounded LRU
│   ├── ipc/                            # Dual JSON-line + legacy WIKI doc-proxy.sock handler & air-gap gate
│   ├── pal/                            # Linux & FreeBSD/OpenBSD Privilege/Display/Pkg backends
│   ├── store/                          # Crash-safe atomic task & quota checkpoint persistence
│   └── tierc/                          # Tier C broker client/allowlist & env sanitizer
├── helpers/
│   ├── common/
│   │   ├── ula_sandbox.h               # + Landlock/seccomp Linux + Capsicum / pledge+unveil BSD
│   │   └── ula_sandbox.c
│   ├── tier_a/                         # + ula-doc.c upgrade (--match/--lines, single-inode Landlock, AF_UNIX seccomp)
│   ├── tier_b/                         # + 15 remaining domain helpers (ula-kmod and ula-mount-ctl are Tier C)
│   └── tier_c/                         # + ula-pkg-local, ula-fw-install, ula-cert-op (6 total)
├── configs/
│   ├── 90-ula.doas                     # FreeBSD/OpenBSD Tier B doas rules (pinned args or ULA helpers; no Tier C)
│   ├── 90-ula-egress.pf                # BSD pf group-scoped egress drop + lo:5900 VNC rule
│   └── rc.d/                           # FreeBSD / OpenBSD rc.d scripts (ulad, ula_worker)
├── packaging/
│   ├── arch/                           # PKGBUILD + .install scriptlet
│   └── debian/                         # dpkg/deb control, postinst, prerm templates
├── deploy/iso/
│   ├── archiso/                        # Arch Live/Install rescue ISO profile
│   └── debian-live/                    # Debian live-build ISO profile (amd64/i386)
└── tests/
    ├── mvp_milestone1_controlplane_test.sh
    ├── milestone1_helpers_test.sh          # helper behaviour incl. Tier C inspect/install (Milestone 2)
    ├── milestone2_daemon_test.sh           # ulad flows: approval, preflight, provenance, rollback
    ├── security_boundary_test.sh
    ├── mvp_milestone3_tierb_test.sh
    ├── mvp_milestone4_bsd_test.sh
    └── mvp_milestone5_packaging_test.sh
```

---

## 3. Five-Milestone MVP Execution & Verification Sequence

### Milestone 1 — Control Plane, Auth, Persistence, Quota Sleep & Rollback *(Completed)*
- **Scope**:
  - `internal/store`: Atomic persistent task state + checkpoint store (`/var/lib/ula/tasks/state.json`) with DLP scrubbing on disk, crash recovery (`interrupted` / `paused_quota`) on `ulad` startup, and `ula rollback <task-id>` orchestration via pre/post `ula-etc-snapshot` commits.
  - `internal/auth` & `cmd/ula`: Root/operator `ula secret set/list/rm` (`--stdin`, `--vault-file`, `--pid`, zero echoing), `SIGHUP` live reload of `ulad`'s DLP Aho-Corasick automaton, Web UI operator token generation (`ula token`), and RFC 8628 `oauth_device` (`ula auth login <provider>`).
  - `cmd/ulad` & `internal/webui`: Operator Bearer/cookie token auth on mutating & export HTTP routes (`/api/auth/status|login|logout`), configurable Tier C approval gate (`tier_c_all` default, `tier_c_pkg`, `auto`), rolling-window quota sleep (`paused_quota`, `PAUSED — Quota reset at ...`) with auto-resume and `:99` `hud-status.txt` updates, plus `Streamer` first-frame `HTTP 503` readiness check (`internal/stream`) (the dashboard shows "no signal" on `503`). The Web UI itself is the separate ula-dashboard app (vendored into `internal/webui/dist/`).
  - **Added after the first Milestone 1 sign-off (through 2026-12-14)**:
    - *Web UI*: the legacy embedded UI was removed; `ulad` serves the separate ula-dashboard app (vendored into `internal/webui/dist/`, pinned commit checked in CI) and gives it `/api/capabilities` and `/api/events`.
    - *Fetch path for the network-blocked worker*: operator-configured package proxy (`ula-tierc-broker --fetch-proxy`, `127.0.0.1:3142`) and the curated doc proxy (`doc-proxy.sock`); `ula-doc` answers only from the curated pages.
    - *`ula` CLI*: flags accepted anywhere, `ula status <id>`, `ula logs -f`, documented exit codes, client-side `ula export` (`0600`, no overwrite, `--out -`); `ula-worker(8)` and `ula-tierc-broker(8)` man pages; `config.toml` read by section with warnings for unused keys.
    - *Egress*: the worker's ICMP and raw-IP side channel is closed (TTL-1 ICMP echo only, for `ula-net-diag ping`).
    - *Helper honesty*: helpers never report results or success they did not produce (`UNAVAILABLE`, exit `4`, `*_DRYRUN` labels); the core prompt advertises only working helper commands (`internal/context/prompt_tools_test.go`).
    - *Portability*: Unix-socket peer credentials split per OS (`internal/ipc/peercred_*.go`; `golang.org/x/sys` for FreeBSD/OpenBSD/macOS); CI cross-compiles FreeBSD, OpenBSD and macOS.
- **Verified**: `CGO_ENABLED=0 go test ./internal/... ./cmd/...`, `go vet ./...`, and `tests/mvp_milestone1_controlplane_test.sh` (**11/11**) pass alongside all Phase 1 POC suites (`milestone1_helpers_test.sh` **123/123** locally, `milestone2_daemon_test.sh` **17/17**, `security_boundary_test.sh` **60/60** locally; CI skips a few host-dependent checks and adds the `:99` end-to-end `poc_e2e_test.sh`). Since 2026-12-14 every inline check in `milestone1_helpers_test.sh` counts a failure as `FAIL`; before that, some `a && b` checks could print `PASS` after failing.
- **Docs**: Updated `ARCHITECTURE.md`, `README.md`, `AGENT.md`, `plans/MVP_PLAN.md`, `plans/specs/00_core/ulad.md`, and `plans/specs/00_core/ula.md`.

### Milestone 2 (done 2026-12-28) — Remaining 3 Tier C Helpers, Smarter `ula-doc` Context Pipeline & Full Replay Integration
- **Scope**:
  - ~~Implement [`ula-pkg-local.c`](specs/03_tier_c/ula-pkg-local.md)~~ (done: `inspect` / `install --sha256`; `ulad` inspects before asking and pins the hash), ~~[`ula-fw-install.c`](specs/03_tier_c/ula-fw-install.md)~~ (done), and ~~[`ula-cert-op.c`](specs/03_tier_c/ula-cert-op.md)~~ (done).
  - Wire the 6 package/config/firmware/key Tier C helpers into `internal/tierc` (broker allowlist), `cmd/ulad`, `cmd/ula-worker`, `scripts/install.sh`, and `internal/replay/replay.go` (`reproduce.sh` emission; done: templates from `patches/<sha256>.tmpl`, packages/firmware from `inputs/` by pinned SHA-256, `MISSING_INPUT` / `ON_MISSING`, `DRY_RUN`, cert keys regenerated not rotated).
  - *Local half done 2026-12-28*: `internal/docindex` (man/mdoc/info/`/usr/share/doc`), JSON framing, DLP check of queries and answers, `ula-doc` `--match`/`--lines`/`--section`, `SliceToolOutput`, `SummarizeToolTurn`. *Online half done 2026-12-28*: `docindex.Online` (five fixed hosts, `offline_only` / `strict_local_llm` gate, cache in `/var/lib/ula/docs-offline`, so none of the `/var/cache/ula` provisioning below is needed). Original scope: implement `internal/docindex` (`compress/gzip`, `man(7)`/`mdoc(7)`/`info`/`/usr/share/doc`/whitelisted-wiki parser, bounded `<= 8`-doc / `<512 KiB` lazy LRU), dual JSON-line + legacy `WIKI` framing in `internal/ipc/ipc.go`, `strict_local_llm` / `offline_only` zero-WAN air-gap & pre-flight DLP slug checks, `/var/lib/ula/docs-offline` (`0700/0600 ulad`) provisioning (`configs/ulad.service`, `configs/ula.tmpfiles`, `scripts/install.sh`, `deploy/docker/Dockerfile`), `helpers/tier_a/ula-doc.c` (`doc`, `--match`, `--lines`, `<= 28`-line cap, single-inode Landlock, `AF_UNIX`-only `seccomp`), and `SummarizeToolTurn` / `SliceToolOutput` in `internal/context/prompt.go` + `cmd/ulad/main.go`.
- **Verification**:
  - Clean `-Wall -Wextra -Werror` compilation, `CGO_ENABLED=0 go test ./internal/docindex/... ./internal/ipc/... ./internal/context/...`, and Tier C tests (done for the three helpers, in `tests/milestone1_helpers_test.sh` and `tests/milestone2_daemon_test.sh`: SHA-256 pinning and mismatch rejection, `ula-cert-op` never printing private key bytes; `reproduce.sh` emission (`internal/replay/reproduce_test.go`, end-to-end replay and exported-bundle dry run in `tests/milestone2_daemon_test.sh`); `ula-doc` `--match`, 28-line cap, DLP slug rejection and `[ACTION_LEDGER]` synopsis survival (`internal/docindex`, `internal/ipc`, `internal/context`); still open: `strict_local_llm` zero-WAN air-gap, with online wiki fetching).
- **Docs**: Update `PRIVILEGE_TIERS.md`, `internal/context/prompt.go`, `PROMPT_AND_CONTEXT.md`, `plans/specs/03_tier_c/*`, `plans/specs/01_tier_a/ula-doc.md`, `plans/specs/00_core/ulad.md`, and `plans/specs/04_system_and_deploy/os_configs_and_policies.md`.

### Milestone 3 — Remaining 15 Domain Helpers: 13 Tier B + 2 Tier C (Kernel, Hardware, Storage, BT, Input, RT)
- **Scope**:
  - **Batch 3A (Kernel, Board & BT — 8 helpers)**: `ula-crash-irq-diag` (**done**), `ula-proc-diag` (**done**), `ula-dmi-acpi` (**done**), `ula-usb-ctl` (**done**), `ula-power-thermal` (**done**), `ula-gpu-diag` (**done**), `ula-kmod` (**done**; Tier C, always asks), `ula-bt-ctl`.
  - **Batch 3B (Storage, Mount, Input, Sound/Camera & Clock — 7 helpers)**: `ula-smart-diag` (**done**), `ula-fs-diag` (**done**), `ula-mount-ctl` (**done**; Tier C, broker allowlist), `ula-input-diag` (**done**), `ula-rt-test` (**done**), `ula-time-ctl` (**done**), `ula-av-diag`.
  - Wire Landlock + `seccomp-bpf` confinement, `setcap`/`setgid` + ACL rules in `scripts/install.sh`, `cmd/ulad` + `cmd/ula-worker` allowlists, and `internal/context/prompt.go` tool schemas.
- **Verification**:
  - All UNIX C helpers compile cleanly with `-Wall -Wextra -Werror`.
  - `tests/mvp_milestone3_tierb_test.sh` + expanded `tests/security_boundary_test.sh` validating every helper's negative security gates (no regular-file opens while `CAP_SYS_PTRACE` is effective in `ula-proc-diag`/`ula-sock-diag`, no read-type syscall and no `EVIOCGKEY`/`EVIOCGSW` in `ula-input-diag`, no PCM/camera capture in `ula-av-diag`, no HID/mounted-disk reset in `ula-usb-ctl`, no backward step in `ula-time-ctl`, `ro,nosuid,nodev,noexec` in `ula-mount-ctl`).
- **Docs**: Update `ARCHITECTURE.md`, `PRIVILEGE_TIERS.md`, `PROMPT_AND_CONTEXT.md`, and `plans/specs/02_tier_b/*`.

### Milestone 4 — FreeBSD & OpenBSD PAL (`doas`, `pf`, `rc.d`, Capsicum/`pledge`+`unveil`)
- **Scope**:
  - Extract OS-specific Linux/BSD logic into `internal/pal/` (`PrivilegeBackend`, `VirtualDisplayBackend`, `SystemPackageBackend`) with FreeBSD `pkg`/`doas` and OpenBSD `pkg_add`/`doas` implementations.
  - Extend `helpers/common/ula_sandbox.{h,c}` with `#ifdef __FreeBSD__` (Capsicum `cap_enter`) and `#ifdef __OpenBSD__` (`pledge`/`unveil`) alongside Linux Landlock/`seccomp`.
  - Add `configs/90-ula.doas` (Tier B only: every `ula` rule pins `args` or names a ULA helper), `configs/90-ula-egress.pf`, `configs/rc.d/{ulad,ula_worker,ula_tierc_broker}`, and FreeBSD/OpenBSD branches in `scripts/install.sh`.
- **Verification**:
  - Cross-compile checks (`GOOS=freebsd CGO_ENABLED=0 go build ./...` and `GOOS=openbsd CGO_ENABLED=0 go build ./...`) + `tests/mvp_milestone4_bsd_test.sh` validating that no `ula` `doas` rule names a Tier C helper or a raw binary without `args`, `pf` policy markers, `rc.d` syntax, `DocEngine`/`ula-doc` against BSD `/usr/local/share/man` and `/usr/local/man` uncompressed `mdoc(7)` manuals, and PAL unit tests (including mock `pkg`/`pkg_add` dry-run & `reproduce.sh` emission).
- **Docs**: Update `ARCHITECTURE.md §10`, `plans/specs/04_system_and_deploy/os_configs_and_policies.md`, and `plans/specs/04_system_and_deploy/deployment_targets.md`.

### Milestone 5 — `ula doctor`, Native Packages (`.pkg.tar.zst` / `.deb`) & Bootable ISO Profiles
- **Scope**:
  - **Done:** `ula doctor` in `cmd/ula` + `internal/doctor` (Linux/systemd only; unit tests with a simulated host instead of a shell suite; BSD checks come with Milestone 4). Original scope: (verifying users, sockets, `:99` X11 + `x11vnc`, permissions/ACLs/`setcap`, `/var/lib/ula/docs-offline` `0700 ulad` ownership/permissions, no `UID ula` `sudoers`/`doas` entry + `ula-tierc-broker`, Polkit, `nftables`/`pf`, and unit health).
  - Harden `scripts/install.sh` (`--uninstall [--purge]` **done** on Linux; `--with-egress-firewall`, idempotent upgrades across Linux & BSD).
  - Debian package: done (`packaging/debian/build-deb.sh`, `make deb`). Its files and its four scripts are made from `scripts/install.sh`, so paths, accounts, privileges and removal are described once. It installs to `/usr/local` like the installer, which the Debian archive would not accept.
  - Arch `packaging/arch/` (done: `PKGBUILD`, `ula.install`, and pacman hooks that refuse an update or removal during a root job), and offline-capable ISO profiles `deploy/iso/archiso/` and `deploy/iso/debian-live/` (pre-seeding `/var/lib/ula/docs-offline` slices), plus `Makefile` `test-mvp` target.
- **Verification**:
  - `tests/mvp_milestone5_packaging_test.sh` verifying `ula doctor` diagnostics, `install.sh --dry-run` / `--destdir` / `--uninstall` staging, package metadata / `makepkg --printsrcinfo` or `dpkg-deb` validation (when tools present), and ISO profile linting.

---

## 4. MVP Quality Gates & Definition of Done

1. **Zero Regressions Across Phase 1 + Phase 2**: `CGO_ENABLED=0 go test ./internal/... ./cmd/...`, `CGO_ENABLED=0 go vet ./...`, `milestone1_helpers_test.sh`, `milestone2_daemon_test.sh`, `security_boundary_test.sh`, and all 5 `mvp_milestone*_test.sh` suites pass with `FAIL=0`.
2. **Cross-OS Compilation**: `GOOS=linux`, `GOOS=freebsd`, and `GOOS=openbsd` (`CGO_ENABLED=0`) build cleanly for `ulad`, `ula-worker`, `ula-tierc-broker`, and `ula`, and all C helpers build cleanly with `-Wall -Wextra -Werror`.
3. **Documentation Lockstep**: Every implemented binary, config, CLI subcommand, and architectural guarantee stays synchronized across `ARCHITECTURE.md`, `PRIVILEGE_TIERS.md`, `PROMPT_AND_CONTEXT.md`, and `plans/specs/*`.
