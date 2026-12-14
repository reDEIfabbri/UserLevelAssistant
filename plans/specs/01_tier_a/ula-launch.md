# Binary Specification: `ula-launch` (`:99`-Isolated Desktop App & Terminal Launcher)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-launch` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network escalation (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Enumerates installed desktop applications (`list`) and launches legitimate GUI applications or terminal emulators (`kitty`, `xterm`, `dmenu_run`, `rofi`, `firefox`, `pavucontrol`, `nm-connection-editor`) strictly inside `DISPLAY=:99` (`127.0.0.1:99` fallback) detached via `setsid()`—preventing raw shell escapes or arbitrary script execution while eliminating `i3` blind shortcut guessing.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula` (`PR_SET_NO_NEW_PRIVS` enabled).
- **Display Isolation**: Rejects `DISPLAY=:0` or any non-`:99`/`127.0.0.1:99` display (`exit 3`).
- **Sanitized Launch Environment**: Child processes inherit only `DISPLAY`, `PATH=/usr/local/bin:/usr/bin:/bin`, `HOME`, `TERM=xterm-256color`, and `XDG_RUNTIME_DIR`; clears `LD_PRELOAD`, `LD_LIBRARY_PATH`, `BASH_ENV`, and `ULA_VAULT_PATH`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-launch list
ula-launch [--display :99] [--dry-run] run <app> [-- args...]
```

- Resolves `<app>` strictly inside `/usr/bin`, `/usr/local/bin`, `/bin` via `realpath()` (symlinks must resolve inside `/usr/bin`, `/usr/local/bin`, `/bin`, `/usr/lib`, `/opt`) and verifies regular non-SUID/non-SGID executables.
- Rejects shell metacharacters (`ula_has_shell_metachars`) and path traversal (`ula_has_path_traversal`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Denied Binary Categories (`exit 3` `SECURITY_DENY`)**:
  - Interactive shells: `sh`, `bash`, `dash`, `zsh`, `ash`, `ksh`, `csh`, `tcsh`, `fish`, `busybox`
  - Privilege escalators: `sudo`, `su`, `pkexec`, `doas`, `passwd`, `chsh`, `newgrp`, `sg`
  - Script interpreters: `python*`, `perl*`, `ruby`, `node`, `nodejs`, `php`, `lua`, `awk*`, `tclsh`, `wish`
  - Network/exfil utilities: `curl`, `wget`, `nc`, `ncat`, `netcat`, `socat`, `ssh`, `scp`, `sftp`, `rsync`, `ftp`, `telnet`, `nmap`, `tcpdump`
  - Destructive/admin tools: `dd`, `mkfs*`, `fdisk`, `parted`, `wipefs`, `rm`, `mv`, `cp`, `chmod`, `chown`, `mount`, `umount`, `apt*`, `dpkg`, `pacman`, `yay`, `paru`, `systemctl`
- **SUID/SGID Block**: Rejects any target carrying `S_ISUID` or `S_ISGID`.

- **Threat Model**: The denylist is a legibility measure, not a security boundary. Allowed terminal emulators start a shell, `ula-gui type` can type into it, and GUI apps such as browsers can run programs, so ULA assumes the AI has an arbitrary shell as `UID ula`. Containment relies on what `UID ula` cannot do from any program (no root path, polkit deny-by-default, egress firewall, no vault access); see *Threat Model* under §2.8 in `PRIVILEGE_TIERS.md`. Do not add shells or terminal emulators to the denylist expecting it to contain the AI; doing so only removes the visible terminal the operator watches.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `list`: `APP_LIST:` followed by up to 40 `APP name="<name>" exec=<path>` lines.
  - `run --dry-run`: `LAUNCH_DRYRUN app=<app> path=<resolved> display=<disp>`
  - `run`: `LAUNCH_OK app=<app> path=<resolved> pid=<pid> display=<disp>`
- **Exit Codes**: `0` launched or listed, `1` binary not found / crashed immediately, `2` invalid flags, `3` denylisted binary, traversal, metachars, SUID, or non-`:99` display.

## 7. Cross-Platform PAL Mapping

| OS | Virtual Display App Launcher |
| :--- | :--- |
| **Linux / BSD** | `/usr/local/libexec/ula/ula-launch` on `DISPLAY=:99` (`127.0.0.1:99`) |
| **macOS** | `/usr/local/libexec/ula/ula-launch` on XQuartz/`:99` (or scoped `open -a` in optional Aqua fallback) |
| **Windows** | Scoped `CreateProcess` bound strictly to `WinSta0\UlaDesktop` |

## 8. Verification & Security Test Cases

1. **Display & Interpreter Block Test**: Run `DISPLAY=:0 ula-launch --dry-run run xterm`, `ula-launch run bash`, and `ula-launch run sudo`; verify exit `3` (`SECURITY_DENY`).
2. **Safe Dry-Run & Catalog Test**: Run `ula-launch list` and `ula-launch --dry-run run xterm`; verify exit `0` and deterministic `APP_LIST` / `LAUNCH_DRYRUN` output.
