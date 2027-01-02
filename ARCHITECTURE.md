# UserLevelAssistant (`ula`) — Architecture

This document explains how the parts of ULA fit together, which rules hold everywhere, and why. It does not repeat the details:

| For | Read |
| :--- | :--- |
| Every helper, its privileges and limits | [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md), [plans/specs/](plans/specs/README.md) |
| The prompt, the fact cache and output slicing | [PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md) |
| Configuration files, polkit, firewall, systemd units | [os_configs_and_policies.md](plans/specs/04_system_and_deploy/os_configs_and_policies.md) |
| What is planned, and what is done | [plans/MVP_PLAN.md](plans/MVP_PLAN.md), [TODO.md](TODO.md) |
| Other operating systems | [plans/CROSS_PLATFORM_PLAN.md](plans/CROSS_PLATFORM_PLAN.md) |
| What is enforced today, and known limits | [.github/SECURITY.md](.github/SECURITY.md) |
| Using ULA | [docs/](docs/index.md) |
| A diagram | [architecture_uml.drawio](uml/architecture_uml.drawio) |

---

## 1. Goals

ULA is a local AI system engineer that runs under its own OS accounts, next to a human operator, also on old or unusual hardware. It works with any model or subscription.

1. **One core, native backends**: the daemon, CLI, task queue and Web UI are the same everywhere; user isolation, display and packages are per platform.
2. **Repeatable**: installation is automated, and a finished task can be replayed on another machine without the AI.
3. **Asynchronous**: the AI works in the background; the operator approves what matters.
4. **Documentation first**: local manuals and distribution wikis before guesses.
5. **Safe package changes**: inspect and simulate before installing.
6. **Hardware knowledge**: drivers, firmware and kernel choice for the machine at hand.
7. **Visible**: the AI has its own virtual screen, which the operator can watch; everything is also readable as logs without a graphical login.
8. **No secret reaches the AI**: passwords, private keys and tokens stay out of prompts, logs and the network ([section 4](#4-secrets-and-exfiltration-five-layers)).

---

## 2. Components

```
 Human operator (group ula-operator)
   |  ula CLI              |  browser, VLC           |  VNC viewer
   |  operator.sock        |  127.0.0.1:8420         |  127.0.0.1:5900
   v                       v                         |
+--------------------------------------------------+ |
| ulad          UID ulad, GID ula-net              | |
| tasks, approvals, LLM router, vault, scrubber,   | |      LLM, documentation
| logs, replay, Web UI, stream, download proxy     |-|----> and package hosts
+-----+-----------------------------------+--------+ |
      | worker.sock, doc-proxy.sock       | tierc.sock
      v                                   v          |
+---- ula-worker.slice: no network -------------------------------+
| +-------------------------------+  +--------------------------+ |
| | ula-worker          UID ula   |  | ula-tierc-broker    root | |
| | Tier A and B helpers, X11 :99 |  | Tier C helpers only      | |
| +-------------------------------+  +--------------------------+ |
+-----------------------------------------------------------------+
```

| Program | Runs as | Job | Spec |
| :--- | :--- | :--- | :--- |
| `ulad` | `ulad:ula-net`, not root | Everything that needs the network, a secret or a decision | [ulad.md](plans/specs/00_core/ulad.md) |
| `ula-worker` | `ula:ula` | Runs Tier A and B helpers, owns the desktop `:99` | [ula-worker.md](plans/specs/00_core/ula-worker.md) |
| `ula-tierc-broker` | root | Runs Tier C helpers for `ulad`, nothing else | [PRIVILEGE_TIERS.md §4.1](PRIVILEGE_TIERS.md#41-tier-c-root-broker-ula-tierc-broker) |
| `ula` | the operator | Command-line client | [ula.md](plans/specs/00_core/ula.md), [ula(1)](docs/man/ula.1.md) |

### Sockets

All are in `/run/ula/`. The kernel tells the server who is calling (`SO_PEERCRED`), and that check is the boundary, not the file mode.

| Socket | Server | Accepts |
| :--- | :--- | :--- |
| `operator.sock` | `ulad` | group `ula-operator`; never `ula`, so the AI cannot approve its own actions or change secrets and settings |
| `worker.sock` | `ulad` | `ula` |
| `doc-proxy.sock` | `ulad` | `ula` |
| `tierc.sock` | `ula-tierc-broker` | `ulad` (and root); never `ula` |
| `connect/connect.sock` | `ulad`, only with `[connect] enabled = true` | `ula-app` (and root): read-only helper calls |

### Decisions

- **Go for the programs, C for the helpers.** The Go programs are static binaries (`CGO_ENABLED=0`) without runtime dependencies; `ulad` stays below 15 MB of memory when idle. Helpers are small C programs that confine themselves with Landlock and `seccomp-bpf` before they act.
- **Separate accounts for daemon and worker.** `UID ulad` ≠ `UID ula`, so nothing the AI runs can `ptrace` or signal `ulad`, or read its memory or files.
- **The worker owns the desktop.** `ulad.service` therefore keeps `NoNewPrivileges=yes`, `ProtectHome=yes` and an empty capability set.
- **Helpers are described once**, in [`internal/helpers`](internal/helpers/helpers.go): tier, privileges, approval and replay rules. The daemon, worker, broker, `ula doctor`, replay and dashboard read that table; tests compare the installer and the documents with it.
- **The Web UI listens on loopback only.** Every API and stream route needs the operator token; only the page itself and `/api/auth/*` are public. Requests with a foreign DNS name in `Host` are refused (DNS rebinding).

### Platform abstraction

`ulad` is designed around three platform interfaces: `PrivilegeBackend` (accounts, tiers, snapshots), `VirtualDisplayBackend` (screen, input, stream) and `SystemPackageBackend` (packages, documentation, hardware facts, replay scripts). Only Linux is implemented, for the Debian and Arch families ([section 10](#10-other-operating-systems)). The model side has its own interface, `BrainBackend` ([section 8](#8-models-and-subscriptions-brainbackend)).

---

## 3. Privileges

Every action uses the lowest tier that can do it. Each helper in `/usr/local/libexec/ula/` does one narrow job. [PRIVILEGE_TIERS.md](PRIVILEGE_TIERS.md) lists them all.

| Tier | Privilege | Runs through |
| :--- | :--- | :--- |
| **A** | none: plain `UID ula` | `ula-worker` |
| **B** | one narrow capability, one `setgid` group, or a D-Bus call that polkit allows; never root | `ula-worker` |
| **C** | root, only where the kernel or the package database requires it | `ula-tierc-broker`, after `ulad`'s approval gate |

### Rules

1. **`UID ula` has no path to root.** No `sudo`, `doas` or `sudoers` entry. Tier C helpers are `0700 root:root`, and the broker takes jobs from `ulad` only. This makes the approval gate binding: an earlier design gave `ula` a `sudoers` rule, and the AI could skip the gate from its own shell on `:99`.
2. **The broker runs Tier C helpers and nothing else**, with a fixed environment. No shell, raw package manager, `dd` or `mkfs` ever runs as root on the AI's request.
3. **`ula` is in no powerful group.** `rfkill`, plus optionally `dialout`/`uucp`, is all it gets. The [forbidden groups](PRIVILEGE_TIERS.md#22-explicitly-forbidden-groups) include `video`, `audio`, `render` and `input` (camera, microphone, screen, keyboard), `disk`, `docker`, `systemd-journal`, `ula-operator` and `ula-net`.
4. **Helpers confine themselves first**: no new privileges, only the needed capabilities, Landlock on the needed files, a system call filter. A helper that holds any privilege refuses to run if this fails.
5. **Polkit denies by default.** Polkit authorizes the user, not the program: whatever the rule grants to `ula` also works from the AI's own shell with `systemctl`, `nmcli` or `busctl`, so checks inside `ula-svc` are a convenience, not a boundary. [The rule](configs/90-ula.rules.polkit) grants only what is safe when called directly: lifecycle verbs for the units in `ULA_MANAGED_UNITS`, `reload-daemon`, time zone, NTP, locale and host name, and a few NetworkManager controls. It denies the rest, in particular what leads to root or to secrets: transient units, unit files, `set-environment`, setting the clock, NetworkManager profiles (`GetSecrets` returns stored passwords), `udisks2`, `policykit.exec` and `login1`. [Details](plans/specs/04_system_and_deploy/os_configs_and_policies.md#4-scoped-polkit-rule-etcpolkit-1rulesd90-ularules); `tests/js/polkit_rule_test.js` tests the shipped rule.
6. **Some actions always ask the operator**, whatever `approval_policy` says: package installation, firmware, kernel modules, file system repair and disk recovery. The table in `internal/helpers` decides; `cmd/ulad/testdata/approvals.golden` shows the result.
7. **What was approved is what runs.** For local packages, firmware and `/etc` templates, `ulad` makes its own report or preview, shows it in the request and pins the SHA-256.
8. **`/etc` changes are allowlisted and reversible.** `ula-etc-patch` writes only listed targets, each with its own line validator, between two snapshots by `ula-etc-snapshot`.
9. **Disks are read-only for Tier B.** Formatting and raw writes to devices do not exist as tools. Mounts go under `/run/ula/mounts/` with `ro,nosuid,nodev,noexec`. Only `ula-fsck` may repair, on an unmounted file system and after approval.
10. **Essential packages stay.** An install whose dry run would remove the init system, running kernel, `sudo`, SSH server or core networking is refused.
11. **The clock only moves forward**, to a time that `ula` cannot forge ([ula-time-ctl](plans/specs/02_tier_b/ula-time-ctl.md)).
12. **The firewall covers root helpers too.** The broker is in `ula-worker.slice`, so package scripts cannot get around [layer 4](#layer-4-no-network-for-the-ai).

### Packages

Package managers can stop at a question or a dialog, so ULA always runs them without interaction, and always after a dry run.

- **Repository packages** (`ula-pkg-install`): `ulad`'s proxy downloads; then the installation runs from the cache in an empty network namespace, so package scripts have no network.
- **AUR, DKMS and other local packages** (`ula-pkg-local`): `makepkg` refuses to run as root, so `ula` builds the package unprivileged, without `-s` or `-i`. Dependencies go through `ula-pkg-install`. The operator then sees the metadata, files and full install scripts. `setuid` files and files in protected paths are refused, and the installation is offline.

---

## 4. Secrets and exfiltration: five layers

Passwords, private keys and tokens must not reach the AI, a log or the internet, even with a cloud model. Each layer assumes that the one before it failed.

### Layer 1: the AI cannot read secrets

`ula` is unprivileged, and file modes, Tier B confinement and Tier C path checks deny reading, copying and comparing:

- **Password databases**: `/etc/shadow`, `/etc/gshadow`, `/etc/security/opasswd`; on other systems `/etc/master.passwd`, `/var/db/dslocal/nodes/Default/users/*`, the SAM and LSASS stores.
- **ULA's own secrets**: `/var/lib/ula/secrets.vault` (`0600 ulad`) and `/var/lib/ula-net/` (`0700 ulad:ula-net`, sessions of subscription CLIs).
- **Home directories of people and root**: `~/.ssh`, `~/.gnupg`, `~/.aws`, `~/.kube`, browser stores, keyrings, `.env`, `.netrc`, `.git-credentials` and everything else in them.
- **Private keys and network credentials**: `/etc/ssl/private/`, Let's Encrypt `privkey*.pem`, SSH host keys, WireGuard keys, NetworkManager profiles, `/var/lib/iwd/`, keys in the Windows certificate store.
- **Memory**: `/proc/*/environ`, `/proc/*/mem`, `/proc/kcore`, kernel keyrings.
- **Logs of logins and people**: `auth`, `authpriv` and `sshd` messages and other users' journals.

### Layer 2: secrets are placed without being shown

1. The operator stores a secret with `ula secret set` or in the Web UI. `ulad` is the only writer of the vault. **The vault is plaintext**: it is protected by its mode and the separate accounts, not by encryption. Values that exist only at run time (the Web UI token, an API key from the configuration) are scrubbed but never written to it.
2. The AI sees names only and writes `{{ULA_SECRET:<name>}}` where the value belongs.
3. `ula-etc-patch` fills in the value as root, in memory, in a file with mode `0600`. The operator binds each secret to a target file and a Wi-Fi network (`ula secret bind`); without a matching binding it is refused, so the AI cannot send a password to a network of its choice.
4. `ula-cert-op` makes and installs TLS, SSH and WireGuard keys as root and returns only the public part or a fingerprint.

### Layer 3: everything is scrubbed

Tool output, file excerpts and diffs pass through [`internal/dlp`](internal/dlp/scrubber.go) in `ulad` before they reach the LLM, the Web UI, the narration on `:99` or a log. It replaces every vault value, plain or in Base64, with its handle, and redacts text that looks like a secret, such as private key blocks, tokens, password hashes and `password=` pairs. What a program draws on `:99` itself is not scrubbed; this is one more reason why `ula` never holds a secret.

### Layer 4: no network for the AI

Even an AI misled by a web page or a README cannot send data out.

- **Firewall** ([details](plans/specs/04_system_and_deploy/os_configs_and_policies.md#6-layer-4-worker-egress-firewall-etcnftablesd90-ula-egressnft)): all IP traffic from `UID ula`, and from `ula-worker.slice` without group `ula-net`, is dropped, for every protocol and also to localhost. The exceptions are replies of the local VNC server, X11 to `:99` over loopback, and ICMP that cannot leave the local link (TTL 1). `ula-worker` does not start if the rules cannot be loaded. A second table limits link-layer frames.
- **Downloads** ([guide](docs/guide/downloads.md)): `ulad` downloads on behalf of others, under the operator's `[fetch]` policy: `off`, `allowlist`, `sources` (default) or `any`. Root package jobs use its proxy on `127.0.0.1:3142`, which `ula` cannot reach; the AI asks for a file with `ula-fetch`, which `ulad` runs itself. Both allow only `GET` and `HEAD` (and `CONNECT` for HTTPS), check every redirect, limit the size, refuse a URL that contains a secret, and refuse private addresses unless the host is listed.
- **Documentation**: `ula-doc` reaches a fixed list of documentation sites through `doc-proxy.sock`, read-only, without query strings, redirects to other hosts, or topics that contain a secret.
- **`strict_local_llm`**: allows only LLM servers on loopback, private or Tailscale (`100.64.0.0/10`) addresses, and turns online documentation off.

### Layer 5: history and exports hold no secrets

`/var/lib/ula/config-history.git` is readable by root only and never records password files, private keys or Wi-Fi profiles; those roll back from a root-only copy that is kept for the newest 10 snapshots. `reproduce.sh` and `patches/` keep the `{{ULA_SECRET:<name>}}` handles.

---

## 5. The virtual desktop

The AI's terminal and GUI work happens on `:99`, a desktop of its own: `Xvfb`, `i3`, `tmux` and optionally `x11vnc`, started by `ula-x11-session` ([startup details](plans/specs/04_system_and_deploy/os_configs_and_policies.md#8-virtual-display-99-startup-usrlocallibexeculaula-x11-session--ula-x11-panelpy)).

- **Separate from the human's screen.** `ula-see`, `ula-gui` and `ula-launch` accept only `:99` or its loopback form `127.0.0.1:99` (used when `/tmp/.X11-unix` is not writable), never `:0` or a Wayland session.
- **Closed to other users.** X11 needs a cookie that is new at every start; `ula-x11-session` refuses to start without it. `ula-worker` stops the desktop if anyone else could connect without the cookie, for example after `xhost +`. VNC listens on loopback and needs a random password that members of `ula-operator` can read.
- **Seeing** ([ula-see](plans/specs/01_tier_a/ula-see.md)): from cheap to expensive: window tree, widgets, terminal text and OCR, marked screenshot. Text comes first, so models without vision can work too. Password fields are masked.
- **Acting** ([ula-gui](plans/specs/01_tier_a/ula-gui.md)): clicks target numbered elements, along a curved, human-like pointer path that is easy to follow for a viewer. For programs that ignore synthetic X11 events there is `ula-uinput`, a virtual mouse with the fixed ID `ffff:0099` on its own seat (`seat-ula`), which cannot move the human's pointer or type.
- **Watching** ([guide](docs/guide/live-view.md)): `/stream.ts` for players and `/stream.mjpeg` for the dashboard each run FFmpeg only while someone watches, so an idle stream costs no CPU. Without a picture the answer is `503`, and the dashboard shows "no signal".

The specs of `ula-see` and `ula-gui` say which of their functions are built.

---

## 6. System knowledge

| Need | Provided by |
| :--- | :--- |
| Manuals and wikis | `ula-doc`: installed man, info and package documentation; Arch, Debian and Gentoo wikis, FreeBSD handbook, Debian manual pages; offline copies |
| Packages | dry runs of `apt-get` and `pacman`, `ula-pkg-verify`, and the checks in `ula-pkg-install` |
| Hardware and drivers | `ula-hw-probe` and the Tier B helpers ([matrix](PRIVILEGE_TIERS.md#31-tier-b-capability-matrix-6-domains)); drivers as DKMS or AUR packages, firmware with `ula-fw-install` |
| Kernel choice | `ula-hw-probe --kernel-advisor` ([spec](plans/specs/01_tier_a/ula-hw-probe.md)) |

---

## 7. Logs and replay

Each task has a directory `/var/log/ula/tasks/<task-id>/`. Only `ulad` writes there, after scrubbing; `ula` can read it but not change it, so the AI cannot forge its own record. Other local users have no access.

- The prompt history is not here but in `/var/lib/ula/prompt-history/`, which `ula` cannot read: old prompts must not reach the AI again. It is off by default; see [its spec](plans/specs/04_system_and_deploy/prompt_history.md).
- `audit.jsonl` and `session.log`: every decision, command, result and display action. Read them with `ula logs`, also without a desktop.
- `terminal.cast`: the terminal output with its timing (asciinema).
- `reproduce.sh` and `patches/`: the changes that succeeded, for replay without the AI (`ula export`). Previews and refused actions are left out. Inputs are checked against the SHA-256 that was approved; a missing or different file stops the replay. Keys are generated anew, never copied. [How to replay](docs/guide/approvals-and-rollback.md#replaying-a-task-on-another-machine).

---

## 8. Models and subscriptions (`BrainBackend`)

The model connection lives in `ulad` only. API keys and OAuth tokens are in the vault, sessions of subscription CLIs in `/var/lib/ula-net/`; the Web UI can set a key and tell whether one exists, but never shows it.

| Transport | For |
| :--- | :--- |
| `http_api` | OpenAI-compatible APIs: Gemini, OpenAI, OpenRouter and others |
| `oauth_device` | Subscriptions with a device-code login, for machines without a browser (`ula auth login`); `ulad` renews the tokens itself and sends the refresh token only to the token endpoint of the login |
| `cli_bridge` | Official CLIs of flat-rate subscriptions (`agy`, `claude`, `codex`), and `ollama run` |
| `local_lan` | Ollama, llama.cpp, vLLM or LM Studio on this machine or in the local network |

- **A CLI only thinks.** `cli_bridge` starts the CLI as `ulad`, with its own home directory, no access to tools where the CLI offers that switch, and a scrubbed prompt. Its answer is a proposal like any other and passes the same tiers and approvals.
- **Limits do not lose work.** On a quota error `ulad` tries the next configured provider or saves the task, pauses it and resumes when the limit resets, also after a restart.
- **Small prompts.** Output is sliced and older turns become one-line entries, so the prompt does not grow with the task, and its beginning stays identical for the provider's cache ([PROMPT_AND_CONTEXT.md](PROMPT_AND_CONTEXT.md)).

**ULA Connect** (preview, off by default) is the other direction: an AI provider's own app, signed in with a subscription, calls the read-only helpers as a plugin. It runs as the user `ula-app` in a closed-off area, and `ulad` decides what it may call ([spec](plans/specs/04_system_and_deploy/ula_connect.md)).

Providers, model rotation and CLI flags: [ulad.md](plans/specs/00_core/ulad.md).

---

## 9. Deployment

1. **Installer**: [`scripts/install.sh`](scripts/install.sh) for the Debian and Arch families; it can run again and can uninstall.
2. **Packages**: for Debian and Arch, built from [`packaging/`](packaging).
3. **Container**: [`deploy/docker/`](deploy/docker), a sandbox for trying ULA and for development.
4. **Bootable images**: a Debian rescue image, built from [`deploy/iso/debian-live/`](deploy/iso/debian-live); an Arch image is planned.

Details: [deployment_targets.md](plans/specs/04_system_and_deploy/deployment_targets.md). Roadmap and status: [plans/MVP_PLAN.md](plans/MVP_PLAN.md).

---

## 10. Other operating systems

**Only Linux is implemented.** [plans/CROSS_PLATFORM_PLAN.md](plans/CROSS_PLATFORM_PLAN.md) derives the BSD, macOS and Windows designs from the Linux rules; each spec has a table with its per-platform form. In short:

| | FreeBSD / OpenBSD | macOS | Windows |
| :--- | :--- | :--- | :--- |
| **Root boundary** | the same broker under `rc.d` | the same broker under `launchd` | `ulad-svc`, a service with typed verbs on a named pipe that only `ulad` may open |
| **Tier B** | Capsicum, `pledge` and `unveil`; `doas` | unprivileged probes | a separate service account |
| **Display** | `Xvfb :99` and `i3`, as on Linux | the same, with XQuartz; optionally a separate Aqua session | a separate session, mainly on Windows Server; an opt-in console mode |
| **Packages** | `pkg`, `pkg_add` | `.pkg` through the `pkg-local` flow; Homebrew undecided | `winget download`, then the `pkg-local` flow |
| **Firewall** | `pf` | `pf` | WFP filters |

Two rules hold on every system:

- **The AI's account never gets a direct way to run a Tier C helper**: no `doas` or `sudoers` rule, no pipe access. It would skip the operator's approval.
- **A `doas` rule for Tier B pins every argument, or runs a ULA helper that checks its own.** A rule for a bare system program is never allowed: `pfctl` would accept `pfctl -d` (firewall off), `kldload` any module, and `mount` could cover `/etc`. `install.sh` and `ula doctor` must reject such a rule.
