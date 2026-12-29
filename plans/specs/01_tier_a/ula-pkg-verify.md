# Binary Specification: `ula-pkg-verify` (Installed Files vs. Package Database)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-pkg-verify` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group / Mode** | `root:ula` `0750` |
| **Network Egress Policy** | None (socket creation denied) |
| **Tool** | `dpkg --verify` or `pacman -Qkk`, part of every supported system; `debsums` is not needed |
| **Status** | Implemented (2026-12-29) |

## 2. Purpose

Finds damaged, changed or missing files of installed packages: `ula-pkg-verify --all | <package> ...` (at most 20).

Output: `VERIFY manager= changed= missing= config_changed= access_changed= unreadable=`, then up to 30 paths of each kind (`CHANGED`, `MISSING`, `CONFIG`, `ACCESS`). Different modification times alone are ignored. `ACCESS` (mode or owner) is known on Arch only: dpkg stores no modes.

| Exit | Meaning |
| :--- | :--- |
| `0` | Compared; the counts say whether something differs |
| `1` | A named package is not installed, or the package manager did not finish |
| `2` / `3` | Usage / illegal package name |
| `4` | No package database |

## 3. Security Model

- The tool runs as `UID ula` through `helpers/common/ula_tool.c`: Landlock allows reading and running programs, and writing nowhere; no sockets, fixed environment. Package names are validated and cannot be options.
- No root on purpose. Measured on Debian 13: root sees only two files more (`/etc/sudoers*`). They are counted as `unreadable`, never as damaged.
- The database with packages in it decides, not the installed tool: Arch also packages `dpkg`, whose empty database would make every check pass.
- It finds damage, not a careful intruder, who can change the checksums too. The output says so.

## 4. Time

3 seconds (Debian VM, warm cache) to 3.5 minutes (Arch laptop, large installation). The helper stops at 580 s, `ulad` at 600 s. The worker runs one job at a time, so other helpers of the task wait.
