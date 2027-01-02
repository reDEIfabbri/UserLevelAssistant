# UserLevelAssistant (`ula` / `ulad`)

---

This is a verrrry much personal project of mine, and it is verrrry much ai assisted in it's creation, you might say it is vibe coded. Which I am not particularly proud of, but I still can rest my heart well, since the idea and core concepts are still mine. This project wants to be a solution for ***MY*** problems. I would like it to be adapted for more industrial use cases, but I don't have those problems right now being a mostly unemployed university student for the last couple of years, hence I cannot come up with proper remedies for them. I am open to suggestions none the less!

---

**UserLevelAssistant (ULA)** is a security-hardened, zero-trust autonomous system troubleshooting, configuration, and GUI operations agent for Linux (with cross-platform PAL roadmap for FreeBSD/OpenBSD, macOS, and Windows).

> [!WARNING]
> **Pre-1.0 Experimental Snapshot**: ULA is currently at **Phase 1 POC + MVP Milestones 1 and 2** under active security hardening. Run it **only inside a dedicated single-user disposable VM or the Docker `:99` sandbox** while remaining Phase 2 hardening items are completed. See [`.github/SECURITY.md`](.github/SECURITY.md) for current boundaries, open limitations, and vulnerability reporting.

**User documentation:** <https://redeifabbri.github.io/UserLevelAssistant/> (installation, guides, manual pages). This README and the design documents below are for developers.

![High-Level Architecture](uml/architecture_uml.webp)

---

## Core Architecture & Security Boundaries

ULA enforces strict privilege separation and data-loss prevention (DLP) across every execution path:

1. **Split Control Plane, Worker & Tier C Broker**:
   - **`ulad`** (`UID ulad`, `GID ula-net`): Owns LLM orchestration, the 5-layer Aho-Corasick DLP Scrubber, secret vault handles (`{{ULA_SECRET:<name>}}`), persistent task/crash-recovery state, operator authentication, and the Web UI / MPEG-TS livestream server (`127.0.0.1:8420`).
   - **`ula-worker`** (`UID ula`, `ula-worker.slice`): Executes inside a network-blocked cgroup (`nftables` drops all AF_INET/AF_INET6 egress except local loopback IPC and `:6099` X11 fallback), manages the isolated virtual X11 desktop (`Xvfb :99` with `Xauthority` + `i3wm` + `dmenu` + `tmux` + `x11vnc`), and dispatches Tier A/B C helpers.
   - **`ula-tierc-broker`** (`UID 0`, `ula-worker.slice`): Runs `0700 root:root` Tier C helpers exclusively for `UID ulad` over `/run/ula/tierc.sock` (`SO_PEERCRED`) after `ulad`'s approval gate—`UID ula` holds zero `sudo` privileges.
   - **`ula`**: Operator CLI communicating with `ulad` over `ulad`-owned `/run/ula/operator.sock` (`SO_PEERCRED` restricted to `ula-operator` and `root`).
2. **Three-Tier C Helper Hierarchy (`helpers/`)**:
   - **Tier A (Unprivileged `UID ula`)**: `ula-see`, `ula-gui`, `ula-launch`, `ula-doc`, `ula-slice`, `ula-hw-probe`, `ula-fs`, `ula-pkg-verify`, `ula-sec-audit`, `ula-stress`, `ula-aur`.
   - **Tier B (Zero-Root Scoped Capabilities/Groups + Landlock ABI v1–v5, fail-closed for privileged helpers + seccomp-BPF)**: `ula-dmesg`, `ula-pci-diag`, `ula-net-diag`, `ula-net-ctl`, `ula-sock-diag`, `ula-smart-diag`, `ula-fs-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-crash-irq-diag`, `ula-power-thermal`, `ula-usb-ctl`, `ula-bt-ctl`, `ula-av-diag`, `ula-fw-diag`, `ula-journal`, `ula-svc`, `ula-uinput`.
   - **Tier C (Narrow Single-Purpose `UID 0` Helpers with Blind Secret Injection & Git Rollback)**: `ula-etc-snapshot`, `ula-etc-patch`, `ula-pkg-install`.
3. **5-Layer Secret & DLP Architecture**:
   - Plaintext vault secrets are kept out of LLM prompts, terminal logs, Asciinema `.cast` recordings, Web UI responses, and generated `reproduce.sh` scripts.
   - Secrets are referenced strictly by opaque handles (`{{ULA_SECRET:<name>}}`) and injected in-memory by `ula-etc-patch` into target configuration files (`0600`).

