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

- **Capabilities**: `cap_sys_ptrace=ep,cap_dac_read_search=ep` (required strictly to `readlink()` `/proc/<pid>/fd/*` socket inodes belonging to other UIDs; drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only opens restricted strictly to `/proc/*/fd`, `/proc/*/comm`, `/proc/*/cgroup` (to extract unit name). Blocks `/proc/*/environ`, `/proc/*/mem`, `/proc/*/maps`, `/proc/*/auxv`, `/etc/*`, `/home/*`.
- **`seccomp-bpf` Policy**: Permits `AF_NETLINK` `NETLINK_SOCK_DIAG` only; **kills** process on `SYS_ptrace`, `SYS_process_vm_readv`, `AF_INET`/`AF_INET6`, and `execve`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-sock-diag [--listen | --all] [--tcp] [--udp] [--unix] [--port <1..65535>]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Process Memory/Env Reads**: Landlock + `seccomp` prevent `ptrace(2)` attachment and prevent reading process cmdlines, env vars, or memory.
- **No Packet Payload Inspection**: Queries kernel `sock_diag` socket state descriptors only—never reads socket buffers.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  `SOCK tcp LISTEN 127.0.0.53:53 pid=612 comm=systemd-resolve unit=systemd-resolved.service`
- **Exit Codes**: `0` OK, `1` no sockets matched filter, `2` invalid flags/port, `3` blocked `/proc` read or `SYS_ptrace` violation, `4` `NETLINK_SOCK_DIAG` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-sock-diag` (`NETLINK_SOCK_DIAG` + Landlock `/proc/*/fd` + `SYS_ptrace` blocked) |
| **FreeBSD / OpenBSD** | Narrow `doas` / unprivileged `sockstat -l` |
| **macOS** | Scoped XPC helper running `lsof -i -P -n` (metadata only) |
| **Windows** | `GetExtendedTcpTable` / `GetExtendedUdpTable` + `QueryFullProcessImageNameW` (non-admin Win32 IP Helper API) |

## 8. Verification & Security Test Cases

1. **Cross-UID Ownership Test**: Start a root-owned listener on `127.0.0.1:18080`; run `ula-sock-diag --listen --port 18080` as `UID ula` and confirm exact PID and `comm` are reported.
2. **Credential Isolation Test**: Verify `/proc/$(pidof ulad)/environ` cannot be opened inside `ula-sock-diag` and `SYS_ptrace` is blocked by `seccomp-bpf`.
