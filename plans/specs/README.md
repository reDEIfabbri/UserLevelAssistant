# UserLevelAssistant (`ula`) — Per-Binary & Subsystem Engineering Specifications

> **Related Documents**
> - **Master Architecture**: [ARCHITECTURE.md](../../ARCHITECTURE.md) | [PRIVILEGE_TIERS.md](../../PRIVILEGE_TIERS.md) | [PROMPT_AND_CONTEXT.md](../../PROMPT_AND_CONTEXT.md)
> - **Dual-Audience Overview**: [plans/README.md](../README.md)
> - **Last Updated**: `2026-12-14`

---

## 1. Purpose of This Specification Suite

This directory provides **implementation-ready engineering specifications** for every executable binary, OS policy file, and deployment target in **UserLevelAssistant (`ula`)**.

---

## 2. Universal Binary Contract (Shared Across All `ula` Executables)

Every compiled helper in `/usr/local/libexec/ula/` (and platform PAL equivalents) conforms to five mandatory invariants:

1. **Startup Kernel Self-Confinement (Tier B & Tier A Helpers)**:
   - Calls `prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)` in the opening lines of `main()` before `argv` parsing.
   - Drops all ambient/bounding capabilities except the single required capability bit (or drops privileges completely on Tier A).
   - Applies **Landlock LSM** (`landlock_create_ruleset` + `landlock_add_rule` + `landlock_restrict_self`) locking VFS reads/writes solely to the helper's target directory subtree.
   - Installs a **`seccomp-bpf`** filter blocking `execve`/`execveat`, raw network sockets (unless explicitly networking-scoped), and dangerous ioctls/syscalls outside the helper's single responsibility.
2. **Standard Exit Code Contract (`0..4`)**:
   - `0` — Success (`OK` result emitted)
   - `1` — Operational / target command failure (e.g., unit failed to start, host unreachable, package not found)
   - `2` — Invalid CLI arguments / schema rejection / unknown flag
   - `3` — Security boundary / hardcoded denylist / policy violation (logged as security audit event)
   - `4` — Prerequisite / platform backend unavailable (e.g., Landlock unsupported on ancient kernel, AT-SPI2 bus offline)
   - **Never invent a result.** The assistant acts on what a helper prints, so a helper that cannot get real data (no X display, no doc proxy, a subcommand that is specified but not implemented yet) prints `UNAVAILABLE: <reason>` on stderr and exits `4`. No canned fallback output, no success for work that was not done; test fixtures are supplied by the tests (e.g. a published widget list), not built into the helper. `--dry-run` output is labelled `*_DRYRUN`, never `*_OK`. `internal/context/prompt_tools_test.go` checks that every subcommand advertised in the prompt is accepted by the built helper and that unknown subcommands are rejected.
3. **Layer 3 DLP & Output Discipline**:
   - No binary prints raw vault secrets, PEM private key blocks, or environment tokens.
   - All helper stdout/stderr flows back through `ulad`'s Layer 3 Pre-Flight DLP Scrubber and deterministic `> 30`-line slicer (`step-N.log` + `ula-slice`).
4. **No Shell Execution Escape**:
   - Binaries never invoke `/bin/sh -c` or pass user-supplied strings to shell interpreters (`execve` takes strictly validated `argv[]` vectors).
5. **Reproducible Replay Integration**:
   - Verified state-mutating invocations (`ula-kmod`, `ula-svc`, `ula-gui`, `ula-etc-patch`, `ula-pkg-install`, `ula-pkg-local`, `ula-fw-install`, `ula-cert-op`) emit deterministic idempotent commands into `reproduce.sh` / `reproduce.ps1` (retaining `{{ULA_SECRET:<name>}}` handles).
6. **Non-Linux PAL rows are derived, not invented**:
   - Every FreeBSD/OpenBSD, macOS and Windows row in a spec names the account that runs it and the invariant from [`plans/CROSS_PLATFORM_PLAN.md`](../CROSS_PLATFORM_PLAN.md) §3 it meets. A platform that cannot meet one says so and ships less (helper absent, or exit `4`). Rows written before that plan are being audited (its §5 lists the known contradictions).

---

## 3. Complete Specification Index

### A. Core Control Plane & Operator Binaries (`00_core/`)
| Binary | Install Path | Privilege / Role | Spec |
| :--- | :--- | :--- | :--- |
| `ulad` | `/usr/local/sbin/ulad` | `UID ulad`, `GID ula-net` (`ulad.service`) | [ulad.md](00_core/ulad.md) |
| `ula-worker` | `/usr/local/sbin/ula-worker` | `UID ula`, `GID ula` (`ula-worker.service` / `:99` X11 owner) | [ula-worker.md](00_core/ula-worker.md) |
| `ula` | `/usr/local/bin/ula` | Operator CLI (`ula-operator` socket + root vault/auth) | [ula.md](00_core/ula.md) |
| `ulad-svc` | `ulad-svc.exe` | Windows Tier C broker (Named Pipe `\\.\pipe\ula-tier-c`); macOS uses the Go `ula-tierc-broker` instead (planning spec) | [ulad-svc.md](00_core/ulad-svc.md) |

