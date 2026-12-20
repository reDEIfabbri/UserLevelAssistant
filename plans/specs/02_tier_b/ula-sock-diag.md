# Binary Specification: `ula-sock-diag` (Socket-to-PID / Unit Ownership Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-sock-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero outbound traffic (`NETLINK_SOCK_DIAG` only) |

## 2. Purpose & Single Responsibility

Resolves port ownership and active network bindings across all OS users (`(proto, local_addr:port, peer_addr:port, state, pid, comm, systemd_unit)`) when unprivileged `ss -tulnp` omits `-p` process metadata for non-`ula` services (e.g., determining whether port 53 is held by `systemd-resolved` or `dnsmasq`).

## 3. Privilege & Kernel Self-Confinement Contract

**Implementation status (2026-12-14):** implemented as described here. TCP/UDP/Unix socket tables come from `/proc/net/*`; `NETLINK_SOCK_DIAG` is allowed by the filter but not used yet.

- **Capabilities**: file capabilities `cap_sys_ptrace,cap_dac_read_search=ep`. At start the helper keeps only these two in the permitted set and immediately clears the effective set, so it reads `/proc/net/*` (world-readable, fixed paths) with no effective capability.
- **Base `seccomp-bpf`** (whole process): no `execve`/`execveat`, no sockets except `AF_NETLINK`, and no `ptrace`, `process_vm_readv` or `process_vm_writev`.
- **Scanner child (the only place capabilities are effective)**: forked after the socket tables are parsed. It first stacks `ULA_SECCOMP_OPEN_DIRS_ONLY` (`openat` only with `O_DIRECTORY`; `open`, `creat`, `openat2`, `open_by_handle_at` denied), then raises the two capabilities, walks `/proc/<pid>/fd` with `getdents64` + `readlinkat`, and writes `pid inode` pairs to a pipe **only for `socket:[inode]` links whose inode is in the parsed socket table**. It cannot open `/proc/<pid>/environ`, `mem`, `maps` or any regular file, and never sends link texts (which could name other users' open files).
- **Parent**: right after `fork` it drops every capability permanently (`capset` to zero), applies Landlock (read-only `/proc`), and only then reads the pipe and the world-readable `/proc/<pid>/comm` and `/proc/<pid>/cgroup` of the reported PIDs. If capabilities cannot be dropped or Landlock cannot be applied, it kills the child and exits `4`.
- **Why the scanner runs without Landlock**: a Landlock domain also denies ptrace-mode access (`/proc/<pid>/fd`) to every process outside the domain. With Landlock applied before the scan (the design until 2026-12-14) no owner was ever resolved, not even for `UID ula`'s own sockets. The scanner's file guarantee is the directory-only filter, and it receives no input other than the socket inode list.
- **Why the earlier description could not hold**: it claimed Landlock allowed `/proc/*/fd` while blocking `/proc/*/environ` and `/proc/*/mem`. Landlock rules are path allowlists without wildcards, so that rule set cannot be expressed, and blocking the `ptrace` syscall does not stop `open()` of those files with `CAP_SYS_PTRACE`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-sock-diag [--listen | --all] [--tcp] [--udp] [--unix] [--port <1..65535>]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Process Memory/Env Reads**: while capabilities are effective only directories can be opened (scanner child); the parent holds no capabilities. `ptrace(2)` and `process_vm_*` are denied throughout.
- **No Packet Payload Inspection**: Queries kernel `sock_diag` socket state descriptors only—never reads socket buffers.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  `SOCK tcp LISTEN 127.0.0.53:53 pid=612 comm=systemd-resolve unit=systemd-resolved.service`
- **Exit Codes**: `0` OK, `1` no sockets matched filter, `2` invalid flags/port, `3` policy refusal, `4` UNAVAILABLE (capabilities could not be dropped or Landlock could not be applied).

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-sock-diag` (`/proc/net/*` + directory-only scanner child holding `CAP_SYS_PTRACE` + `CAP_DAC_READ_SEARCH`; parent capability-free under Landlock) |
| **FreeBSD / OpenBSD** | Unprivileged `sockstat -l`, or a `doas` rule pinned to `cmd /usr/bin/sockstat args -l` for other users' sockets |
| **macOS** | Broker verb `sock-list` (`ula-tierc-broker`, root, read-only, no approval; fixed argv, output parsed and capped like Linux): `lsof -i -P -n` (metadata only: protocol, ports, process name; listing other users' sockets needs root) |
| **Windows** | As `ula`, no privilege: `GetExtendedTcpTable` / `GetExtendedUdpTable` + `QueryFullProcessImageNameW` with `PROCESS_QUERY_LIMITED_INFORMATION` |

## 8. Verification & Security Test Cases

1. **Cross-UID Ownership Test**: Start a root-owned listener on `127.0.0.1:18080`; run `ula-sock-diag --listen --port 18080` as `UID ula` and confirm exact PID and `comm` are reported.
2. **Credential Isolation Test**: `tests/c/open_dirs_only.c` verifies that under `ULA_SECCOMP_OPEN_DIRS_ONLY` `/proc/self/fd` is listable while `environ`, `mem` and regular files cannot be opened by any open variant.
3. **Owner Resolution Test**: `tests/security_boundary_test.sh` starts a listener and checks that `ula-sock-diag --listen --tcp --port <p>` reports its PID and `comm` (this caught the Landlock/ptrace bug).
