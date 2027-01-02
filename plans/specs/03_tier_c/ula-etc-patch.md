# Binary Specification: `ula-etc-patch` (Validated `/etc` Patcher & Blind Secret Injector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-etc-patch` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Applies validated templates to an explicit allowlist of configuration files under `/etc/` (every other `/etc` path is a root code-execution primitive: cron, systemd units, `ld.so.preload`, `profile.d`, `apt.conf.d` hooks, …), injects `{{ULA_SECRET:<name>}}` values in memory from `/var/lib/ula/secrets.vault`, takes pre/post snapshots via `ula-etc-snapshot`, and emits sanitized `patches/` for `reproduce.sh`.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: Runs with `euid == 0` via `ula-tierc-broker` (root service that accepts jobs only from `UID ulad`, after `ulad`'s approval gate).
- **Canonical Path Verification**: Uses `realpath` / `openat(..., O_NOFOLLOW)` on every directory component so symlinks cannot redirect a write inside `/etc` to `/etc/shadow` or `/etc/sudoers`.
- **In-Memory Secret Resolution**: Reads the single vault `/var/lib/ula/secrets.vault` (`0600 ulad`) as root, rejects resolved values containing control characters, substitutes `{{ULA_SECRET:<name>}}` strictly in a zeroized memory buffer, writes the target file atomically (`tmpfile` + `chmod 0600/0644` + `renameat2`), and zeroes plaintext buffers immediately (`explicit_bzero`).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-etc-patch --target </etc/<allowlisted path>> --template <file under /home/ula, /tmp/ula-work, /var/lib/ula/workspace or task patches/> [--mode 0644|0600] [--sha256 <hex>]
ula-etc-patch --diff --target </etc/...> --template <file> [--mode 0644|0600]
ula-etc-patch --grub-rebuild
```

- `--mode` accepts only `0644` or `0600`; when `{{ULA_SECRET:<name>}}` is detected, or the target is a Wi-Fi profile, the output mode is forced to `0600 root:root`.
- The template is opened with `O_NOFOLLOW` and its resolved path (`/proc/self/fd`) must lie under `/home/ula/`, `/tmp/ula-work/`, `/var/log/ula/tasks/` or `/var/lib/ula/workspace/` (there only single-link files owned by `ula` or `ulad`), so root cannot be tricked into copying `/etc/shadow` into a readable target.
- `/boot/grub/` is not writable (`grub.cfg` is generated). Writing `default/grub` prints `GRUB_REBUILD_NEEDED`; the change takes effect after a separate `--grub-rebuild` step (its own approval under `tier_c_all`).
- **`--grub-rebuild` (implemented 2026-12-19)**: `grub-mkconfig` sources `/etc/default/grub` as shell, as root, so the current file (opened `O_NOFOLLOW`, regular, at most 256 KiB) must first pass the same `default/grub` validator as a write, and may not contain a placeholder; otherwise exit `3` and nothing runs (the stock Debian `GRUB_DISTRIBUTOR` lines, ``GRUB_DISTRIBUTOR=`lsb_release -i -s 2> /dev/null || echo Debian` `` from grub2 2.06 and ``GRUB_DISTRIBUTOR=`( . /etc/os-release && echo ${NAME} )` `` from 2.12+ and Kali, are accepted byte for byte, in writes too: they only print the distribution name, and `/etc/os-release` is not a target. Any other command substitution is refused. Without them a rollback to a stock file could not rebuild `grub.cfg`, found in the Debian 13 VM run). It then copies `grub.cfg` to `grub.cfg.ula-prev` (`0600`, `O_NOFOLLOW`, tmp + rename) and runs `grub-mkconfig -o /boot/grub/grub.cfg` (or `grub2-mkconfig -o /boot/grub2/grub.cfg`), found only in `/usr/bin` and `/usr/sbin`, with a fixed environment (`PATH=/usr/sbin:/usr/bin:/sbin:/bin`, `LANG=C`) and stdin from `/dev/null`. `grub-mkconfig` replaces `grub.cfg` only after its own syntax check. Output: `GRUB_REBUILD_OK cfg=… tool=… backup=grub.cfg.ula-prev|none`, or `GRUB_REBUILD_FAILED … rc=N` (exit `1`); no GRUB tool or `/boot/grub*` directory: exit `4`. Tests (non-root only): `ULA_TEST_ETC_ROOT`, `ULA_TEST_BOOT_ROOT`, `ULA_TEST_GRUB_MKCONFIG`.
- **Rollback**: when `ula rollback` restores `default/grub`, `ulad` runs `--grub-rebuild` again so `grub.cfg` matches the restored file. If that is refused or fails, the rollback still stands and its summary tells the operator to rebuild by hand.
- **`--diff` (preview, implemented 2026-12-19)**: runs every check a write runs (allowlist, symlinks, template root, line validators, secret placement, bindings, vault lookup), writes nothing, and prints `ETC_DIFF target=… status=new|changed|unchanged mode_before=… mode_after=… added=N removed=M secrets=[…] sha256=<template>` followed by a unified diff (3 lines of context, at most 400 lines) of the current file against the template. Placeholders stay unresolved. In the Wi-Fi targets every value whose key looks secret (`psk`, `pass`, `secret`, `key`, `pin`, `token`, except `key-mgmt` and similar) and every value in a `[*-secrets]` section is shown as `<value hidden>`, on both sides: the current file may be any NetworkManager profile (VPN, WireGuard) with secrets the vault does not know. URL credentials (`scheme://user:pass@`) are hidden in every target. Files over 256 KiB, or too long to compare line by line, are shown as a full replacement.
- **`ulad` preflight**: when an `ula-etc-patch` step needs approval, `ulad` resolves its paths, runs `--diff` through the broker, records a `patch_preview` audit event, appends the output to the approval request (`pending_command`) and adds `--sha256 <template hash>` to the approved command. A preview failure is the step's result (no approval asked).
- **`--sha256 <hex>`**: the write refuses (exit `3`) a template whose SHA-256 differs, so the AI cannot swap the template between approval and write. Hashing is in-process (`helpers/common/ula_sha256.c`).
- The earlier plan for `--diff <unified-diff-file>` (apply a diff as root) was dropped: the validators need the whole file anyway, and a root-side patch parser only adds attack surface.

