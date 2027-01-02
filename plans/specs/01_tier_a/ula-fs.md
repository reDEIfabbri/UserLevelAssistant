# Binary Specification: `ula-fs` (Safe Tier A Filesystem & Workspace Helper)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fs` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Provides deterministic non-AI startup filesystem mapping (`map [--kv]`), unprivileged filesystem inspection (`ls [-a] [-l] [-R]`, `find`, `stat`, `read`) on non-denylisted paths, and controlled file/directory/link mutations (`mkdir`, `write`, `append`, `cp`, `mv`, `rm`, `symlink`, `hardlink`) strictly confined inside ULA's writable workspace (`/home/ula/**`, `/tmp/ula-work/**`, or `$ULA_FS_WRITE_ROOT/**`)—giving `ulad` an immediate Turn-1 `FSMAP` index (`fs_map.kv` in Block 2) and letting `ula` search trees and stage configs without granting raw shell execution or burning directory-search turns.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula` (zero capabilities kept via `ula_sandbox_keep_only_caps(0)`).
- **Startup Hardening**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` immediately on entry.
- **Landlock LSM**:
  - Grants **read-only** access strictly to system/non-secret subtrees (`/etc`, `/boot`, `/usr`, `/lib`, `/lib64`, `/bin`, `/sbin`, `/opt`, `/srv`, `/mnt`, `/var`, `/sys`, `/proc`, `/dev`, `/tmp`, `/run`)—omitting `/root` and human `/home/<user>` directories completely.
  - Grants **read-write + `LANDLOCK_ACCESS_FS_MAKE_SYM` + `LANDLOCK_ACCESS_FS_REFER`** strictly to `/home/ula`, `/tmp/ula-work`, and `$ULA_FS_WRITE_ROOT`.
- **`seccomp-bpf` Policy**: Blocks `execve`/`execveat`, `SYS_ptrace`, and all network sockets (`AF_INET`/`AF_INET6`/`AF_UNIX`).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-fs map [--kv] [dir]
ula-fs ls [-a] [-l] [-R] <dir>
ula-fs find <dir> [--name|-name|-iname <pattern>] [-type f] [--max <1..200>]
ula-fs stat <path>
ula-fs read <file> [--lines <start:end>]
ula-fs mkdir [-p] <dir>
ula-fs write <file> <content>
ula-fs append <file> <content>
ula-fs cp <src> <dst>
ula-fs mv <src> <dst>
ula-fs rm <path>
ula-fs symlink <target> <linkpath>
ula-fs hardlink <src> <dst>
```

