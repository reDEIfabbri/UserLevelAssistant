# Binary Specification: `ula-sec-audit` (Security Audit with `lynis`)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-sec-audit` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group / Mode** | `root:ula` `0750` |
| **Network Egress Policy** | None (socket creation denied) |
| **Tool** | `lynis` (package `lynis`); if missing, `TOOL_MISSING` and the missing-tool rule ([ula-pkg-install §4.1](../03_tier_c/ula-pkg-install.md)) |
| **Status** | Implemented (2026-12-29) |

## 2. Purpose

Runs `lynis audit system --quick` and prints its report briefly: `AUDIT` with version, hardening index and counts, then `WARN <ID> <text>` and `HINT <ID> <text>`. No arguments. Exit `0` finished, `1` failed or timeout, `4` lynis is not installed.

## 3. Security Model

- Runs as `UID ula`, not root: lynis is a large shell script that runs many programs. Tests that need root are skipped, and the output says so. A run as root would need a new Tier C helper and the operator's decision.
- Confined by `helpers/common/ula_tool.c`: read-only except `/tmp` (lynis needs its own temporary files there), no sockets, fixed environment, no plugins.
- Only the report file is evaluated. It lies in a private directory that is removed afterwards.
- Not shown: the age of lynis (`LYNIS`) and its DNS tests (`NETW-2704`, `NETW-2705`), which cannot work without network.
- **Findings are hints.** Example from the Debian 13 VM: lynis 3.1.4 warns about a missing security repository although one is configured. The output tells the AI to confirm each finding before a change; changes go through the usual helpers and approvals.

## 4. Time

About a minute. The helper stops at 280 s, `ulad` at 300 s.
