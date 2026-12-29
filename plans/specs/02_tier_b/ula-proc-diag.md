# Binary Specification: `ula-proc-diag` (Lock Owners, Device Holders, `D`-State Tasks & PSI)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-proc-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **File Capabilities** | `cap_sys_ptrace,cap_dac_read_search=p` (permitted only, **not effective** at exec) |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |
| **Status** | Implemented (Milestone 3), checked in the VM 2026-12-29. See §3.4 for why the first design could not hold. |

## 2. Purpose & Single Responsibility

Answers "who is holding this?" questions that block package installs and audio/GPU/serial work: which PID holds the dpkg/pacman lock, which processes have `/dev/snd/pcmC0D0p` or `/dev/ttyUSB0` open, which tasks are stuck in uninterruptible `D` state, and how much CPU/memory/IO pressure (PSI) the system or a cgroup is under.

## 3. Privilege & Kernel Self-Confinement Contract

### 3.1 Most subcommands need no capability

`--locks`, `--dstate` and `--psi` read only world-readable files: `/proc/locks`, `/proc/<pid>/stat`, `/proc/<pid>/comm`, `/proc/<pid>/status` (`Uid:` line), `/proc/pressure/*` and `/sys/fs/cgroup/**/{cpu,memory,io}.pressure`. For these the helper drops all capabilities (permitted and effective) as its first action, then applies Landlock (read-only `/proc` and `/sys/fs/cgroup`; `stat(2)` needs no rule) and `seccomp-bpf` (no `execve`, no sockets, no `ptrace`/`process_vm_readv`/`process_vm_writev`, no `kill`/`tgkill`/`pidfd_send_signal`).

### 3.2 `--holders`: a capability-holding scanner that can open directories only

Finding which processes have a file open means reading `/proc/<pid>/fd/*` links of other users, which needs `CAP_SYS_PTRACE` (ptrace read access) and `CAP_DAC_READ_SEARCH` (to traverse the `0500` `fd` directories). Only a forked scanner child ever makes them effective:

1. **Before the fork** the helper validates the path argument (§4), resolves it to its canonical string, sets `PR_SET_NO_NEW_PRIVS`, and installs the base `seccomp-bpf` filter (§3.1). Capabilities are permitted but not effective.
2. **Scanner child**: installs a second, stacked filter, `ULA_SECCOMP_OPEN_DIRS_ONLY`: `openat` only with `O_DIRECTORY` (checked on the flags argument), and `open`, `creat`, `openat2` and `open_by_handle_at` denied. It then raises the two capabilities to effective, walks `/proc/<pid>/fd` with `getdents64` and `readlinkat`, and writes `pid` numbers to a pipe **only for links whose text equals the requested path** (or that path plus ` (deleted)`), and 0 for a process it could not examine. It never sends link texts, so the paths of other users' open files never leave the child. Opening `/proc/<pid>/environ`, `mem`, `maps` or any regular file fails with `EPERM`/`ENOTDIR` whatever the code tries, and `ptrace`/`process_vm_readv` stay denied by the base filter.
3. **Parent**: immediately after `fork` drops every capability permanently (permitted and effective; `capset` to zero), then applies Landlock, and only then reads the pipe and the world-readable `comm` and `status` of the reported PIDs.
4. **No Landlock in the scanner child**: a Landlock domain also denies ptrace-mode access (`/proc/<pid>/fd`) to every process outside it, so a Landlocked scanner would see no holders at all (this was a real bug in `ula-sock-diag` until 2026-12-14). The child's file guarantee is the directory-only filter instead; it receives no input except the one validated path string.

### 3.3 What is explicitly not offered

- **No PID arguments.** No subcommand accepts a PID, so the AI cannot aim the helper at `ulad`, a browser, or a human session. The only PIDs the helper handles are the ones the kernel reports as holders, lock owners or `D`-state tasks.
- **No kernel stacks.** `/proc/<pid>/stack` requires `CAP_SYS_ADMIN`, which is far too broad for a file capability. Stack traces of hung tasks come from the kernel's hung-task detector (`INFO: task … blocked for more than … seconds` plus the trace) through `ula-dmesg`.
- **No `wchan`.** The kernel prints a task's wait channel only with ptrace read access, and reading it would need a regular-file open in the capability-holding child.

### 3.4 Why the earlier design could not hold