### B. Tier A Unprivileged Binaries (`01_tier_a/`)
*(Installed in `/usr/local/libexec/ula/`, `root:ula` `0750`, zero `UID 0`, zero `setcap`)*

| Binary | Domain | Single Purpose | Spec |
| :--- | :--- | :--- | :--- |
| `ula-see` | Virtual Display `:99` | 4-tier progressive screen perception (`--tree`, `--widgets`, `--pane`, `--ocr`, `--som`, `--diff`) | [ula-see.md](01_tier_a/ula-see.md) |
| `ula-gui` | Virtual Display `:99` | Human-kinematics mouse (`Bézier/WindMouse` + Fitts's Law minimum-jerk) & GUI/X11 input wrapper | [ula-gui.md](01_tier_a/ula-gui.md) |
| `ula-launch` | Virtual Display `:99` | `:99`-locked desktop app & terminal catalog/launcher (`list` / `run`, shell/SUID/interpreter denylist) | [ula-launch.md](01_tier_a/ula-launch.md) |
| `ula-doc` | Knowledge / Docs | Section-indexed & regex stanza-matched `man`/`mdoc`/`info`/`doc`/Wiki reader (`<=28` lines) via `AF_UNIX /run/ula/doc-proxy.sock` | [ula-doc.md](01_tier_a/ula-doc.md) |
| `ula-slice` | Logs / Context | Read-only task log range/regex slicer (`0640 ulad:ula` `step-N.log`) | [ula-slice.md](01_tier_a/ula-slice.md) |
| `ula-hw-probe` | Hardware / Kernel | Unprivileged PCI/USB/ISA/kernel config aggregator & Kernel Version Advisor | [ula-hw-probe.md](01_tier_a/ula-hw-probe.md) |
| `ula-fs` | Filesystem / Workspace | Safe directory listing, bounded file reads & Layer 1/workspace-confined copies, dirs, symlinks & hardlinks | [ula-fs.md](01_tier_a/ula-fs.md) |
| `ula-pkg-verify` | Packages / Integrity | Installed files compared with the package database (`dpkg --verify` / `pacman -Qkk`) | [ula-pkg-verify.md](01_tier_a/ula-pkg-verify.md) |
| `ula-sec-audit` | Security | `lynis` audit without root; findings as hints | [ula-sec-audit.md](01_tier_a/ula-sec-audit.md) |
| `ula-stress` | Hardware checks | Short memory check (`memtester`) and a check of each CPU core (`stress-ng --verify`); not a load test | [ula-stress.md](01_tier_a/ula-stress.md) |
| `ula-aur` | Packages | Offline, confined build of an AUR package from files `ulad` downloaded (`makepkg`) | [ula-aur.md](01_tier_a/ula-aur.md) |

### C. Tier B Zero-Root Scoped Helpers (`02_tier_b/`) — 6 Domains
*(Installed in `/usr/local/libexec/ula/`, zero `UID 0`, `PR_SET_NO_NEW_PRIVS` + Landlock LSM + `seccomp-bpf`)*

`ula-kmod` (B3) and `ula-mount-ctl` (B5) keep their specs in `02_tier_b/` so each domain is complete, but both are Tier C helpers run by `ula-tierc-broker` and count toward section D.

| Domain | Binary | Owner & Mode | Capability / Mechanism | Spec |
| :--- | :--- | :--- | :--- | :--- |
| **B1: Kernel, Crash & Locks** | `ula-dmesg` | `root:ula` `0750` | `cap_syslog=ep` | [ula-dmesg.md](02_tier_b/ula-dmesg.md) |
| **B1: Kernel, Crash & Locks** | `ula-crash-irq-diag` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only while crash records are copied into memory | [ula-crash-irq-diag.md](02_tier_b/ula-crash-irq-diag.md) |
| **B1: Kernel, Crash & Locks** | `ula-proc-diag` | `root:ula` `0750` | `cap_sys_ptrace,cap_dac_read_search=p`, effective only in a directory-only scanner child | [ula-proc-diag.md](02_tier_b/ula-proc-diag.md) |
| **B2: Services & Journal** | `ula-journal` | `root:systemd-journal` `2750` + ACL `u:ula:rx` | `setgid systemd-journal` (filtered) | [ula-journal.md](02_tier_b/ula-journal.md) |
| **B2: Services & Journal** | `ula-svc` | `root:ula` `0750` | System D-Bus + Polkit denylist | [ula-svc.md](02_tier_b/ula-svc.md) |
| **B3: Board, ACPI, USB & Power** | `ula-pci-diag` | `root:ula` `0750` | `cap_sys_admin=ep`, effective only while opening (RO config space) | [ula-pci-diag.md](02_tier_b/ula-pci-diag.md) |
| **B3: Board, ACPI, USB & Power** | `ula-dmi-acpi` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only while the DMI/ACPI tables are copied into memory | [ula-dmi-acpi.md](02_tier_b/ula-dmi-acpi.md) |
| **B3: Board, ACPI, USB & Power** | `ula-usb-ctl` | `root:ula` `0750` | `cap_dac_override=p`, effective only while the files of one action on one checked device are opened | [ula-usb-ctl.md](02_tier_b/ula-usb-ctl.md) |
| **B3: Board, ACPI, USB & Power** | `ula-power-thermal` | `root:ula` `0750` | `cap_dac_override=p`, effective only while the files of one setting are opened | [ula-power-thermal.md](02_tier_b/ula-power-thermal.md) |
| **B3: Board, ACPI, USB & Power** | `ula-gpu-diag` | `root:ula` `0750` | `cap_dac_read_search=p`, effective only to open one allowlisted DRM debugfs file | [ula-gpu-diag.md](02_tier_b/ula-gpu-diag.md) |
| **B3: Board, ACPI, USB & Power** | `ula-kmod` | `root:root` `0700` | Tier C via `ula-tierc-broker`, always asks; keeps only `CAP_SYS_MODULE` (`/lib/modules` only) | [ula-kmod.md](02_tier_b/ula-kmod.md) |
| **B4: Net, Sockets, FW & BT** | `ula-net-diag` | `root:ula` `0750` | `cap_net_raw=ep,cap_net_bind_service=ep` | [ula-net-diag.md](02_tier_b/ula-net-diag.md) |
| **B4: Net, Sockets, FW & BT** | `ula-net-ctl` | `root:ula` `0750` | `cap_net_admin=ep` (netfilter blocked) | [ula-net-ctl.md](02_tier_b/ula-net-ctl.md) |
| **B4: Net, Sockets, FW & BT** | `ula-sock-diag` | `root:ula` `0750` | `cap_sys_ptrace,cap_dac_read_search=ep`, effective only in a directory-only scanner child | [ula-sock-diag.md](02_tier_b/ula-sock-diag.md) |
| **B4: Net, Sockets, FW & BT** | `ula-fw-diag` | `root:ula` `0750` | `cap_net_admin=ep` (RO netlink filter) | [ula-fw-diag.md](02_tier_b/ula-fw-diag.md) |
| **B4: Net, Sockets, FW & BT** | `ula-bt-ctl` | `root:ula` `0750` | `cap_net_admin=p`, effective only to switch the adapter or bind the scan socket; raw HCI sockets only | [ula-bt-ctl.md](02_tier_b/ula-bt-ctl.md) |
| **B5: Storage, FS & Mounts** | `ula-smart-diag` | `root:ula` `0750` | `cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep` (SMART RO; one cap per step) | [ula-smart-diag.md](02_tier_b/ula-smart-diag.md) |
| **B5: Storage, FS & Mounts** | `ula-fs-diag` | `root:ula` `0750` | `cap_dac_read_search=ep` (superblock/UUID RO; only for the one open) | [ula-fs-diag.md](02_tier_b/ula-fs-diag.md) |
| **B5: Storage, FS & Mounts** | `ula-mount-ctl` | `root:root` `0700` | Tier C via `ula-tierc-broker`; RO loop/removable mounts, two confined processes (no udisks polkit grant) | [ula-mount-ctl.md](02_tier_b/ula-mount-ctl.md) |
| **B6: Input, RT & RTC Clock** | `ula-uinput` | `root:ula-uinput` `2750` + ACL `u:ula:rx` | `setgid ula-uinput` (`ID_SEAT=seat-ula`) | [ula-uinput.md](02_tier_b/ula-uinput.md) |
| **B6: Input, RT & RTC Clock** | `ula-input-diag` | `root:input` `2750` + ACL `u:ula:rx` | `setgid input`; one open, only for `--abs`, then ID and axis ranges only (no read-type syscalls) | [ula-input-diag.md](02_tier_b/ula-input-diag.md) |
| **B6: Input, RT & RTC Clock** | `ula-rt-test` | `root:ula` `0750` | `cap_sys_nice=p` (`rtprio <= 80`), dropped before anything is measured | [ula-rt-test.md](02_tier_b/ula-rt-test.md) |
| **B6: Input, RT & RTC Clock** | `ula-av-diag` | `root:ula` `0750` | `cap_dac_read_search=p`; control/camera nodes only, then seven metadata queries only (no capture) | [ula-av-diag.md](02_tier_b/ula-av-diag.md) |
| **B6: Input, RT & RTC Clock** | `ula-time-ctl` | `root:ula` `0750` | `cap_sys_time=p` (forward-only step, to the `ulad` hint or the floor) | [ula-time-ctl.md](02_tier_b/ula-time-ctl.md) |

### D. Tier C Narrow Single-Purpose `UID 0` Binaries (`03_tier_c/`)
*(Installed in `/usr/local/libexec/ula/`, `root:root` `0700`, run only by `ula-tierc-broker` for `UID ulad`, confined to `ula-worker.slice`)*

| Binary | Single Purpose | Spec |
| :--- | :--- | :--- |
| `ula-etc-snapshot` | Sanitized `/etc` & package-list git commit/rollback in `/var/lib/ula/config-history.git` | [ula-etc-snapshot.md](03_tier_c/ula-etc-snapshot.md) |
| `ula-etc-patch` | Validated `/etc` & `/boot/grub` patcher with in-memory `{{ULA_SECRET:<name>}}` substitution | [ula-etc-patch.md](03_tier_c/ula-etc-patch.md) |
| `ula-pkg-install` | Non-interactive repository package installer (`apt-get`/`pacman`) with dry-run cascade guard | [ula-pkg-install.md](03_tier_c/ula-pkg-install.md) |
| `ula-pkg-local` | Inspected, SHA-256-pinned install of a locally built DKMS `.deb` / AUR package | [ula-pkg-local.md](03_tier_c/ula-pkg-local.md) |
| `ula-fw-install` | Inspected, SHA-256-pinned firmware install into `/lib/firmware/updates/`, with provenance and rollback | [ula-fw-install.md](03_tier_c/ula-fw-install.md) |
| `ula-cert-op` | Root-side TLS/SSH/WireGuard keypair generator returning public key / fingerprint only | [ula-cert-op.md](03_tier_c/ula-cert-op.md) |
| `ula-fsck` | Check/repair an unmounted ext, XFS or FAT file system with the confined stock tool (repair always asks) | [ula-fsck.md](03_tier_c/ula-fsck.md) |
| `ula-kmod` | Load/unload/reload installed kernel modules with parameters (always asks the operator) | [ula-kmod.md](02_tier_b/ula-kmod.md) |
| `ula-mount-ctl` | Read-only `.iso`/image/USB mounts under `/run/ula/mounts/<name>` | [ula-mount-ctl.md](02_tier_b/ula-mount-ctl.md) |
| `ula-recover` | Copy a failing disk with `ddrescue`, find files in the copy with `photorec`; copying and searching always ask, and only numbers are shown | [ula-recover.md](03_tier_c/ula-recover.md) |

### E. System Configurations & Deployment Targets (`04_system_and_deploy/`)
| Subsystem | Coverage | Spec |
| :--- | :--- | :--- |
| OS Configs & Policies | `/etc/ula/config.toml`, `secrets.vault`, Tier C root broker, Polkit, `udev`, `nftables`, `systemd` units, `:99` X11 startup | [os_configs_and_policies.md](04_system_and_deploy/os_configs_and_policies.md) |
| Deployment Targets | `install.sh` / `install.ps1`, `archiso` & Debian `live-build` ISOs, Docker image & compose | [deployment_targets.md](04_system_and_deploy/deployment_targets.md) |
| Export and Import of Rescue Profiles | A running system's settings as an encrypted profile for the rescue image | [rescue_profile_export.md](04_system_and_deploy/rescue_profile_export.md) |
| Rescue Image Editions | Proposal: Home (dashboard, network page, AI app in the browser) and Pro (console, as now) from one build | [rescue_editions.md](04_system_and_deploy/rescue_editions.md) |
| Evaluation with Real Models | Nightly run against free OpenRouter models: rules of ULA pass or fail, the work of the model is scored | [model_evaluation.md](04_system_and_deploy/model_evaluation.md) |
| Prompt History | Optional record of complete prompts and answers for audits: off by default, secrets removed, deleted by age | [prompt_history.md](04_system_and_deploy/prompt_history.md) |
| Using an AI Subscription | Proposal: what OpenAI, Google and Anthropic allow, and a login with ChatGPT and OpenRouter | [subscription_logins.md](04_system_and_deploy/subscription_logins.md) |
| ULA Connect | Preview, off by default: an AI provider's own app uses the read-only helpers as a plugin, confined as user `ula-app` | [ula_connect.md](04_system_and_deploy/ula_connect.md) |