- **Relative names**: for `read`, `write` and `append`, a relative file name means a file in the workspace (`$ULA_FS_WRITE_ROOT`). The path checks run on the joined path, so `..` is refused.
- **Line breaks**: `write` and `append` refuse (`exit 2`) text without any line break that contains a backslash followed by `n`: a model escaped it twice. Text that means these two characters ends with a line break.
- **Read & Find Bounds**: `read` enforces a `400`-line / `64 KiB` cap; `ls -R` caps at depth `4` / `200` entries; `find` caps at depth `6` / `200` matches (default `50`) skipping symlink loops; `write`/`append` cap at `1 MiB`; `cp` caps at `4 MiB`. `ulad` automatically routes outputs `> 30` lines through `SliceOutput` (`step-N.log`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Layer 1 Hard Path Denylist (Lexical + `realpath`)**: Rejects (`exit 3`) any read, stat, list, copy, symlink, or hardlink targeting `/etc/shadow*`, `/etc/gshadow*`, `/etc/sudoers*`, `/etc/polkit-1/*`, `/etc/pam.d/*`, `/etc/ula/*` (`secrets.vault`), `/etc/ssl/private/*`, `/etc/letsencrypt/{live,archive}/*`, `/etc/wireguard/*`, `/etc/ssh/ssh_host_*` *(excluding `.pub`)*, `/etc/NetworkManager/system-connections/*`, `/var/lib/iwd/*`, `/var/lib/ula-net/*`, `/root*`, `/home/<other-user>*`, `/proc/*/mem`, `/proc/*/environ`, `/proc/*/auxv`, `/proc/*/maps`, `/proc/kcore`, `/dev/mem`, `/dev/sd*`, `audit.jsonl`, `secrets.vault`, `*.key`, `*.psk`, `privkey*.pem`, or path traversal (`..`).
- **Writable Workspace Boundary**: `mkdir`, `write`, `append`, `cp` destination, `mv` source/destination, `rm`, `symlink` linkpath, and `hardlink` destination are accepted strictly inside `/home/ula`, `/tmp/ula-work`, or `$ULA_FS_WRITE_ROOT` (cannot modify `/etc/*`—system edits stay exclusively in Tier C `ula-etc-patch`). Parent directories are verified via `realpath` against symlink escapes, and destination opens use `O_NOFOLLOW`.
- **Hardlink Guardrails**: `hardlink <src> <dst>` verifies via `lstat(2)` that `<src>` passes Layer 1, is `S_ISREG` (not a symlink or special file), has zero `S_ISUID`/`S_ISGID` bits, and is owned by `geteuid()` or world-readable (`S_IROTH`). Landlock `LANDLOCK_ACCESS_FS_REFER` also blocks cross-domain link amplification.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Read & Map Outputs**: `FSMAP=ws=<root>[<N>_entries|empty];etc=[<cfg-paths>];logs=[<log-paths>];sys=[<sys-dirs>]` (`map --kv`), `[FS_MAP ...]` (`map [dir]`), `FS_LS path=<dir> entries=<N>` / `FS_LS path=<dir> recursive=true`, `FS_FIND path=<dir> pattern=<pat>`, `FS_STAT path=<p> type=<t> mode=<oct> perms=<rwx> uid=<u> gid=<g> size=<s> nlink=<n>` The workspace part is a count only: workspace file names are chosen by the AI, and `map --kv` feeds the fact sheet that starts every prompt.
- **Mutation Outputs**: `FS_OK action=<op> path=<p> ...`
- **Reproducibility (`reproduce.sh`)**: State-mutating subcommands (`mkdir`, `write`, `append`, `cp`, `mv`, `rm`, `symlink`, `hardlink`) are emitted into `reproduce.sh`, while read-only subcommands (`map`, `ls`, `find`, `stat`, `read`) are omitted. All stdout/logs pass through Layer 3 DLP scrubbing.
- **Exit Codes**: `0` OK, `1` operational error, `2` invalid flags/arguments, `3` Layer 1 / workspace / symlink / hardlink security policy denial, `4` prerequisite unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Workspace & Read Confinement |
| :--- | :--- |
| **Linux / BSD** | `Landlock LSM` + `seccomp-bpf` (`ula-worker.slice`) confining writes to `/home/ula` / `/tmp/ula-work` |
| **macOS** | `sandbox_init` profile confining writes to `/Users/ula/work` & `/tmp/ula-work` |
| **Windows** | NTFS ACLs restricting `ula` writes to `%USERPROFILE%\work` & `%TEMP%\ula-work` |

## 8. Verification & Security Test Cases

1. **Workspace Mutation & Link Verification**: Run `mkdir -p`, `write`, `read --lines`, `cp`, `symlink`, `hardlink` (`stat` confirms `nlink=2`), `ls -l`, `mv`, and `rm` inside `$ULA_FS_WRITE_ROOT`; assert `rc=0`.
2. **Layer 1 & Write Boundary Rejection**: Attempt `read /etc/shadow`, `ls /etc/ula`, `write /etc/evil.conf "bad"`, `symlink /etc/shadow ...`, and `hardlink /etc/shadow ...`; assert all return `exit=3`.
3. **Replay Emission Filtering**: Verify `ulad` includes `ula-fs mkdir` in `reproduce.sh` and omits read-only `ula-fs ls`.