The first version of this spec granted `cap_dac_read_search,cap_sys_ptrace=ep` for the whole run and relied on Landlock ("read-only `/proc`, filtered in-binary to `wchan`, `stack`, …") plus a `seccomp` block on `ptrace(2)`. Neither stops a capability-holding process from `open()`ing `/proc/<pid>/environ` or `/proc/<pid>/mem`: Landlock rules are path allowlists without wildcards, so a rule that allows `/proc/*/fd` cannot exist without allowing all of `/proc`, and `CAP_SYS_PTRACE` satisfies the kernel's ptrace-mode check in `open()` without any `ptrace` syscall. The guarantee therefore has to be structural: capabilities effective only in a process that cannot open regular files, and only matching PIDs leaving it.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-proc-diag --locks <whitelisted-path>
ula-proc-diag --holders <whitelisted-path>
ula-proc-diag --dstate
ula-proc-diag --psi [<cgroup-path-under-/sys/fs/cgroup>]
```

- `<whitelisted-path>` must match one of the following, before and after it is canonicalized with `realpath(3)`: `/var/lib/dpkg/lock`, `/var/lib/dpkg/lock-frontend`, `/var/lib/apt/lists/lock`, `/var/cache/apt/archives/lock`, `/var/lib/pacman/db.lck`, `/run/lock/*`, `/var/lock/*`, `/dev/snd/*`, `/dev/dri/*`, `/dev/video[0-9]*`, `/dev/ttyUSB[0-9]*`, `/dev/ttyACM[0-9]*`, `/dev/rfkill`. Anything else (including `/etc/*`, `/home/*`, `/var/lib/ula/*`) exits `3`.
- `--locks` matches `/proc/locks` entries against the inode and the superblock's device from `/proc/self/mountinfo` (`st_dev` is a different number on Btrfs); `--holders` matches `/proc/<pid>/fd` links against the canonical path string.

## 5. Hardcoded Safety Denylists & Boundaries

- **No process memory, environment, command line or maps**: no code path reads them, and while capabilities are effective no regular file can be opened at all (§3.2).
- **No signals, no attach**: `kill`, `tgkill`, `pidfd_send_signal`, `ptrace`, `process_vm_readv` and `process_vm_writev` are denied in every phase. The helper reports holders; stopping them is the operator's decision (or `ula-svc` for a whitelisted unit).
- **Output limits**: at most 64 lines; names and paths are reduced to harmless characters, because other users choose them.
- `--dstate` samples twice, 1 s apart, and lists only tasks blocked both times; a short wait for a disk is normal.
- pacman's `db.lck` is a lock by existing, not a kernel lock: `--locks` says so and points to `--holders`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `LOCK path=/var/lib/dpkg/lock-frontend pid=1842 uid=0 comm=unattended-upgr type=POSIX mode=WRITE`
  - `HOLDER path=/dev/snd/pcmC0D0p pid=2210 uid=1000 comm=pipewire`
  - `DSTATE pid=412 tid=412 uid=0 comm=kworker/u16:3` (see `ula-dmesg` for hung-task stack traces)
  - `PSI scope=system`, then `PSI_SOME resource=io avg10=12.80 avg60=3.10 avg300=0.90` and `PSI_FULL ...` per resource
  - `LOCK_WAITING ...` for a process waiting for the lock; `... none` if there is no lock or holder
- **Exit Codes**: `0` OK (including "no holders"), `2` invalid arguments, `3` path not whitelisted, `4` UNAVAILABLE (PSI or `/proc/locks` not present, `/proc` mounted with `hidepid`, or processes the scanner could not examine; holders are then reported as unknown, never as "none").
- **Replay**: read-only; nothing is written to `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-proc-diag` (unprivileged `/proc/locks` + PSI; `--holders` via a directory-only scanner child holding `CAP_SYS_PTRACE` + `CAP_DAC_READ_SEARCH`) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-proc-diag` helper (`cmd /usr/local/libexec/ula/ula-proc-diag`), which validates the whitelisted path and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `fstat` (FreeBSD `fstat -f`); no `procstat -k` |
| **macOS** | Broker verb `proc-holders` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): `lsof` on an allowlisted path (same allowlist as Linux): which processes hold it; seeing other users' processes needs root |
| **Windows** | As `ula`, no privilege: Restart Manager (`RmGetList`) on allowlisted files/devices: process names and IDs only, no `PROCESS_VM_READ` |

## 8. Verification & Security Test Cases

1. **Directory-Only Scanner Test**: a test harness installs `ULA_SECCOMP_OPEN_DIRS_ONLY` and verifies that `/proc/self/fd` can be listed and its links read, while `/proc/self/environ`, `/proc/self/mem` and `/etc/hostname` cannot be opened by `openat`, `open` or `fopen` (shared with `ula-sock-diag`; `tests/c/open_dirs_only.c`).
2. **Holder Test**: a process of another UID opens `/run/lock/ula-test.lock`; `ula-proc-diag --holders /run/lock/ula-test.lock` prints its PID and `comm`, and the parent's `/proc/self/status` shows `CapEff: 0` and `CapPrm: 0` while it prints.
3. **Lock Owner Test**: hold an `flock`/`fcntl` lock on `/run/lock/ula-test.lock` from another UID; `--locks` returns the exact PID with zero capabilities.
4. **Path Whitelist Test**: `--holders /etc/shadow`, `--holders /home/user/doc.txt` and `--holders /var/lib/ula/secrets.vault` exit `3`; a symlink under `/run/lock` pointing at `/etc/shadow` exits `3` after `realpath`.
5. **Own-Process Test** (`tests/c/proc_diag.c`, run by `tests/security_boundary_test.sh`): lock and holder are attributed to the right PID; signals are denied.
6. **Hung Task (VM)**: `fsfreeze` a loop mount and `touch` a file on it; `--dstate` lists `touch` until the file system is thawed.
7. **No PID Interface Test**: every argument form that names a PID exits `2`.
