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
- **Transmit side, kernel-enforced (done 2026-12-20)**: packet-socket frames bypass the `inet` egress rules of Layer 4 (including IP packets addressed to the gateway's MAC). A `netdev` egress table (`/etc/ula/l2-egress.nft.in`, loaded by `ula-l2-egress` with an explicit list of every interface and reloaded by udev when one appears) drops every frame from `skuid ula` except ARP, LLDP (`0x88cc`) and DHCPDISCOVER (IPv4 UDP `0.0.0.0:68 → 255.255.255.255:67`, BOOTREQUEST, DHCP option 53 = 1 as the **first** option). Verified in a user+network namespace (`tests/security_boundary_test.sh`, also in CI): IPv4, IPv6, VLAN-tagged frames, DHCPREQUEST, other DHCP sources and server-side messages are dropped, with and without `PACKET_QDISC_BYPASS`, and the sender's `send()` fails with `ENOBUFS`. A wildcard device list is deliberately not used: older kernels load it but attach it to nothing. Loading is non-fatal (kernels before 5.16 have no egress hook).
- **Requirements for `arp`, `dhcp-probe`, `lldp`** (not implemented yet; exit `4` until then):
  - **Self-test before every probe**: on the probe's interface (it may have appeared after the last reload, or the kernel may lack the hook), send one frame that the rule must drop (local experimental ether type `0x88b5`, to the interface's own MAC). If `send()` does not fail with `ENOBUFS`, the rule is not loaded: exit `4` without sending the probe. (A full transmit queue can also return `ENOBUFS`; that only matters if the rule is missing at the same moment.)
  - The seccomp filter refuses `setsockopt(SOL_PACKET, PACKET_QDISC_BYPASS)` (seccomp can match the level and option numbers), so frames always take the queued path, which passes the egress hook on every kernel that has one; on Linux 7.2 the bypass path is filtered too, older kernels may differ.
  - `dhcp-probe` writes option 53 (`DHCPDISCOVER`) as the first option and never sends `DHCPREQUEST`, so it can see offers but never take a lease.
  - UDP from `UID ula` is dropped by Layer 4, so `dhcp-probe` must use a packet socket.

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
| **macOS** | As `ula`, no privilege: `ping -c` with TTL 1 (on-link only; ICMP from `ula` is limited by the Seatbelt profile, `plans/CROSS_PLATFORM_PLAN.md` §4.12), `arp -n`, `ipconfig getpacket <iface>` |
| **Windows** | As `ula`, no privilege: `IcmpSendEcho2Ex` (interface-bound, TTL 1; the WFP filters of `plans/CROSS_PLATFORM_PLAN.md` §4.6 drop everything else from `ula`), `SendARP` |

## 8. Verification & Security Test Cases

1. **Loopback Sniff Block Test**: Invoke `ula-net-diag lldp lo` or `arp lo 127.0.0.1`; verify immediate exit `3`.
2. **Non-Destructive DHCP Probe Test**: Run `ula-net-diag dhcp-probe eth0` on a test LAN; verify `DHCPOFFER` metadata is logged while `ip addr show eth0` remains unchanged.
3. **PMTUD Blackhole Test**: Simulate an interface with MTU 1400 on a veth pair and confirm `ula-net-diag pmtud` detects `max_mtu=1400`.
