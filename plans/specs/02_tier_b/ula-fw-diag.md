# Binary Specification: `ula-fw-diag` (Read-Only Host Firewall & Conntrack Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fw-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network traffic (netlink read-only local dumps) |

## 2. Purpose & Single Responsibility

Provides read-only inspection of host `nftables`, `iptables`, and `conntrack` state (rulesets, packet/byte drop counters, active NAT/state tables) so `ula` can diagnose why host firewall rules drop LAN/service packets—while preserving `ula-net-ctl`'s strict ban on firewall mutations.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_net_admin=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access limited strictly to `/etc/nftables.conf` (metadata compare) and `/proc/net/nf_conntrack` *(read-only summary)*.
- **`seccomp-bpf` Policy**: Restricts `NETLINK_NETFILTER` and `getsockopt` strictly to **read-only** queries (`NFT_MSG_GETTABLE`, `NFT_MSG_GETCHAIN`, `NFT_MSG_GETRULE`, `NFT_MSG_GETSET`, `IPCTNL_MSG_CT_GET`, `IPT_SO_GET_INFO`, `IPT_SO_GET_ENTRIES`). **Kills** process on any `NFT_MSG_NEW*`, `NFT_MSG_DEL*`, `IPT_SO_SET_REPLACE`, or `NETLINK_ROUTE` link modification, and blocks `execve` and `AF_INET`/`AF_INET6` traffic.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-fw-diag --nft [--table <name>] [--counters]
ula-fw-diag --iptables [--table filter|nat|mangle]
ula-fw-diag --conntrack-summary
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Rule Mutation**: `seccomp-bpf` guarantees at kernel level that `ula-fw-diag` can never add, flush, or reorder rules—making it impossible to weaken the Layer 4 `ula-worker.slice` Egress Firewall.
- **Privacy in Conntrack Summary**: Aggregates conntrack by `(proto, state, dst_port, count)` rather than dumping human user source/destination browsing logs indiscriminately.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  `NFT table=inet/filter chain=input policy=drop rules=14 drop_pkts=812 drop_bytes=64120`
- **Exit Codes**: `0` OK, `1` table/ruleset empty or missing, `2` invalid flags, `3` blocked write/mutation netlink call, `4` `nf_tables` / `conntrack` kernel subsystem missing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-fw-diag` (`cap_net_admin=ep` + `seccomp` RO netlink filter) |
| **FreeBSD / OpenBSD** | Two `doas` rules with pinned arguments, `cmd /sbin/pfctl args -sr` and `cmd /sbin/pfctl args -si`; a `pfctl` rule without `args` would allow `pfctl -d` (firewall off) |
| **macOS** | Narrow XPC helper running `pfctl -sr` / `socketfilterfw --getglobalstate` |
| **Windows** | Non-admin read-only `Get-NetFirewallRule` / `netsh advfirewall show allprofiles` |

## 8. Verification & Security Test Cases

1. **Mutation Block Test**: Attempt a `NFT_MSG_NEWRULE` or `NFT_MSG_DELTABLE` netlink message in a unit test harness under `ula-fw-diag`'s `seccomp-bpf` filter; verify immediate `SIGSYS` kill.
2. **Drop-Counter Diagnosis Test**: Drop packets to test port `9999` with an `nft` counter rule and verify `ula-fw-diag --nft --counters` reports the incremented drop count as `UID ula`.
