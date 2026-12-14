# Binary Specification: `ula-etc-snapshot` (Sanitized `/etc` & Package-Manifest Git History)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-etc-snapshot` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`, `git` local repo only) |

## 2. Purpose & Single Responsibility

Creates atomic, secret-sanitized git commits and rollbacks of `/etc` configurations and installed package manifests (`dpkg -l` / `pacman -Q`) inside `/var/lib/ula/config-history.git` (`0700 root:root`) before and after system configuration changes.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: Runs with `euid == 0` via `ula-tierc-broker` (root service that accepts jobs only from `UID ulad`, after `ulad`'s approval gate).
- **Environment Sanitization**: Cleans environment (`PATH=/usr/sbin:/usr/bin:/sbin:/bin`, clears `GIT_EXEC_PATH`, `GIT_SSH_COMMAND`, `LD_PRELOAD`) before invoking local `git` operations so git hooks/transports cannot be hijacked.
- **No Shell Escalation**: Invokes `git` via fixed `argv[]` vectors strictly against `--git-dir=/var/lib/ula/config-history.git --work-tree=/etc`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-etc-snapshot commit --reason "<short-slug>" [--task-id <id>]
ula-etc-snapshot list [--limit <1..50>]
ula-etc-snapshot diff <commit-hash>
ula-etc-snapshot rollback <commit-hash> [--file </etc/path>]
```

- `<commit-hash>` strictly matches `^[0-9a-f]{7,40}$`.
- `--reason "<short-slug>"` automatically sanitizes whitespace and punctuation into `-` (up to 64 characters) so multi-word reasons from LLM calls never fail with exit code `2`.
- `list` returns `SNAPSHOT_EMPTY` with exit code `0` when `/var/lib/ula/config-history.git` has no commits yet.

## 5. Hardcoded Safety Denylists & Boundaries

- **Layer 5 `.gitignore` Enforcement**: Before staging/diffing, verifies `/var/lib/ula/config-history.git/info/exclude` excludes `/shadow*`, `/gshadow*`, `/security/opasswd`, `/sudoers*`, `/polkit-1/*`, `/ula/*`, `/ssl/private/*`, `/letsencrypt/live/*/privkey.pem`, `/ssh/ssh_host_*_key`, `/wireguard/*.key`, `/NetworkManager/system-connections/*`, `/wpa_supplicant.conf`, `/wpa_supplicant/`, `/iwd/`, `*.key`, `*.psk`, `*.pem` (private), `.pwd.lock`, `*.lock`, `pacman.d/gnupg/*`, `credstore*`, `cryptsetup-keys.d/*`, `libvirt/secrets/*`, `samba/private/*`, and `audit/*`, and stages with `git add -A --ignore-errors`. Excludes do not untrack files, so each commit first runs `git rm -r --cached --ignore-unmatch` on the Wi-Fi profile paths: a profile an older version tracked drops out of new snapshots, and rotating a secret adds no new copy of it to history. Commits made before that keep their old values; purging them means moving the repository aside (root) so the next commit starts a new one.
- **Secret-Bearing Profiles Roll Back from a Bounded Private Copy**: Wi-Fi profiles contain secrets resolved by `ula-etc-patch`, so they are never in history. Each `commit` copies them (`0600`) into `/var/lib/ula/config-history.git/ula-profile-backups/<full-hash>/` (inside the `0700 root` git dir) and deletes the copies of all but the newest 10 snapshots, so a rotated secret ages out. `rollback <hash> --file <profile>` restores from that copy, or removes the profile if it did not exist at that snapshot; for older snapshots it exits `1` and the profile is restored by re-applying an earlier task's sanitized template (`/var/log/ula/tasks/<id>/patches/`) with `ula-etc-patch`. `diff --file` refuses these paths (exit `3`), relative or absolute.
- **Safe Rollback & Repository Ownership**: `/var/lib/ula/config-history.git` is strictly `0700 root:root` (never writable by `UID ula` or `UID ulad`, verified by `install.sh` and `ula doctor`) so a compromised worker cannot tamper with git objects to turn rollback into a root-write primitive. `rollback` refuses touching protected auth/sudoers/ula paths and triggers a pre-rollback snapshot before restoring whitelisted files.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `SNAPSHOT_OK commit=8f3a1c2 files_changed=2 pkg_manifest=updated`
- **DLP Protection**: Even `diff` passes through Layer 3 DLP Scrubber before returning to `UID ula`.
- **Exit Codes**: `0` OK, `1` git/restore failure, `2` invalid commit hash/reason, `3` attempted diff/rollback of denylisted secret file, `4` `git` binary or `/var/lib/ula/config-history.git` missing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-etc-snapshot` via `ula-tierc-broker` |
| **FreeBSD / OpenBSD** | Same binary via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only) tracking `/etc` + `/usr/local/etc`. No `doas` rule |
| **macOS** | `launchd` XPC verb `etc-snapshot` tracking `/etc` + `/Library/Preferences` + `Brewfile` |
| **Windows** | `ulad-svc` Named Pipe RPC verb `etc-snapshot` exporting non-secret `HKLM\SYSTEM\CurrentControlSet\Services` & `winget export` |

## 8. Verification & Security Test Cases

1. **Secret File Exclusion Test**: Create a dummy `/etc/ssl/private/test.key`, `/etc/NetworkManager/system-connections/test.nmconnection` and a `/etc/wpa_supplicant.conf` already tracked by an earlier commit, run `ula-etc-snapshot commit --reason test`, and verify `git ls-files` inside `/var/lib/ula/config-history.git` omits all three; `rollback --file wpa_supplicant.conf` restores the backed-up content and a profile created after the snapshot is removed (`tests/milestone1_helpers_test.sh`).
2. **Rollback Integrity Test**: Edit `/etc/motd`, commit snapshot, overwrite `/etc/motd`, then `rollback` to previous hash; confirm exact content restoration.
