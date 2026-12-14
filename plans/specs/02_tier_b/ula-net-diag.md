# Binary Specification: `ula-net-diag` (ICMP, ARP, PMTUD, DHCP Dry-Run & LLDP Diagnostics)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-net-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Subject to Layer 4 `ula-worker.slice` firewall: ICMP only with TTL/hop limit 1 (on-link hosts and the gateway), ARP/DHCP/LLDP on the local link; no TCP/UDP |

## 2. Purpose & Single Responsibility

Performs interface-bound network diagnostics without `UID 0`: ICMP echo (`ping -I <iface>`), ARP/neighbor discovery, Path-MTU blackhole detection (`IP_PMTUDISC_DO`), non-destructive DHCP `DHCPOFFER` lease discovery (UDP port 68), and passive LLDP/CDP switch-port discovery.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capabilities**: `cap_net_raw=ep,cap_net_bind_service=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access limited strictly to `/sys/class/net`, `/etc/hosts`, and `/etc/resolv.conf`.
- **`seccomp-bpf` (socket creation)**: `socket()` arguments are plain integers, so seccomp can allow only `AF_INET`/`AF_INET6` `SOCK_RAW`/`SOCK_DGRAM` with protocol ICMP/ICMPv6, and `AF_PACKET` with protocol `ETH_P_ARP`, `ETH_P_IP` (`dhcp-probe`) or `0x88cc` (LLDP); `ETH_P_ALL` and TCP/UDP sockets are denied.
- **Locked socket filters (receive side)**: the interface and protocol of a packet socket are set through `bind()`'s `sockaddr_ll`, which seccomp cannot read, and a later `bind()` can change them. So each `AF_PACKET` socket gets a classic-BPF filter matching only its frames (ARP; LLDP; IPv4 UDP to port 68), locked with `SO_LOCK_FILTER`, and then a second seccomp stage denies `socket`, `bind`, and `setsockopt(SO_ATTACH_FILTER|SO_DETACH_FILTER)`. The interface is validated (not `lo`) before the `bind()`.
- **Transmit side is code-only**: a packet socket can send any frame, and frames bypass the `inet` egress rules of Layer 4 (including IP packets addressed to the gateway's MAC). Before `arp`, `dhcp-probe` and `lldp` are implemented, the egress firewall needs a `netdev` egress-hook rule that drops frames from `skuid ula` other than ARP, LLDP and DHCPDISCOVER. Until then those subcommands exit `4`. (UDP from `UID ula` is dropped by Layer 4, so `dhcp-probe` must use a packet socket.)

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2026-12-14):** `ifaces`, `sockets` and `ping` (ICMP datagram socket, or raw with `cap_net_raw`, TTL 1) are implemented. `arp`, `pmtud`, `dhcp-probe` and `lldp` exit `4` until implemented.

```text
ula-net-diag ping -I <iface> [-c <1..10>] [-W <1..5>] <ipv4-literal>
ula-net-diag arp <iface> <target-ipv4>
ula-net-diag pmtud -I <iface> <ipv4-literal>
ula-net-diag dhcp-probe <iface> [--timeout <1..10>]
ula-net-diag lldp <iface> [--timeout <5..65>]
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Loopback / User Traffic Sniffing**: Refuses `lo`, and the locked socket filter drops non-LLDP/non-ARP/non-DHCP-reply frames in the kernel (cannot capture human operator HTTP/DNS/SSH packets).
- **Non-Destructive DHCP**: `dhcp-probe` sends only `DHCPDISCOVER` and logs received `DHCPOFFER` parameters (`yiaddr`, `router`, `dns`, `mtu`) without sending `DHCPREQUEST` or altering active IP/routing tables.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `PING iface=wlan0 target=192.168.1.1 tx=3 rx=3 rtt_ms=1.2`
  - `PMTUD iface=eth0 target=192.168.1.1 max_mtu=1420 (DF blackhole above 1420)`
  - `DHCP_OFFER iface=eth0 ip=192.168.1.50 gw=192.168.1.1 mtu=1500`
- **Exit Codes**: `0` OK, `1` probe timeout/unreachable, `2` invalid flags/interface, `3` blocked sniffing/loopback attempt, `4` missing `cap_net_raw` or `cap_net_bind_service`.

- **On-Link Only (ICMP side channel)**: Targets must be IPv4 literals (no DNS; exit `2` otherwise). Probes are sent with TTL / hop limit 1, and the egress firewall drops every other ICMP packet from the worker, so a probe reaches hosts on the local link and the gateway itself but is never forwarded. Otherwise ICMP payloads would be an exfiltration channel to any internet host. "Is the internet reachable?" is answered from `ulad`'s side (LLM backend and fetch proxy status), not by pinging remote hosts.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-net-diag` (`cap_net_raw,cap_net_bind_service` + `seccomp` + socket filter) |
| **FreeBSD / OpenBSD** | Unprivileged `ping -I` / `arp -n` + `doas` rule pinned to the `ula-net-diag` helper (`cmd /usr/local/libexec/ula/ula-net-diag`), which validates the interface and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs `tcpdump` only with the fixed filter `ether proto 0x88cc` |
| **macOS** | Unprivileged `ping -b <iface>`, `arp -n`, `ipconfig getpacket <iface>` |
| **Windows** | `IcmpSendEcho2Ex` (interface-bound), `SendARP`, WinSock `IP_DONTFRAGMENT` probe |

## 8. Verification & Security Test Cases

1. **Loopback Sniff Block Test**: Invoke `ula-net-diag lldp lo` or `arp lo 127.0.0.1`; verify immediate exit `3`.
2. **Non-Destructive DHCP Probe Test**: Run `ula-net-diag dhcp-probe eth0` on a test LAN; verify `DHCPOFFER` metadata is logged while `ip addr show eth0` remains unchanged.
3. **PMTUD Blackhole Test**: Simulate an interface with MTU 1400 on a veth pair and confirm `ula-net-diag pmtud` detects `max_mtu=1400`.