## 5. Hardcoded Safety Denylists & Boundaries

- **Target Allowlist with Per-Target Content Validation** (paths relative to `/etc`; each line of the template is checked before secrets are injected, and injected secret values may not contain control characters): `NetworkManager/system-connections/*.nmconnection` (keyfile, no `[vpn]`, forced `0600`), `wpa_supplicant.conf` / `wpa_supplicant/*.conf` (no `pkcs11_*`/`opensc_*`/`load_dynamic_eap`, fixed `ctrl_interface`, forced `0600`), `modprobe.d/*.conf` (`options`/`blacklist` only), `sysctl.d/*.conf` (`net.*`, `vm.*`, `fs.inotify.*`, `fs.file-max`), `resolv.conf` (resolver directives), `apt/sources.list` + `apt/sources.list.d/*.list` (`deb`/`deb-src` over `http(s)`, no `trusted=`/`allow-insecure`; every file in a `signed-by` list must lie directly in `/usr/share/keyrings/`, `/etc/apt/keyrings/` or `/etc/apt/trusted.gpg.d/`, without `..`), `apt/sources.list.d/*.sources` (deb822: only `Types`, `URIs`, `Suites`, `Components`, `Architectures`, `Languages`, `Signed-By`, `Enabled`; same address and keyring rules, plus `mirror+file:///etc/apt/mirrors/<file>`, which Debian's cloud images use), `systemd/network/*.network` (address, route, DNS and DHCP client settings from a fixed list, with a non-empty `[Match]`; no `NFTSet=`, DHCP server, router advertisements, forwarding or masquerading; forced `0644`, because `systemd-networkd` reads it as its own user), `pacman.d/mirrorlist` (`Server = http(s)://`), and `default/grub` (known `GRUB_*` keys, including the appearance and boot-loader keys distributions ship such as `GRUB_THEME`, `GRUB_COLOR_*`, `GRUB_PRELOAD_MODULES`, `GRUB_ENABLE_CRYPTODISK`; no shell metacharacters; an unquoted value may not contain whitespace, since `KEY=v cmd` runs `cmd` when `grub-mkconfig` sources the file as root; no `init=`/`rdinit=`/`lsm=`/`security=`/`systemd.*`/`rd.break`/`single`/`emergency` kernel parameters).
- **Secret Placement**: `{{ULA_SECRET:<name>}}` placeholders are accepted only in the Wi-Fi targets (NetworkManager keyfiles, wpa_supplicant) and only as the entire value of a password-type key (`psk`, `password`, `sae_password`, `wep_key*`/`wep-key*`, `private_key_passwd`, `pin`, …): a secret in a module option, sysctl or kernel command line would become world-readable via `/sys/module`, `/proc/sys` or `/proc/cmdline`, and one in `identity`/`ssid` would be sent in clear to whichever network the profile names.
- **Per-Secret Binding (operator-set)**: every secret must be bound by the operator (`ula secret bind <name> <etc-target-glob> --ssid <ssid> [--eap-domain <server-domain>]`, stored in `/var/lib/ula/secrets.bind`, `0600 ulad`, next to the vault). A placeholder is injected only when the target matches a binding's glob (`fnmatch`, `FNM_PATHNAME|FNM_PERIOD`) **and** the profile's SSID equals that binding's SSID: the single `ssid=` in `[wifi]` of a NetworkManager keyfile, or the single `ssid=` of the wpa_supplicant `network={...}` block that holds the placeholder. No binding, a non-matching target or SSID, an ambiguous SSID, or a `secrets.bind` that is group/world-writable or not owned by the vault owner (or root) is refused with exit `3`. A path-only binding would not be enough: the AI could rewrite `ssid=` inside the allowed file and point the password at a rogue access point.
- **EAP Server Verification**:Enterprise (EAP) secrets (`password`/`private_key_passwd` in a wpa_supplicant block, any secret in a NetworkManager `[802-1x]` section) also need a bound server domain (`--eap-domain`): the profile must verify the server against the system CA store (`ca_cert`/`ca-cert`/`ca_path` under `/etc/ssl/certs/`, `/etc/ca-certificates/`, `/etc/pki/`, `/usr/share/ca-certificates/` or `/usr/local/share/ca-certificates/`, or NetworkManager `system-ca-certs=true`) and carry a single `domain_suffix_match`/`domain_match` equal to the bound domain; otherwise a rogue access point with the same SSID could present any certificate and collect the password. A CA file the AI could write (e.g. under `/home/ula/`) does not count. A binding without a domain is refused for EAP secrets with exit `3`.
- **Approval**: The default `approval_policy` is `tier_c_all`, so every `ula-etc-patch` job waits for operator approval in `ulad` before it reaches `ula-tierc-broker`.
- **Protected Path Denylist** (defense in depth behind the allowlist): Unconditionally rejects writes to `/etc/shadow*`, `/etc/gshadow*`, `/etc/security/*`, `/etc/sudoers*`, `/etc/polkit-1/*`, `/etc/pam.d/*`, `/etc/ula/*`, `/etc/nftables*` (ULA rules), `/etc/udev/rules.d/90-ula.rules`, `/etc/systemd/system/ulad*`, and `/etc/ssl/private/*`.
- **No Plaintext Echo**: Never outputs resolved secret bytes to stdout, stderr, `patches/`, or `reproduce.sh`.
- **No Arbitrary Shell Commands**: Only invokes `grub-mkconfig -o /boot/grub/grub.cfg` / `grub2-mkconfig -o /boot/grub2/grub.cfg` via fixed `argv[]` and environment, and only for `--grub-rebuild`.

- **iwd is not a target**: `iwd` reads its profiles from `/var/lib/iwd/*.psk`, not from `/etc/iwd` (that holds only `main.conf`). Writing there would leave `/etc`, which neither the snapshots nor the rollback cover, so it needs a decision by the operator first.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `PATCH_OK target=/etc/NetworkManager/system-connections/MyWorkshopNet.nmconnection mode=0600 secrets_injected=[wifi_psk] git_pre=a12bc3 git_post=d45ef6`
- **Replay & `patches/`**: After a successful `--diff`, keeps a copy of the template (secrets still as `{{ULA_SECRET:wifi_psk}}`) as `$ULA_TASK_DIR/patches/<sha256>.tmpl` (`O_EXCL|O_NOFOLLOW`, `0640`, owned by the task directory's owner; as root only under `/var/log/ula/tasks/`; a failure to copy is not fatal). `ulad` runs the preview before every `ula-etc-patch` write, approval-gated or not, so each write has its copy. `reproduce.sh` replays the write with `--template` pointing at that copy and the same `--sha256` pin; the refused or failed writes and `--diff` previews are not replayed.
- **Exit Codes**: `0` OK, `1` patch/write failed, `2` invalid arguments or unknown `{{ULA_SECRET:<name>}}`, `3` non-allowlisted target, rejected content, disallowed `--mode`, template outside the allowed roots, or symlink escape, `4` vault unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-etc-patch` via `ula-tierc-broker` |
| **FreeBSD / OpenBSD** | Same binary via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only) covering `/etc`, `/usr/local/etc`, `/boot/loader.conf`. No `doas` rule |
| **macOS** | Root `launchd` broker running the same helper with a macOS allowlist (`/etc/hosts`, `/etc/resolver/*`, Wi-Fi via `networksetup`); `/Library/LaunchDaemons`, `LaunchAgents`, `sudoers` and `periodic` are never targets (they name root programs). Secrets come from the single `ulad` vault, bound to targets as on Linux |
| **Windows** | `ulad-svc` verb `etc-patch` with **typed per-key setters** (value name, type, validator), never `.reg` text: a raw registry import is a SYSTEM write primitive (`Run`, `Services\*\ImagePath`, IFEO `Debugger`, `AppInit_DLLs`, `Winlogon`). Wi-Fi via `netsh wlan add profile` XML from a template, the secret bound to the SSID. Decisions on the canonical final path of the opened handle; see `plans/CROSS_PLATFORM_PLAN.md` §4.3 |

## 8. Verification & Security Test Cases

1. **Allowlist, Content & Symlink Escape Test**: Attempt `--target /etc/sudoers.d/evil`, `/etc/cron.d/x`, `/etc/systemd/system/x.service`, `/etc/ld.so.preload`, a `modprobe.d` `install` hook, `init=/bin/sh` in `/etc/default/grub`, `--mode 4755`, and a symlink pointing to `/etc/shadow`; confirm exit `3` and untouched targets (`tests/security_boundary_test.sh`).
2. **Blind Secret Injection Test**: Patch a test config containing `psk={{ULA_SECRET:wifi_psk}}`; verify target file (`0600 root:root`) receives real secret while stdout, `patches/`, `audit.jsonl`, and `reproduce.sh` contain only `{{ULA_SECRET:wifi_psk}}`.
3. **Binding Test**: With no `secrets.bind` entry, with a binding for another file, or with a template whose `ssid=` differs from the bound SSID, patching exits `3` and the target is unchanged.
4. **Source and Network Formats**: `Trusted`, `Allow-Insecure`, `Check-Valid-Until`, a key block, a second or `..` keyring path, a `file:` address, a whitespace-only line, `NFTSet=`, `DHCPServer=` and a backslash continuation exit `3`; Debian's own `debian.sources` is accepted (`tests/security_boundary_test.sh`).
5. **EAP Test**: For an `[802-1x]` / `network={key_mgmt=WPA-EAP}` secret, a binding without `--eap-domain`, a profile without CA verification, a CA path outside the system trust store, or a `domain-suffix-match` other than the bound domain exits `3`; system CA plus the bound domain succeeds (`tests/milestone1_helpers_test.sh`).
