# Binary Specification: `ula-pkg-install` (Dry-Run-Checked Non-Interactive Package Installer)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-pkg-install` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero direct TCP/UDP egress inside `ula-worker.slice` (package fetches go through `ulad`'s `[fetch]` proxy on `127.0.0.1:3142`, exported as `http_proxy`/`https_proxy` by `ula-tierc-broker --fetch-proxy`; all other egress stays blocked) |

## 2. Purpose & Single Responsibility

Performs passwordless, zero-prompt repository package installation and synchronization (`apt-get`, `pacman -S`) strictly after running an automated dry-run dependency solver check, pre/post `/etc` snapshots, and essential-package cascade protection.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: Runs with `euid == 0` via `ula-tierc-broker` (root service that accepts jobs only from `UID ulad`, after `ulad`'s approval gate).
- **Non-Interactive Environment Enforcement**: Unconditionally sets `DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none`, `NEEDRESTART_MODE=a`, and strips `LD_PRELOAD` / arbitrary `APT_CONFIG`.
- **Egress Preservation**: Remains attached to `ula-worker.slice` so post-install scripts (`postinst` / `.INSTALL`) cannot open arbitrary internet connections; package fetches go through `ulad`'s `[fetch]` proxy, which allows only the hosts permitted by the operator's `[fetch] mode` (`off` / `allowlist` / `sources` / `any`) and `allowed_hosts`. 
- **Offline Install Phase**: Installs run in two phases: the download phase (`apt-get install --download-only` / `pacman -Sw`) fetches through `ulad`'s `[fetch]` proxy; the install phase (`apt-get install --no-download` / `pacman -S` from the cache), where `preinst`/`postinst`/`.INSTALL` scripts and hooks run, gets no proxy variables and a new, empty network namespace (`unshare(CLONE_NEWNET)`, loopback down), so a scriptlet cannot reach the proxy (even by connecting to `127.0.0.1:3142` directly) or anything else. Filesystem Unix sockets (systemd, D-Bus) keep working. If the namespace cannot be created the install is refused (exit `4`).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-pkg-install update [--dry-run]
ula-pkg-install check -- <pkg1> [<pkg2> ...]
ula-pkg-install install [--dry-run] -- <pkg1> [<pkg2> ...]   # at most 64 packages
```

- Package names strictly match `^[a-z0-9][a-z0-9+._-]{0,127}$` (blocks `-o`, `--pre-invoke`, arbitrary `.deb`/`.pkg.tar.zst` paths—local packages must go through `ula-pkg-local`).

### 4.1 `check` and missing tools (operator's rule, 2026-12-29)

`check` reads the package index only (no network, no change, no approval):

| Result | Exit |
| :--- | :--- |
| `PKG_CHECK`, `PKG_PLAN` (sizes, free space, index age), `PKG_ALL`: can be installed | `0` |
| `PKG_UNAVAILABLE`, `PKG_BLOCKED` (dependencies, or pending upgrades on Arch), `PKG_NO_SPACE` | `1` |
| A source without a verified signature (pacman: `Validated By` without a signature; apt: a source marked `trusted=yes`), or removal of an essential package | `3` |
| No package manager or no index yet | `4` |

`ulad` runs `check` itself before every `install`. If it fails, the operator is not asked and the AI gets the result, to make another plan. If it succeeds, the operator is asked **under every `approval_policy`**, with the report. A denial with a reason (`ula approve --deny --reason`) returns to the AI as `OPERATOR_DENIED reason: ...`; the same request is then refused without asking again.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mandatory Dry-Run Cascade Guard**: Internally runs `apt-get -s install ...` (Debian/Ubuntu) or `pacman -Sp` + dependency solver check (Arch) before installing, and **aborts (exit `3`)** if the plan proposes removing any essential package (`systemd`, active `linux-image-$(uname -r)` / `linux`, `sudo`, `openssh-server`, `network-manager`, `nftables`, `libc6`/`glibc`).
- **No Partial Upgrades on Arch**: `update` first fetches the index into `/var/cache/ula/pacman-db` (as `checkupdates` does). If an installed package is then outdated, it reports `PKG_BLOCKED` (exit `1`) and leaves the system's index alone, so later installs still match the installed libraries. `check` and `install` refuse in the same way while `pacman -Qu` lists upgrades. Packages held back with `IgnorePkg` do not count. Only the operator runs `pacman -Syu`.
- **Flag Injection Block**: Rejects `-o APT::Update::Pre-Invoke=...`, `--force-*` overrides outside safe `-o Dpkg::Options::=--force-confdef --force-confold`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `PKG_OK manager=apt installed=[firmware-iwlwifi=20250911-1] removed=[] snapshot=8f3a1c2`
- **Replay Integration**: Emits non-interactive `DEBIAN_FRONTEND=noninteractive apt-get install -y ...` or `pacman -S --noconfirm --needed ...` into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` repo/install failure, `2` invalid package name syntax, `3` dry-run cascade removal or flag injection blocked, `4` supported package manager missing or lock held (`ula-proc-diag`).

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Non-Interactive Package Backend |
| :--- | :--- |
| **Linux (Debian/Arch)** | `/usr/local/libexec/ula/ula-pkg-install` wrapping `apt-get` / `pacman` |
| **FreeBSD / OpenBSD** | Same helper via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only): `pkg install -n` dry-run → `pkg install -y` / `pkg_add -I`. No `doas` rule |
| **macOS** | Homebrew refuses root, and a prefix owned by `ula` would let the AI replace programs the human runs, so either a separate brew-owner account driven only by the broker, or `.pkg` installs through the `pkg-local` flow (open decision, `plans/CROSS_PLATFORM_PLAN.md` §4.4) |
| **Windows** | `winget download` through `ulad`'s fetch policy into the workspace, then the `pkg-local` verb (inspect, pin, approval): every Windows install becomes a local install, because any installer may run SYSTEM code |

## 8. Verification & Security Test Cases

1. **Cascade-Removal Guard Test**: Mock/trigger an install request whose dry-run proposes removing `systemd` or the running `linux-image-*`; verify immediate exit `3` with zero packages altered.
2. **Pre-Invoke Injection Block Test**: Pass `-oAPT::Update::Pre-Invoke::=/bin/sh` as package arg; verify regex validator exits `2`/`3`.
3. **Zero-Prompt Install Test**: Install a harmless test package (`sl` or `jq`) with modified `/etc` conffiles; confirm zero interactive prompts and valid `reproduce.sh` entry.
