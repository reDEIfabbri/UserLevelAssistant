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
- **`seccomp-bpf` stage 1 (every subcommand; implemented 2026-12-20)**: `socket()` arguments are plain integers, so seccomp allows only `AF_INET`/`AF_INET6` `SOCK_RAW`/`SOCK_DGRAM` with protocol ICMP/ICMPv6 (`ping`), and `AF_PACKET` `SOCK_RAW` with protocol **0**. A packet socket with protocol 0 receives nothing until it is bound, so no frame can queue on it before its filter is attached; the protocol is set by the `bind()` that follows. `ETH_P_ALL`, `SOCK_DGRAM` packet sockets, TCP/UDP and `AF_UNIX` sockets are denied. `setsockopt(SOL_PACKET, …)` is denied except `PACKET_ADD_MEMBERSHIP` (`lldp` joins `01:80:c2:00:00:0e`, which many NICs drop otherwise), so `PACKET_QDISC_BYPASS` and the mmap rings are refused.
- **Locked socket filters (receive side)**: the interface and protocol of a packet socket are set through `bind()`'s `sockaddr_ll`, which seccomp cannot read, and a later `bind()` can change them. So each `AF_PACKET` socket gets a classic-BPF filter matching only the probe's answers, locked with `SO_LOCK_FILTER` **before** the `bind()`: `arp` only ARP replies whose sender address is the target; `dhcp-probe` only unfragmented IPv4 UDP to port 68 carrying a BOOTREPLY with the probe's random `xid`; `lldp` only ether type `0x88cc`. Then **seccomp stage 2** denies `socket`, `socketpair`, `bind`, `connect` and `setsockopt`; for `lldp`, which only listens, also `sendto`/`sendmsg`/`sendmmsg`, `write`/`writev` on the socket, `dup*` and `fcntl(F_DUPFD*)`. The interface must not be `lo` (exit `3`) and must be an Ethernet-type interface that is up; it is looked up through the socket (`SIOCGIFINDEX`/`SIOCGIFHWADDR`), so it is the one in the caller's network namespace. `ula-net-diag sandbox-check` tries each refused call and prints the outcome (`tests/security_boundary_test.sh` requires every one to be `denied`).
- **Transmit side, kernel-enforced (done 2026-12-20)**: packet-socket frames bypass the `inet` egress rules of Layer 4 (including IP packets addressed to the gateway's MAC). A `netdev` egress table (`/etc/ula/l2-egress.nft.in`, loaded by `ula-l2-egress` with an explicit list of every interface and reloaded by udev when one appears) drops every frame from `skuid ula` except ARP, LLDP (`0x88cc`) and DHCPDISCOVER (IPv4 UDP `0.0.0.0:68 → 255.255.255.255:67`, BOOTREQUEST, DHCP option 53 = 1 as the **first** option). Verified in a user+network namespace (`tests/security_boundary_test.sh`, also in CI): IPv4, IPv6, VLAN-tagged frames, DHCPREQUEST, other DHCP sources and server-side messages are dropped, with and without `PACKET_QDISC_BYPASS`, and the sender's `send()` fails with `ENOBUFS`. A wildcard device list is deliberately not used: older kernels load it but attach it to nothing. Loading is non-fatal (kernels before 5.16 have no egress hook).
- **Requirements for `arp`, `dhcp-probe`, `lldp`** (implemented 2026-12-20; tested against a fake DHCP server and LLDP switch on a veth pair in `tests/security_boundary_test.sh`):
  - **Self-test before every probe that sends** (`arp`, `dhcp-probe`; `lldp` sends nothing): on the probe's interface (it may have appeared after the last reload, or the kernel may lack the hook), send one frame that the rule must drop (local experimental ether type `0x88b5`, to the interface's own MAC). If `send()` does not fail with `ENOBUFS`, the rule is not loaded: exit `4` without sending the probe. (A full transmit queue can also return `ENOBUFS`; that only matters if the rule is missing at the same moment.)
  - Stage 1 refuses `setsockopt(SOL_PACKET, PACKET_QDISC_BYPASS)` (seccomp can match the level and option numbers), so frames always take the queued path, which passes the egress hook on every kernel that has one; on Linux 7.2 the bypass path is filtered too, older kernels may differ.
  - `dhcp-probe` writes option 53 (`DHCPDISCOVER`) as the first option and never sends `DHCPREQUEST`, so it can see offers but never take a lease. It sets the broadcast flag (it has no address) and collects offers until `--timeout`, so a second server shows up as a possible rogue.
  - `arp` sends RFC 5227 probes (sender address `0.0.0.0`), so no neighbour cache on the link learns anything from it; up to 3 requests, 1 s apart, then 300 ms more listening, so a second MAC answering is reported as an address conflict.
  - Text from the network (DHCP domain, LLDP names and descriptions) is printed as printable ASCII only, with `"` and `\` replaced by `?`, and capped at 64 (80 for the system description) characters.
  - UDP from `UID ula` is dropped by Layer 4, so `dhcp-probe` must use a packet socket.

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2026-12-20):** `ifaces`, `sockets`, `ping` (ICMP datagram socket, or raw with `cap_net_raw`, TTL 1), `arp`, `dhcp-probe`, `lldp`, `pmtud` and `sandbox-check` are implemented. `ulad` gives `lldp` its `--timeout` plus 10 s, and `pmtud` 30 s (other helpers: 20 s).

**`pmtud`** uses the same ICMP sockets as `ping` (datagram, or raw with `cap_net_raw`), TTL 1, so the Layer 4 rule that lets on-link ICMP out covers it and nothing else is needed. `IP_MTU_DISCOVER` = `IP_PMTUDISC_PROBE` sets DF and lets the probe use sizes up to the interface MTU even when a smaller path MTU is cached. The interface (up, MTU) is read through the socket, so it works in a network namespace. After setup, seccomp stage 2 (no new sockets, bind, connect or setsockopt) is installed. Steps: one 68-byte echo (3 tries, 1 s each; none answered: `reply=none`, exit `1`), then the interface MTU (capped at 65535), then a binary search for the largest size the target answers in full (2 tries, 0.5 s each per size); at most 20 s. A send refused with `EMSGSIZE` counts as too large, other send errors (`ENOBUFS`) as a lost probe. Frag-needed ICMP is not used: with TTL 1 a router answers time-exceeded before it would check the MTU, so a blackhole only shows as missing replies.

```text
ula-net-diag ping -I <iface> [-c <1..10>] [-W <1..5>] <ipv4-literal>
ula-net-diag arp <iface> <target-ipv4>
ula-net-diag pmtud -I <iface> <ipv4-literal>
ula-net-diag dhcp-probe <iface> [--timeout <1..10>]
ula-net-diag lldp <iface> [--timeout <5..65>]      # default 31 s (LLDP is sent every 30 s)
ula-net-diag sandbox-check                          # prints which refused calls are denied
```

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Loopback / User Traffic Sniffing**: Refuses `lo`, and the locked socket filter drops non-LLDP/non-ARP/non-DHCP-reply frames in the kernel (cannot capture human operator HTTP/DNS/SSH packets).
- **Non-Destructive DHCP**: `dhcp-probe` sends only `DHCPDISCOVER` and logs received `DHCPOFFER` parameters (`yiaddr`, `router`, `dns`, `mtu`) without sending `DHCPREQUEST` or altering active IP/routing tables.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `PING iface=wlan0 target=192.168.1.1 tx=3 rx=3 rtt_ms=1.2`
  - `PMTUD iface=wg0 target=10.0.0.1 ttl=1 if_mtu=1500 max_mtu=1420 probes=12 note="DF packets above 1420 bytes get no reply (blackhole); an interface MTU of 1420 would avoid it"`, `PMTUD … if_mtu=1500 max_mtu=1500 probes=2` when no blackhole, or `PMTUD … reply=none note="…"` (exit `1`)
  - `ARP iface=eth0 target=192.168.1.1 mac=aa:bb:cc:dd:ee:ff rtt_ms=0.8` (with ` conflict_macs=… note="more than one host answers for this address"` when several answer), or `ARP iface=eth0 target=192.168.1.9 tx=3 reply=none` (exit `1`)
  - `DHCP_OFFER iface=eth0 ip=192.168.1.50 server=192.168.1.1 mask=255.255.255.0 gw=192.168.1.1 dns=192.168.1.1,9.9.9.9 mtu=1500 lease_s=86400 domain="lan"` per offer, then `DHCP_SUMMARY iface=eth0 offers=1 servers=1 lease_taken=no` (a `note` when more than one server answered); `DHCP_NO_OFFER …` (exit `1`) when none did
  - `LLDP iface=eth0 from=<mac> chassis=<mac> port="Gi1/0/12" ttl=120 port_desc="…" sys_name="sw1" sys_desc="…" mgmt=10.0.0.2 vlan=10`, or `LLDP_NONE …` (exit `1`)
- **Exit Codes**: `0` OK, `1` probe timeout/unreachable/interface missing or down, `2` invalid flags or not an Ethernet-type interface, `3` blocked sniffing/loopback attempt, `4` missing `cap_net_raw`, or (`arp`, `dhcp-probe`) the link-layer egress rule is not active on that interface, so nothing was sent.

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
2. **Non-Destructive DHCP Probe Test**: Run `ula-net-diag dhcp-probe eth0` on a test LAN; verify `DHCPOFFER` metadata is logged while `ip addr show eth0` remains unchanged. Automated on a veth pair (`tests/lib/l2_responder.py`): exactly one DISCOVER, no DHCPREQUEST.
4. **Egress self-test**: with the link-layer table not loaded for the interface, `arp` and `dhcp-probe` exit `4` and send nothing but the self-test frame (automated, including an interface created after the last reload).
5. **Sandbox check**: `ula-net-diag sandbox-check` (with `cap_net_raw`) reports every refused call as `denied`.
3. **PMTUD Blackhole Test** (automated in `tests/security_boundary_test.sh`, target in a second network namespace that only answers TTL-1 DF echoes): a silent drop above 1420 bytes gives `max_mtu=1420`; a peer veth MTU of 1400 gives 1400..1404 (veth allows 4 bytes for a VLAN tag); without `cap_net_raw` the unprivileged ICMP socket gives the same answers; no host gives `reply=none`, exit `1`.