---

## Repository Structure

| Path | Description |
| :--- | :--- |
| [`AGENT.md`](AGENT.md) | AI contributor onboarding, security invariants, coding contracts, and test commands |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | Master system architecture, IPC boundaries, virtual desktop, and PAL design |
| [`PRIVILEGE_TIERS.md`](PRIVILEGE_TIERS.md) | Tier A / B / C helper specifications, Landlock/seccomp rules, and 5-layer DLP |
| [`PROMPT_AND_CONTEXT.md`](PROMPT_AND_CONTEXT.md) | 5-block KV-cache-invariant prompt engine, 3-tier fact cache, and >30-line output slicer |
| [`plans/README.md`](plans/README.md) | Documentation hub indexing user stories, UML diagrams, binary specs, and phase plans |
| [`plans/presentation/`](plans/presentation/README.md) | 10-minute offline HTML5/Markdown slides, SVG diagrams, speaker notes, and 5-minute demo |
| [`plans/POC_PLAN.md`](plans/POC_PLAN.md) | Phase 1 Linux Proof-of-Concept implementation plan |
| [`plans/MVP_PLAN.md`](plans/MVP_PLAN.md) | Phase 2 MVP roadmap (Linux + FreeBSD/OpenBSD) |
| [`cmd/`](cmd/) | Go entrypoints for `ulad`, `ula`, `ula-worker`, and `ula-tierc-broker` |
| [`internal/`](internal/) | Core Go packages (`auth`, `brain`, `context`, `dlp`, `ipc`, `replay`, `store`, `stream`, `tierc`, `webui`) |
| [`internal/webui/dist/`](internal/webui/dist/) | Build of the operator dashboard, [ula-dashboard](https://github.com/reDEIfabbri/ula-dashboard), at the commit pinned in the `Makefile`; embedded into `ulad` (`make dashboard` to rebuild, do not edit by hand) |
| [`helpers/`](helpers/) | 43 compiled C11 helpers (`common/`, `tier_a/`, `tier_b/`, `tier_c/`) |
| [`.github/`](.github/) | [`SECURITY.md`](.github/SECURITY.md) disclosure policy and GitHub Actions CI workflow |
| [`configs/`](configs/) | `systemd` units/slices (incl. the Tier C root broker), `polkit`, `udev`, `nftables`, `i3.conf`, and `config.toml` |
| [`scripts/`](scripts/) | Idempotent installer (`install.sh`), X11 session supervisor (`ula-x11-session`), and HUD panel |
| [`docs/`](docs/) | User documentation, published at <https://redeifabbri.github.io/UserLevelAssistant/>; `docs/man/` holds the manual page sources |
| [`man/`](man/) | `ula(1)`, `ulad(8)`, `ula-worker(8)`, `ula-tierc-broker(8)` and `ula-config(5)`, generated from `docs/man/` with `make man` (do not edit by hand) |
| [`tests/`](tests/) | Automated helper, daemon, control-plane, and security-boundary verification suites |

---

## Quickstart (Build, Test & Install)

### 1. Build All C Helpers and Go Binaries

```bash
make build-helpers build-go
```

### 2. Run Unit & Integration Verification Suites

```bash
CGO_ENABLED=0 go test ./internal/... ./cmd/...
CGO_ENABLED=0 go vet ./...
bash tests/milestone1_helpers_test.sh
bash tests/milestone2_daemon_test.sh
bash tests/mvp_milestone1_controlplane_test.sh
bash tests/security_boundary_test.sh
```

### 3. Install & Start Services on Linux (`systemd`)

```bash
sudo sh scripts/install.sh
sudo usermod -aG ula-operator "$USER"
```

### 4. Authenticate & Run Tasks

```bash
# Retrieve the operator Web UI token (for http://127.0.0.1:8420):
ula token

# Register a secret without echoing to shell history:
printf 'MySecretValue!' | ula secret set --stdin wifi_psk   # ulad stores it in /var/lib/ula/secrets.vault

# Submit a task:
ula ask --wait "diagnose hardware and summarize PCI devices"

# Roll back an /etc configuration change made by a task:
ula rollback <task-id>
```

See `man ula`, `man ulad` and `man ula-config` (or `man -l man/ula.1` from the source tree) for every command and option. The full user guide is at **<https://redeifabbri.github.io/UserLevelAssistant/>**.

---

## License

Licensed under the [Apache License, Version 2.0](LICENSE).
