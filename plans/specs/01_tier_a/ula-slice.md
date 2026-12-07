# Binary Specification: `ula-slice` (Read-Only Deterministic Task Log Slicer)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-slice` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`)* |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Allows `ula` to inspect exact line ranges or regex-matched excerpts from truncated command outputs stored in `/var/log/ula/tasks/<current-task-id>/step-N.log` (`0640 ulad:ula`) without dumping thousands of raw log lines into LLM context.

## 3. Privilege & Kernel Self-Confinement Contract

- **Execution Identity**: Runs as unprivileged `UID ula`, `GID ula`.
- **Startup Hardening**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits read-only opens **strictly** inside `/var/log/ula/tasks/<current-task-id>/` (`step-*.log` files only); blocks writes everywhere and blocks reading any other path on the system.
- **`seccomp-bpf` Policy**: Pure read/write/exit/mmap syscalls; blocks `execve`, all network socket families, and all write syscalls (`openat` with `O_WRONLY`/`O_RDWR`/`O_CREAT`).

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-slice <step-N.log> --lines <start>:<end>
ula-slice <step-N.log> --grep "<pattern>" [-C <0..5>] [--max-matches <1..50>]
```

- **Filename & Regex Validation**: Accepts strictly `^step-[0-9]+\.log$` inside the active task directory bound via `ULA_TASK_DIR`; rejects `audit.jsonl`, `reproduce.sh`, `../`, or absolute paths. `--grep "<pattern>"` compiles POSIX extended case-insensitive regex (`REG_EXTENDED | REG_ICASE`, e.g., `tcp|udp`) with literal fallback.
- **Output Cap**: Hard-caps returned lines per invocation at `60` lines to preserve O(1) token scaling.

## 5. Hardcoded Safety Denylists & Boundaries

- **Task Isolation**: Cannot inspect logs of other tasks, `audit.jsonl`, or `secrets.vault`.
- **Read-Only Guarantee**: Cannot modify or delete `step-N.log` (files are owned `0640 ulad:ula` and Landlock enforces read-only).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output Header**: `[SLICE step-4.log lines 120:155 of 1410]` followed by numbered lines (already DLP-scrubbed by `ulad` at write time).
- **Exit Codes**: `0` OK, `1` regex produced 0 matches or line range past EOF, `2` invalid range/filename, `3` path escape or restricted file (`audit.jsonl`) blocked by Landlock/validator, `4` active task log directory missing.

## 7. Cross-Platform PAL Mapping

| OS | Task Log Directory & ACL |
| :--- | :--- |
| **Linux / BSD** | `/var/log/ula/tasks/<task-id>/step-N.log` (`0640 ulad:ula`), Landlock + `seccomp-bpf` |
| **macOS** | `/var/log/ula/tasks/<task-id>/step-N.log` (`0640 _ulad:ula`), `sandbox_init` RO profile |
| **Windows** | `C:\ProgramData\ula\logs\tasks\<task-id>\step-N.log` (NTFS Read-Only ACL for `ula`) |

## 8. Verification & Security Test Cases

1. **Path Traversal Block Test**: Run `ula-slice ../other-task/audit.jsonl --lines 1:10`; verify exit `2`/`3` and zero file leakage.
2. **Write Immutability Test**: Attempt to modify `step-1.log` as `UID ula`; verify `EACCES`.
3. **Budget Enforcement Test**: Request `--lines 1:5000`; verify output caps deterministically at `<= 60` lines with continuation hint.
