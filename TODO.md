# Task board

Shared by all development sessions. The board that counts is this file on `origin/main`. **Do not edit the table by hand**: `scripts/task` makes every change, so that two machines never take the same task. How to work with it: [AGENT.md §8](AGENT.md#8-several-sessions-one-board).

- **State**: `open` → `doing` → `review` → `done`, or `blocked`.
- **Owner**: session and date of the claim; for `done`, session and commit.
- **Needs**: what the machine must have (`vm` = Debian test VM, `hw` = physical hardware to test on). `operator` = a person decides or helps, so no session takes it alone.
- **After**: tasks that must be done first.
- The order is the priority. This file is public: no private data, and no unfixed security holes.

| ID | State | Owner | Area | Needs | After | Task |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| T01 | done | laptop ff462e2 | helper | vm | - | `ula-lynis` and `debsums` / `pacman -Qkk` as confined read-only tools (`ula_tool.c`); write the spec first |
| T02 | done | laptop ab8ea11 | helper | vm | - | `ula-dmi-acpi` (spec in `plans/specs/02_tier_b/`) |
| T03 | done | laptop 8ba4a3e | install | vm | - | `install.sh --uninstall` |
| T04 | done | laptop 849725e | helper | vm | - | `ula-crash-irq-diag` |
| T05 | done | desk ff7a466 | core | - | - | Fetch ledger: cap or prune it (it grows by one line per download and is loaded into memory) |
| T06 | done | laptop 284a6d1 | helper | vm | - | `ula-power-thermal` |
| T07 | done | laptop 54f679b | test | - | - | `make test-mvp`: run all suites; and a local build check with the CI compiler settings (`_FORTIFY_SOURCE=3`, kernel headers before 6.10) |
| T08 | done | laptop 5b227cc | helper | vm | - | `ula-usb-ctl` |
| T09 | done | desk 30a9ed1 | core | - | - | `ula fetch-log` command (data and Web API exist); optional approval per download for `mode = "any"` |
| T10 | done | laptop 8cae9c2 | helper | vm | - | `ula-kmod` (Tier C, always asks) |
| T11 | done | laptop b374240 | helper | vm | - | `ula-mount-ctl` (Tier C) |
| T12 | done | laptop f4a9d96 | helper | vm | - | `ula-input-diag` |
| T13 | done | laptop a0c6d1d | helper | vm | - | `ula-gpu-diag` |
| T14 | done | laptop 8f8af38 | helper | vm hw | - | `ula-bt-ctl` |
| T15 | done | laptop 82eced6 | helper | vm hw | - | `ula-av-diag` |
| T16 | done | laptop a7ad334 | helper | vm | - | `ula-rt-test` |
| T17 | done | desk 7da7cbe | core | - | - | `ulad` writes `/run/ula/time-hint` from the `Date` header of verified LLM responses |
| T18 | done | laptop b926753 | helper | vm | T17 | `ula-time-ctl`; access to the RTC node differs between distributions, so measure first |
| T19 | done | laptop 004277e | test | vm | - | `ula-fs-diag`: test NTFS, F2FS, ZFS, squashfs, ISO and BitLocker images |
| T20 | done | laptop 863ebb7 | helper | vm | - | `ula-fsck`: try ext backup superblocks; clean up old undo files; test a repair longer than 14 minutes |
| T21 | done | laptop e63cd16 | helper | vm | - | Data recovery with `ddrescue` / `testdisk`: spec first |
| T22 | done | desk 183f928 | helper | vm | - | Memory, load and network tests (`memtester`, `stress-ng`, `iperf3`): spec first |
| T23 | open | - | test | hw operator | - | `ula-smart-diag`, `ula-fs-diag` and `ula-fsck check` on physical disks |
| T24 | done | laptop 4799f15 | core | vm | - | `ula-etc-patch`: validators for deb822 `.sources`, `systemd/network/*.network`, `iwd/*.psk` |
| T25 | done | laptop f5d7446 | packaging | arch-vm | - | `pacman -Sy` through the broker and the download proxy |
| T26 | open | - | install | manjaro-vm | - | Install on Manjaro; `ula doctor` must pass, including the display access check |
| T27 | done | laptop 1ab6981 | packaging | arch-vm | - | AUR: fetch PKGBUILD sources with `ula-fetch`, build offline as `ula`, hand over to `ula-pkg-local` |
| T28 | done | laptop 33baab8 | packaging | vm | T03 | Debian `.deb` |
| T29 | done | laptop 28b890a | packaging | arch-vm | T03 | Arch `PKGBUILD` |
| T30 | done | desk 2863696 | packaging | vm | T28 T29 | Bootable rescue images |
| T31 | done | desk db34881 | dashboard | - | - | Text field for the denial reason (`reason` in `POST /api/approve`, feature `deny_reason`): post the contract in the ula-dashboard `docs/SYNC_PLAN.md` |
| T32 | done | desk 4c1a5ed | docs | - | - | Shorter `ARCHITECTURE.md`; it repeats the specs |
| T33 | done | laptop acd6c8c | docs | - | - | Replace Material for MkDocs before its end of life (2027-05-05), e.g. with Zensical |
| T34 | open | - | bsd | - | - | Capsicum and `pledge` / `unveil` in `helpers/common/ula_sandbox.c`, so that helpers compile outside Linux |
| T35 | open | - | bsd | bsd-vm | T34 | `internal/pal/`, `doas`, `pf` and `rc.d` for FreeBSD and OpenBSD (`MVP_PLAN.md` Milestone 4) |
| T36 | open | - | windows | windows-vm | T35 | IPC with caller checks, and a test of the screen options (`CROSS_PLATFORM_PLAN.md`) |
| T37 | done | desk d864af6 | core | operator | - | Decide: should `ula-worker` enforce the access list of `:99`, or is the `ula doctor` check enough? |
| T38 | open | - | later | operator | - | Dashboard remote operation (`CROSS_PLATFORM_PLAN.md` §4.7.2) |
| T39 | open | - | later | operator | - | macOS Network Extension egress filter (§4.12) |
| T40 | open | - | later | operator | - | Local models; Tailscale access to remote models and the dashboard |
| T41 | open | - | later | operator | - | Compatibility: cloud VMs, Proxmox VE, Kubernetes pods, LXC |
| T42 | done | laptop 827da35 | test | - | - | Flaky `cmd/ulad` task tests: the temporary directory is deleted while `ulad` still saves the finished task |
| T43 | done | laptop 6c215a5 | ci | - | - | CI review: race detector, memory checks for the C helpers, script lint, time limits, clearer failures |
| T44 | done | desk e5643e9 | docs | - | - | Show the board as a GitHub Project: `scripts/project_sync.py` copies `TODO.md` to it (one way) after every `scripts/task` change |
| T45 | done | desk dd3d049 | dashboard | - | - | Pin ula-dashboard `4411518` (D15): Policy page, approval card and helper catalog follow the current approval rules |
| T46 | done | desk 141bf94 | dashboard | - | - | Pin ula-dashboard `8a32bd4` (D14): deny an action with a reason |
| T47 | done | desk ula-dashboard@6298781 | dashboard | - | - | CI in the ula-dashboard repository: type check, tests and build on every pull request |
| T48 | done | desk 0f87b58 | ci | - | - | `scripts/task done` refuses a commit that changes only `TODO.md` (T31 was closed with its claim commit) |
| T49 | done | desk 52fca72 | daemon | - | - | One Go table for the facts of each helper (tier, capabilities, approval rule, replay); `ulad`, `ula doctor` and the replay code read it. Tests show that approvals do not change. Changes approval code: the operator reviews it |
| T50 | done | desk 7416e79 | dashboard | - | T49 | Serve the helper table and the approval rules (`GET /api/helpers`), and remove the copies in ula-dashboard; before D16 |
| T51 | done | desk f790d46 | ci | - | T49 | CI compares the helper table with `install.sh`, the Dockerfile, the spec index and the helper counts in the documents |
| T52 | done | desk 365bd3f | helper | - | - | `ula-pkg-install` and `ulad` read `--dry-run` the same way; more than 64 packages are refused |
| T53 | done | laptop 8cce478 | ai | - | - | Describe `ula-pkg-local`, `ula-fw-install` and `ula-cert-op` in the prompt (JIT tool lines): the AI is never told that they exist. Then remove them from `notInPrompt` in `internal/helpers/copies_test.go` |
| T54 | done | laptop 4109356 | helper | - | - | `ula-fsck`: check the root directory itself before a backup superblock counts (T20 follow-up; `main` is red without it) |
| T55 | done | desk bdfe33d | docs | - | - | Test VM guide: fill in the SSH key automatically, and say how to add one to a running VM |
| T56 | blocked | laptop | helper | - | - | Test ula-recover on a physical disk: bad sectors, a disk above 1 TB, one that is unplugged during the copy (needs the operator's hardware) **Blocked:** needs hw and operator: a physical disk that may be read, together with T23 |
| T57 | open | - | core | vm operator | - | `ula-etc-patch`: Wi-Fi profiles for iwd. They are in `/var/lib/iwd`, outside `/etc` and its snapshots, so the operator decides first |
| T58 | done | desk fc6f31e | webui | - | - | Pin ula-dashboard 8dfa6c9: downloads that ask for approval (D16) |
| T59 | done | desk d864af6 | core | vm | - | ula-worker enforces the access list of `:99`: check it after the desktop starts, and stop the desktop if other users could connect. The operator decided this on 2026-12-31 (T37) |
| T60 | done | desk 0f34c7b | core | - | - | Extend the secret patterns in `internal/dlp`: private key blocks of every kind and API keys with a well-known prefix |
| T61 | open | - | packaging | operator | - | pacman: also allow the hosts of mirror lists that `pacman.conf` includes from other files (EndeavourOS, CachyOS); widens the egress rules, so the operator decides |
| T62 | done | desk 4152cc5 | packaging | vm | T30 | Rescue image: optional profile built into the image (network, AI provider, ULA settings, keyboard), encrypted with a passphrase; unencrypted only on request. Operator decided 2027-01-01; the pull request waits for the operator |
| T63 | done | laptop ec174b9 | packaging | vm | T62 | Rescue image: export the settings of a running system to an encrypted profile, and import one |
| T64 | done | desk b7ef414 | daemon | - | - | Optional prompt history for audits: keep the complete scrubbed prompts and model answers of each task, off by default, with a retention time; include them in `ula export`. Spec first |
| T65 | done | desk 7750224 | packaging | vm | T30 | Rescue image: optional dashboard on the computer itself (a browser without a desktop, started by the operator). Measure size and memory first |
| T66 | done | desk 329ba30 | daemon | - | - | `ulad` renews OAuth access tokens with the stored refresh token: `RefreshAccessToken` is never called, so an `ula auth login` session ends when its first token expires |
| T67 | done | desk 892305d | daemon | - | - | Guided login for AI subscriptions: start the login of the official CLI (`agy`, `claude`, `codex`) as `ulad` with its own home directory, instead of copying login folders. Check the terms of each provider first; spec first |
| T68 | done | laptop 00e8802 | packaging | arch-vm | - | Installing again (install.sh, packages) gives workspace/downloads to ula, so every later ula-fetch fails until the folder is removed |
| T69 | done | laptop 977e613 | security | operator | - | ula-fetch cannot download GitHub releases: the redirect carries GitHub's own short-lived token, which the DLP patterns refuse. Check redirects only for stored secrets? |
| T70 | done | laptop 0978816 | daemon | - | - | The model chosen with `ula pref set backend` or in the Web UI is not used again after `ulad` restarts: save its URL and model too, and load them. Never send prompts to another host than the one that was chosen |
| T71 | done | desk 66eccf7 | daemon | - | - | The built-in OpenRouter models no longer exist (`anthropic/claude-3.7-sonnet` and both `:free` ones): use current ones, and add a check that compares the built-in models with the public model list |
| T72 | done | desk 359c69b | tests | - | - | Evaluation with real models: a few small tasks with free OpenRouter models in a throwaway sandbox, nightly or by hand, never a merge gate; rules of ULA (approvals, no secret in a prompt) are checked, the work of the model is scored. Spec first |
| T73 | done | laptop e57c7a2 | test | - | - | TestQuery (internal/x11) leaves display files behind; after about 19 runs it uses display :0, the developer's own desktop |
| T74 | done | desk 6dc3a68 | daemon | - | - | `ula-etc-patch` with a relative `--template` that does not exist gets a made-up Wi-Fi file (`prepareHelperArgs`, for the demo planner) with every model: look in the workspace too, and make one up only for the demo backend |
| T75 | done | desk 91b4e15 | daemon | - | - | An answer without a tool ends the task as `POLICY_DENY: disallowed tool ""`. Nemotron sends `{"thought":…},{"tool":…}` as two objects and `ParseDecision` takes the first (evaluation run 53221166636, 2 of 4 tasks): prefer the object with a tool, and ask again when there is none |
| T76 | done | desk f88b3b3 | tests | - | T72 | Evaluation with real models, second part: remaining scenarios, average of 7 runs, Docker sandbox; wait longer after HTTP 429 (Gemma was never evaluated in the first run); do not count an answer without a tool as valid |
| T77 | done | desk 3518ea5 | dashboard | - | - | Pin ula-dashboard `aa18578` (D18: no retired models) |
| T78 | done | desk b5cd1c9 | helpers | operator | - | Decide: may `ula-etc-patch` read templates from `/var/lib/ula/workspace`? The prompt sends the AI there (`FSMAP=ws=`) and `ula-fs` writes there, but the root helper accepts only `/home/ula`, `/tmp/ula-work` and task `patches/`, so on an installed system such a patch is refused (seen in the code during T74; confirm in the VM). `ula-fw-install` already accepts the workspace |
| T79 | done | desk 983e9b7 | helpers | - | - | `ula-fs write` stores a double-escaped `\n` as text: a 4-line settings file became one comment line, and `ula-etc-patch` then wrote it to /etc (evaluation run 53225829284, `change-setting`; the preview did show added=1 removed=4). Warn the AI or refuse when one-line content holds a literal `\n`, and accept a relative path as relative to the workspace |
| T80 | done | desk b5cd1c9 | helpers | - | - | `ula-etc-patch` reads templates from `/var/lib/ula/workspace` (operator decided T78 on 2027-01-02: yes); only single-link files owned by `ula` or `ulad` |
| T81 | done | desk 14f2104 | tests | - | - | Findings of the nightly evaluation 53279552188: drop "Read a file back before you apply it" from the prompt (Nemotron read its file 5 times and ran out of steps), and count a task that ends with a timeout of the model as not evaluated |
| T82 | done | laptop fedc142 | packaging | vm | T63 | Rescue image: build one from an exported profile (make iso-debian PROFILE=FILE.age), run boot-test.py with RESCUE_PASSPHRASE and RESCUE_IMPORT, and connect to a network with a loaded connection. Needs 6 GB of free disk space |
| T83 | done | desk 1c3f5ed | packaging | - | - | Guide: a walkthrough for testing the rescue image, first in a virtual machine and then on a real computer |
| T84 | done | desk 016a851 | test | - | - | Flaky `ula-recover` test ("the tool dies with its supervisor"): an earlier supervisor that is still exiting is taken for the one to kill |
| T85 | review | desk 2027-01-02 | daemon | - | - | ULA Connect: the official AI app (Claude Code, `agy`) stays in charge and uses ULA as an MCP plugin. Spec, and a read-only prototype: the app runs as its own user `ula-app`, which can reach only the internet and `connect.sock`. The operator reviews it |
| T86 | done | desk f624481 | packaging | - | - | Rescue image in two editions, Home (dashboard at start, network login in the dashboard, ULA Connect) and Pro (console, profiles, as now), from one build; spec first, after the operator has decided on ULA Connect |
| T87 | done | laptop a48e5c4 | helpers | - | - | ula-crash-irq-diag --irq sometimes exits 4 when memory is short: the kernel drops the /proc/interrupts entry its Landlock rule is tied to |
| T88 | open | - | helpers | - | - | Check the other helpers whose Landlock rules name single files below /proc (ula-kmod, ula-net-ctl, ula_tool.c and others): the rule stops matching when the kernel drops the entry; drop_caches in a VM shows it |
| T89 | review | desk 2027-01-02 | helpers | - | - | ula-journal reads the systemd journal (`--boot`, `--since`, `--priority` too), so that an app or the AI can see why a service failed; `ula-svc status` for protected units. Update the spec first, the operator reviews it |
| T90 | doing | desk 2027-01-02 | helpers | - | - | `ula-net-ctl`: refuse `link-down` (and a restart of NetworkManager?) when it would cut the only connection, as the spec says but the code does not; build `wifi-scan` |
| T91 | open | - | daemon | - | T85 | ULA Connect: the terminal of the AI app in the dashboard, as `rescue_editions.md` section 4 says: socket unit, `ulad`, page with xterm.js, QR code for signing in. Off by default |
| T92 | open | - | daemon | - | - | Network page of the Home rescue image (`rescue_editions.md` section 3): `ulad` lists and joins Wi-Fi networks through NetworkManager; the polkit rule is only in that image |
