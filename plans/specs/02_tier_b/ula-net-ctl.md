# Binary Specification: `ula-net-ctl` (Interface Link, Wi-Fi Scan, Ethtool & Net Sysctl Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-net-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network egress (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Manages non-destructive physical/virtual link operations without `UID 0`: bringing interfaces up/down, running `nl80211` Wi-Fi SSID scans, querying `ethtool` driver/ring/offload capabilities, and testing whitelisted runtime `/proc/sys/net/{ipv4,core}/*` sysctls.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_net_admin=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Permits RO on `/sys/class/net` and RW only through single-file rules for the whitelisted keys, added at runtime (for `conf.<iface>.rp_filter`, after the interface name is validated).
- **`seccomp-bpf` Policy**: Restricts `socket(AF_NETLINK, ...)` **strictly** to `NETLINK_ROUTE` and `NETLINK_GENERIC` (`nl80211` + `ethtool`). **Kills** process on `NETLINK_NETFILTER`, `NETLINK_XFRM`, or `SO_SET_REPLACE` (protecting Layer 4 firewall rules from modification), and blocks `execve` and `AF_INET`/`AF_INET6` outbound streams.

## 4. CLI Synopsis, Subcommands & Argument Validation

**Implementation status (2027-01-02):** `link-up`, `link-down`, `wifi-scan` and `ethtool-info` (operstate) are implemented. `sysctl-test` validates its arguments (and `--dry-run`) but exits `4` until implemented.

```text
ula-net-ctl link-up <iface>
ula-net-ctl link-down <iface>
ula-net-ctl wifi-scan <iface>
ula-net-ctl ethtool-info <iface>
ula-net-ctl sysctl-test <whitelisted-key> <value>
```

- Whitelisted `sysctl-test` keys: `net.ipv4.ip_forward`, `net.ipv4.tcp_mtu_probing`, `net.ipv4.conf.<iface>.rp_filter`, `net.core.rmem_max`, `net.core.wmem_max`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Layer 4 Egress Firewall Protection**: `seccomp-bpf` blocks `NETLINK_NETFILTER` and `iptables` socket options—`ula-net-ctl` can never add, alter, or flush firewall chains.
- **No Tunnel / Interface Deletion** (code-enforced: `NETLINK_ROUTE` messages are passed by pointer, so seccomp cannot tell `RTM_NEWLINK` from `RTM_DELLINK`; the helper builds only the messages of its subcommands): Refuses creating outbound `tun`/`tap`/`wireguard` peer endpoints, renaming interfaces, or deleting virtual interfaces.
- **Last Connection Guard**: refuses `link-down` (exit `3`, also with `--dry-run`) when the interface carries a connection and no other interface with a default route (IPv4 or IPv6) has a carrier: without a network the assistant loses its AI model and cannot undo the change. An interface carries a connection if it has a default route or an address that is not link-local, or if a bridge, bond or VLAN with a default route uses it. Only the operator can switch off the last one. If the routes cannot be read, it refuses. Limit: it does not know which interface leads to the model, so with two uplinks it allows switching off either.
- `ula-svc` and the polkit rule refuse to *stop* the network services for the same reason; a restart is allowed. See [ula-svc.md](ula-svc.md).
- **Network names come from strangers**: everything except plain ASCII, and `"`, `\` and `%`, is shown as `%XX`. At most 40 networks are listed, strongest first.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `WIFI signal=-54dBm band=5GHz channel=36 security=WPA2 ssid="MyWorkshopNet"`, one line for each network, security and band, then `NET_OK action=wifi-scan iface=wlan0 networks=1 without_name=0 not_shown=0`. `security` is `open`, `open-encrypted`, `WEP`, `WPA`, `WPA/WPA2`, `WPA2`, `WPA2/WPA3`, `WPA3` or `enterprise`. `note=scan_incomplete_older_results`: the scan did not finish within 15 seconds, and the list is what the kernel already had.
  - `ETHTOOL iface=eth0 driver=r8169 link=1000Mb/s-Full autoneg=on`
- **Replay**: Verified `sysctl-test` or interface tweaks prompt persistence via `ula-etc-patch` (`/etc/sysctl.d/*.conf`) into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` ioctl/netlink error, `2` invalid interface/sysctl key, `3` blocked netfilter/tunnel/unsafe operation, `4` missing `cap_net_admin`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-net-ctl` (`cap_net_admin=ep` + `seccomp` blocking `NETLINK_NETFILTER`) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-net-ctl` helper (`cmd /usr/local/libexec/ula/ula-net-ctl`), which validates the interface name and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `ifconfig <iface> up/down/scan` (a raw `ifconfig` rule could change addresses and routes; `pfctl` is never reachable) |
| **macOS** | As `ula`, no privilege: reads (`networksetup -listallhardwareports`, `wdutil info`, scans). Changes (Wi-Fi power, joining a saved network) need an administrator: Broker verb `net-ctl` (`ula-tierc-broker`, root, no approval; fixed argv, output parsed and capped like Linux): same verb allowlist as Linux; no firewall or routing changes |
| **Windows** | As `ula`, no privilege: `netsh wlan show networks` and joining a saved profile. Adapter enable/disable: `ulad-svc` verb `net-adapter` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): `Enable-NetAdapter` / `Disable-NetAdapter` on physical adapters only; no WFP or route changes |

## 8. Verification & Security Test Cases

1. **Netfilter Blocking Test**: Confirm `seccomp-bpf` kills any `socket(AF_NETLINK, SOCK_RAW, NETLINK_NETFILTER)` inside `ula-net-ctl`.
2. **Wi-Fi Scan Test**: Execute `ula-net-ctl link-up wlan0` + `ula-net-ctl wifi-scan wlan0` as `UID ula`; verify SSID list returns with exit `0` and zero `sudo`.
3. **Non-Whitelisted Sysctl Block**: Run `ula-net-ctl sysctl-test kernel.dmesg_restrict 0`; verify exit `2`/`3`.
