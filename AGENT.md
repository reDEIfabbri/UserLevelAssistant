# UserLevelAssistant (`ula`) — AI Contributor Guide

> Authoritative onboarding, invariants, contracts, and workflows for AI agents contributing to **UserLevelAssistant (`ula` / `ulad`)**.

---

## 1. Project Overview & Current Status

**UserLevelAssistant (`ula`)** is a local, OS-isolated, zero-root-first, model- and subscription-agnostic autonomous system engineering harness. Instead of running inside a human operator's desktop session with broad `sudo` and plaintext credential access, `ula` separates trust across distinct OS identities (`ulad`, `ula`, `ula-operator`), executes tools along a strict 3-tier least-privilege ladder (`Tier A → B → C`), and protects secrets behind a 5-layer Data Loss Prevention (DLP) architecture.

### Current Implementation Snapshot
- **Completed (Phase 1 POC + Phase 2 MVP Milestones 1 and 2)**:
  - **4 static Go binaries**: [`cmd/ulad`](cmd/ulad/main.go) (control-plane daemon, `<15 MB` idle RAM), [`cmd/ula-worker`](cmd/ula-worker/main.go) (isolated worker), [`cmd/ula-tierc-broker`](cmd/ula-tierc-broker/main.go) (root Tier C executor in `ula-worker.slice` accepting jobs from `UID ulad` only), and [`cmd/ula`](cmd/ula/main.go) (operator CLI).
  - **43 compiled C11 helpers** (`helpers/`): **11 Tier A** (`ula-see`, `ula-gui`, `ula-launch`, `ula-doc`, `ula-slice`, `ula-hw-probe`, `ula-fs`, `ula-pkg-verify`, `ula-sec-audit`, `ula-stress`, `ula-aur`), **22 Tier B** (`ula-smart-diag`, `ula-fs-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-crash-irq-diag`, `ula-power-thermal`, `ula-usb-ctl`, `ula-bt-ctl`, `ula-av-diag`, `ula-input-diag`, `ula-gpu-diag`, `ula-rt-test`, `ula-time-ctl`, `ula-dmesg`, `ula-pci-diag`, `ula-net-diag`, `ula-net-ctl`, `ula-sock-diag`, `ula-fw-diag`, `ula-journal`, `ula-svc`, `ula-uinput`), and **10 Tier C** (`ula-etc-snapshot`, `ula-etc-patch`, `ula-pkg-install`, `ula-pkg-local`, `ula-fw-install`, `ula-cert-op`, `ula-fsck`, `ula-kmod`, `ula-mount-ctl`, `ula-recover`).
  - **MVP Milestone 1 features**: crash-safe atomic task store ([`internal/store`](internal/store/store.go)), Bearer/cookie Web UI operator auth & RFC 8628 device-code OAuth ([`internal/auth`](internal/auth/token.go)), Web UI API + embedded operator dashboard ([`internal/webui`](internal/webui/webui.go); the UI is [ula-dashboard](https://github.com/reDEIfabbri/ula-dashboard) vendored into `internal/webui/dist/` by `make dashboard`), on-demand FFmpeg streamer ([`internal/stream`](internal/stream/streamer.go)), Tier C approval gate & `ula rollback`, `ula secret` + `SIGHUP` DLP reload, rolling-window `429` quota sleep/resume, Docker `:99` sandbox ([`deploy/docker/`](deploy/docker)), and presentation/demo kit ([`plans/presentation/`](plans/presentation/README.md)).
- **Next (Phase 2 MVP Milestones 3–5 in [`plans/MVP_PLAN.md`](plans/MVP_PLAN.md))**:
  - **M2**: done (`ula-pkg-local`, `ula-fw-install`, `ula-cert-op`, `ula-doc` / `internal/docindex`, action ledger).
  - **M3** (`ula-smart-diag`, `ula-fs-diag`, `ula-proc-diag`, `ula-dmi-acpi`, `ula-crash-irq-diag`, `ula-power-thermal`, `ula-usb-ctl`, `ula-bt-ctl`, `ula-kmod`, `ula-mount-ctl`, `ula-input-diag`, `ula-gpu-diag`, `ula-rt-test`, `ula-time-ctl`, `ula-av-diag`): all 15 domain helpers done.
  - **M4**: FreeBSD / OpenBSD PAL (`internal/pal/`, `doas`, `pf`, `rc.d`, Capsicum / `pledge`+`unveil`).
  - **M5**: `ula doctor` done ([`internal/doctor`](internal/doctor/checks.go); update its tables when you add a unit or installed file; helpers and capabilities come from [`internal/helpers`](internal/helpers/helpers.go); `go test ./internal/doctor ./internal/helpers` compares both with `helpers/`, `install.sh`, the Dockerfile, the `Makefile` and the helper tables and counts in the documents); open: hardened `install.sh`, Arch/Debian packages, and bootable rescue ISOs.

---

## 2. Documentation & Spec Map (Read Before Coding)

| Document | Scope |
| :--- | :--- |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | Master system architecture, multi-UID split, IPC sockets, `:99` virtual screen, `BrainBackend`, and cross-OS PAL strategy |
| [`PRIVILEGE_TIERS.md`](PRIVILEGE_TIERS.md) | Tier A / B / C rules, forbidden groups, Landlock/`seccomp-bpf` confinement, Tier C root broker, `polkit`, `udev`, and 5-layer DLP |
| [`PROMPT_AND_CONTEXT.md`](PROMPT_AND_CONTEXT.md) | 5-block KV-cache-aligned prompt engine, `/var/lib/ula/context/*.kv`, JIT tool loading, and `>30`-line output slicing |
| [`plans/MVP_PLAN.md`](plans/MVP_PLAN.md) | Active Phase 2 Linux + BSD roadmap (Milestones 1–5) and verification gates |
| [`plans/specs/README.md`](plans/specs/README.md) | Universal helper binary contract (`0..4` exit codes, Landlock/`seccomp`, DLP) and index of all executable specs |
| [`plans/README.md`](plans/README.md) | Hub linking UML diagrams (`plans/UML/`), user stories (`plans/user_stories/`), specs, POC/MVP plans, and presentation |
| [`plans/presentation/README.md`](plans/presentation/README.md) | 10-minute offline HTML5/Markdown slides + 5-minute interactive demo (`run-demo.sh`) |
| [`docs/`](docs/) | **User** documentation (Zensical site + man page sources in `docs/man/`). Update it with every user-visible change; regenerate `man/` with `make man` and check with `make man-check docs`. Keep design notes in `plans/`, not here. |

---

## 3. Repository Layout

```text
UserLevelAssistant/
├── cmd/
│   ├── ulad/               # Control-plane daemon (LLM router, DLP, store, Web UI, streamer, IPC)
│   ├── ula-worker/         # UID ula worker polling /run/ula/worker.sock & owning :99 X11 session
│   ├── ula-tierc-broker/   # Root Tier C executor in ula-worker.slice (ulad-only SO_PEERCRED)
│   └── ula/                # Operator CLI over /run/ula/operator.sock (ask, status, approve, rollback, secret, auth, token, doctor)
├── internal/
│   ├── auth/               # Web UI operator token & RFC 8628 OAuth device-code flow
│   ├── brain/              # BrainBackend (demo, http_api, oauth_device, cli_bridge, local_lan) + failover
│   ├── context/            # KV-cache prompt assembler, FactSheet, JIT tools, action ledger
│   ├── dlp/                # Layer 3 DLP scrubber (vault Aho-Corasick + PEM/JWT/hash regexes)
│   ├── docindex/           # Renders and indexes local man/info/package docs for ula-doc (via doc-proxy.sock)
│   ├── doctor/             # `ula doctor`: read-only installation health & security checks (Linux)
│   ├── helpers/            # The table of helper facts: tier, capabilities, approval and replay rules
│   ├── ipc/                # SO_PEERCRED Unix socket servers/clients (operator, worker, doc-proxy)
│   ├── replay/             # audit.jsonl, session.log, terminal.cast, reproduce.sh, .tar.gz export
│   ├── settings/           # /etc/ula/config.toml parser shared by ulad and ula doctor
│   ├── store/              # Crash-safe atomic task & quota checkpoint persistence
│   ├── stream/             # On-demand FFmpeg x11grab streamer (/stream.ts, /stream.mjpeg)
│   ├── tierc/              # Tier C broker client, allowlist & env sanitizer
│   └── webui/              # Web UI API + go:embed of dist/ (ula-dashboard build, pinned via DASHBOARD_REF; never edit dist/ by hand)
├── helpers/
│   ├── common/             # Shared sandbox & validator library (ula_sandbox.h / ula_sandbox.c)
│   ├── tier_a/             # Unprivileged helpers (see, gui, launch, doc, slice, hw-probe, fs)
│   ├── tier_b/             # Scoped setcap/setgid/D-Bus helpers (dmesg, pci, net, sock, fw, journal, svc, uinput)
│   └── tier_c/             # Narrow root helpers (etc-snapshot, etc-patch, pkg-install)
├── configs/                # systemd units/slice (incl. ula-tierc-broker), polkit, udev, nftables, i3.conf, config.toml, tmpfiles
├── scripts/                # install.sh, ula-x11-session, ula-x11-panel.py, watch-poc.sh
├── deploy/docker/          # Debian :99 sandbox Dockerfile + docker-compose.yml
├── tests/                  # Helper, daemon, security-boundary, E2E POC, and MVP Milestone 1 suites
├── docs/                   # User documentation (Zensical) and man page sources (docs/man/*.md)
├── man/                    # Generated man pages (make man); do not edit by hand
├── plans/                  # POC_PLAN.md, MVP_PLAN.md, specs/, UML/, user_stories/, presentation/
└── uml/                    # Full architecture_uml.drawio & architecture_uml.webp
```

---

## 4. Non-Negotiable Architectural & Security Invariants

1. **Multi-UID & IPC Isolation**:
   - `ulad` (`UID ulad`, `GID ula-net`) owns LLM network egress, vault/DLP scrubbing, task store, documentation proxy, Web UI, and video streaming.
   - `ula-worker` (`UID ula`, `ula-worker.slice`) runs `:99` X11 and C helpers with zero outbound IP egress (on-link TTL-1 ICMP excepted).
   - Human operators (`GID ula-operator`) connect to `/run/ula/operator.sock` verified via kernel `SO_PEERCRED`. **Never** allow `UID ula` to access `operator.sock`, join `ula-net`, or `ptrace` / inspect `ulad` memory.
2. **Zero-Root-First 3-Tier Ladder**:
   - **Never** add raw package managers (`apt`, `apt-get`, `dpkg`, `pacman`), raw block tools (`dd`, `mkfs`), shells, or monolithic root wrappers to the Tier C rows in [`internal/helpers/helpers.go`](internal/helpers/helpers.go) or to [`configs/90-ula.rules.polkit`](configs/90-ula.rules.polkit), and **never** give `UID ula` any `sudo`/`doas` rights (Tier C runs only via `ula-tierc-broker` for `UID ulad`).
   - **Never** add user `ula` to forbidden groups: `root`, `wheel`, `sudo`, `adm`, `systemd-journal`, `shadow`, `input`, `uinput`, `disk`, `kmem`, `docker`, `lxd`, `ula-operator`, `ula-net`.
3. **5-Layer Zero-Secret-Exposure & DLP**:
   - Plaintext secrets must **never** enter LLM prompts, terminal buffers, logs, `audit.jsonl`, `terminal.cast`, `state.json`, Web UI payloads, `reproduce.sh`, or git snapshots.
   - Always pass secrets as opaque `{{ULA_SECRET:<name>}}` handles, substitute them strictly in root memory inside Tier C `ula-etc-patch` (`0600`), scrub outbound text through [`internal/dlp`](internal/dlp/scrubber.go), and **never** commit `*.vault`, `*.token`, `*.key`, `*.psk`, or `*.pem` (enforced by [`.gitignore`](.gitignore)).
4. **Virtual Display Isolation**:
   - `ula-see`, `ula-gui`, and `ula-launch` must accept strictly `:99` or loopback `127.0.0.1:99`—never `:0` or a human Wayland/X11 session.
   - `ula-uinput` must hardcode USB/input ID `ffff:0099` pinned to `ID_SEAT=seat-ula` via [`configs/90-ula.rules.udev`](configs/90-ula.rules.udev).
5. **Zero-Idle Streaming & O(1) KV-Cache Prompts**:
   - Keep [`internal/stream/streamer.go`](internal/stream/streamer.go) strictly on-demand (`0%` idle CPU when 0 viewers are connected) and returning HTTP `503` when capture yields 0 bytes so the dashboard's live-desktop view can show its no-signal state cleanly.
   - Keep [`internal/context/prompt.go`](internal/context/prompt.go)'s static-to-dynamic 5-block prefix invariant (Blocks 1–3 stable across turns) and `>30`-line deterministic output slicing.

---

## 5. Coding Standards & Contracts

### Go (`cmd/`, `internal/`)
- **Stdlib plus `golang.org/x/sys` (`go 1.22`)**: [`go.mod`](go.mod) has exactly one approved dependency, `golang.org/x/sys` (pinned at v0.30.0, the last release that supports go 1.22), used only for BSD/macOS peer credentials in `internal/ipc/peercred_*.go`. Do not add other modules unless explicitly approved.
- Always compile and test with `CGO_ENABLED=0`.
- Inside [`internal/webui/webui.go`](internal/webui/webui.go), `indexHTML` is parsed by Go `html/template`; escape any literal double-brace placeholders as `{{"{{"}}...{{"}}"}}`.

### C Helpers (`helpers/`)
- Must compile cleanly with `-std=gnu11 -O2 -Wall -Wextra -Werror -Ihelpers/common` (`-lm -ldl`) with **zero warnings**.
- **Mandatory Startup Confinement Sequence** (using [`helpers/common/ula_sandbox.h`](helpers/common/ula_sandbox.h)):
  1. `dlopen()` any required shared libraries first (e.g., `libX11.so.6`, `libXtst.so.6` in `ula-see` / `ula-gui`) before `seccomp-bpf` blocks `execve`/opens.
  2. `ula_sandbox_init_no_new_privs()` (`PR_SET_NO_NEW_PRIVS`).
  3. `ula_sandbox_keep_only_caps(...)` (drop unneeded capabilities).
  4. `ula_sandbox_apply_landlock(...)` (restrict VFS access strictly to required subtrees).
  5. `ula_sandbox_install_seccomp(...)` (block `execve`, `ptrace`, unauthorized sockets/syscalls).
- **Standard Exit Code Contract (`0..4`)**:
  - `0` (`ULA_EXIT_OK`): Success.
  - `1` (`ULA_EXIT_ERR`): Operational failure.
  - `2` (`ULA_EXIT_USAGE`): Invalid CLI arguments or schema rejection.
  - `3` (`ULA_EXIT_POLICY`): Security policy / hardcoded denylist violation (emit `SECURITY_DENY: ...` to stderr).
  - `4` (`ULA_EXIT_UNAVAIL`): Prerequisite or platform backend unavailable.
- **No Shell Escape & Strict Input Validation**: Never call `system()` or `/bin/sh -c`; validate paths lexically and via `realpath()` / `O_NOFOLLOW` plus shared helpers in `ula_sandbox.h` (`ula_has_path_traversal`, `ula_has_shell_metachars`, `ula_is_protected_unit`, `ula_is_protected_etc_path`, etc.).
- **Test-Only Environment Overrides**: Gate overrides such as `ULA_TEST_ETC_ROOT`, `ULA_VAULT_PATH`, and `ULA_MOCK_DRYRUN_OUTPUT` strictly behind `geteuid() != 0`.

### Checklist for Adding a New Helper
1. Read its specification in `plans/specs/` first. Then measure on a real kernel (the VM) which capabilities each step needs before writing code: the specs of unbuilt helpers were written from documentation, and `ula-smart-diag`'s (too little) and `ula-power-thermal`'s (too much) were wrong.
2. Implement the C helper under `helpers/tier_{a,b,c}/` using `ula_sandbox.h`.
3. Wire it into:
   - [`Makefile`](Makefile)
   - [`internal/helpers/helpers.go`](internal/helpers/helpers.go): one row with its tier, capabilities or group, approval rule, replay rule and a title for the operator. The dashboard shows it from `GET /api/helpers`, so it needs no change for a new helper. `ulad`, `ula-worker`, `ula-tierc-broker`, `ula doctor` and `reproduce.sh` read it; never write these facts down again in Go. Add its actions to [`cmd/ulad/approval_golden_test.go`](cmd/ulad/approval_golden_test.go) and review the difference in `testdata/approvals.golden`: it shows what the operator is asked about
   - [`internal/context/prompt.go`](internal/context/prompt.go) tool schemas (core vs. JIT)
   - [`internal/replay/replay.go`](internal/replay/replay.go) (only if its step in `reproduce.sh` needs more than the plain command)
   - [`scripts/install.sh`](scripts/install.sh) & [`deploy/docker/Dockerfile`](deploy/docker/Dockerfile) (`chmod`/`setcap`/ACLs)
   - [`configs/ula-tierc-broker.service`](configs/ula-tierc-broker.service) (**Tier C only**; root broker accepting jobs from `UID ulad` only)
4. Add both positive functional tests and negative boundary tests (`exit 3`) in `tests/`.
5. Update `ARCHITECTURE.md`, `PRIVILEGE_TIERS.md`, `PROMPT_AND_CONTEXT.md`, and `plans/MVP_PLAN.md` in lockstep. `go test ./internal/helpers` fails while a list, privilege or count there disagrees with the table. Do not add new counts: write "all helpers".

---

## 6. Build, Test & Verification Commands

| Task | Command |
| :--- | :--- |
| Build all C helpers & Go binaries | `make build-helpers build-go` |
| Go unit tests & static vet | `CGO_ENABLED=0 go test ./internal/... ./cmd/... && CGO_ENABLED=0 go vet ./...` |
| Helper suite (Milestone 1) | `make test-milestone1` |
| Daemon & Go suite (Milestone 2) | `make test-milestone2` |
| Security boundary suite | `make test-security` |
| MVP Milestone 1 suite | `make test-mvp-m1` |
| **Everything, before a pull request** | `make test-mvp` |
| Go tests with the race detector | `make test-race` |
| Security suite with memory checks (ASan/UBSan) on the C tests | `make test-sanitize` |
| Shell script lint (install `shellcheck`) | `make lint` |
| Helpers with CI's compiler checks and older kernel headers | `make check-portable` |
| Full POC E2E suite | `make test-poc` |
| Interactive presentation demo (offline) | `bash plans/presentation/run-demo.sh --local --auto` |
| Check Tier C broker & no-sudo invariants | `bash tests/security_boundary_test.sh` |
| Docker `:99` sandbox | `make docker-up` / `make docker-watch` |

---

## 7. Common Pitfalls & Environment Gotchas

- **Running GUI helpers from a host desktop terminal**: `ula-gui` and `ula-see` inspect `DISPLAY` and reject `:0` with `SECURITY_DENY`. Pass `DISPLAY=:99` explicitly when testing outside `ulad`.
- **Retrieving the Web UI operator token**: Run `ula token` (or `docker exec ula-poc-sandbox ula token` in Docker; local runs store `<run-dir>/webui.token`). Never hardcode or print tokens in logs or docs.
- **Headless hosts without `Xvfb`**: When `Xvfb` is absent, `/stream.mjpeg` returns `HTTP 503` and the dashboard's live view shows "no signal"; task logs and the step list still work. Use `--docker` (or install `xorg-server-xvfb`) for live X11 video + VLC `/stream.ts`.
- **Documentation lockstep**: Never claim a feature or helper is implemented unless it exists in code and passes its build/test checks; keep specs and `plans/MVP_PLAN.md` aligned with every code change.

---

## 8. Several Sessions, One Board

Development runs in more than one session, on different machines. They share only GitHub, so whatever another session must know belongs in the repository, not in a session's memory. [`TODO.md`](TODO.md) is the task board; `scripts/task` changes it on `origin/main` at once and never touches the working tree.

**Once per machine**: `scripts/task init <name> [--has vm,arch-vm,hw]`

**GitHub Project (optional)**: [ULA roadmap](https://github.com/users/reDEIfabbri/projects/2) shows the board as a Kanban. It is a copy: `scripts/task` updates it after every change on a machine set up with `gh auth refresh -h github.com -s project` (the operator does this) and `git config ula.project reDEIfabbri/2`. Cards changed by hand are overwritten. After a change from a machine without this setup, or after a warning, run `python3 scripts/project_sync.py`.

**Every task**:
1. `scripts/task next`, then `scripts/task claim <id>`. If the claim is refused, take another task. Work on nothing that is not claimed; add missing work with `scripts/task add`.
2. `git fetch && git switch -c task/<id>-<slug> origin/main`. One task per branch.
3. Build, test and document it (§5, §6). Rebase on `origin/main`, then run `make test-mvp`.
4. Push the branch, open a pull request that names the task, and run `scripts/task review <id>`. When CI is green on the last commit and `git diff --stat HEAD...origin/main` shows nothing but `TODO.md`, merge it (squash); otherwise rebase and let CI run again. If CI fails, fix that before anything else.
5. After the merge: `scripts/task done <id> <commit>`, in its own step after you have seen the commit on GitHub. For work in another repository: `<owner>/<repo>@<commit>`. Give up a task with `release`, or `block` it with the reason.

**Ask the operator first** (the pull request stays open until they answer):
- Changes to a security boundary: a new capability, group, setuid bit or root helper that its spec does not already list; anything that loosens the sandbox (`ula_sandbox.*`, `ula_tool.*`), the broker, approval rules, egress rules, polkit/udev rules, DLP, secrets, or authentication. Making one of them stricter is fine.
- Releases and tags, repository settings, rewriting history, new dependencies.
- Physical hardware, and tasks that need `operator`.
- Unfixed security holes: tell the operator only, not the board, an issue or a pull request.

**Rules**:
- Only board changes are pushed to `main` directly, and without asking. Code goes through a branch.
- Never push to, rebase or delete another session's branch, and never take over its task without the operator's word.
- New helpers all add lines to the same lists (`Makefile`, `install.sh`, `internal/helpers/helpers.go`, helper counts in the documents). In a conflict keep both sides, then correct the counts and run the tests again.
- The Web UI has its own repository and board: `docs/SYNC_PLAN.md` in ula-dashboard. From here, edit only that file there.
