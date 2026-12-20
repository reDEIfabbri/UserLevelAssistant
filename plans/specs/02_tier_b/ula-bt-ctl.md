# Binary Specification: `ula-bt-ctl` (Bluetooth HCI Reset, Firmware & Safe Scan Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-bt-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero IP network access (`AF_BLUETOOTH` HCI control only) |

## 2. Purpose & Single Responsibility

Recovers hung Bluetooth HCI controllers (`hci0` reset / power cycle), inspects controller LMP/firmware revision (`HCIGETDEVINFO` + HCI `Read_Local_Version_Information`), and performs BLE / BR-EDR device discovery without `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capabilities**: `cap_net_admin=ep,cap_net_raw=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access limited strictly to `/sys/class/bluetooth` and `/sys/bus/usb/devices`. (Landlock does not mediate `connect()` to a Unix socket; the helper needs no D-Bus, and seccomp denies `AF_UNIX`.)
- **`seccomp-bpf` + `HCI_FILTER`**: Restricts raw sockets strictly to `AF_BLUETOOTH` (`BTPROTO_HCI`); installs an in-kernel `setsockopt(SOL_HCI, HCI_FILTER, ...)` mask allowing only `HCI_EVENT_PKT` / `HCI_COMMAND_PKT` and **dropping all `HCI_ACLDATA_PKT` and `HCI_SCODATA_PKT`** frames. Blocks `AF_INET`/`AF_INET6`/`AF_PACKET`/`AF_UNIX` and `execve`. After the filter is set, a second seccomp stage denies `setsockopt(SOL_HCI, HCI_FILTER)` (integer arguments), so the filter cannot be widened later.
- **Code-only part**: `HCI_FILTER` limits what the socket *receives*. With `CAP_NET_RAW` the kernel accepts any HCI command the helper *sends* (including ones that read stored link keys or start pairing), so the command set (`HCI_Reset`, `Read_Local_Version_Information`, inquiry / LE scan) comes from a fixed table selected by subcommand; seccomp cannot inspect the packet.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-bt-ctl info [<hciN>]
ula-bt-ctl reset <hciN>
ula-bt-ctl power <hciN> <on|off>
ula-bt-ctl scan <hciN> [--timeout <1..15>]
```

- Validates `<hciN>` strictly against `^hci[0-9]$`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero HID / Audio Payload Sniffing**: In-kernel `HCI_FILTER` blocks ACL and SCO data packets, ensuring `ula-bt-ctl` can never eavesdrop on Bluetooth keyboards, mice, or headset audio.
- **No Pairing Key Reads**: Never touches `/var/lib/bluetooth/*` link-key stores (`0700 root:root`).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `BT_INFO dev=hci0 bus=USB addr=xx:xx:xx:xx:12:34 up=true fw="IBT-20-1-3" lmp=5.1`
- **Exit Codes**: `0` OK, `1` HCI command/reset error, `2` invalid adapter name/timeout, `3` blocked ACL/key read or socket policy violation, `4` no Bluetooth controller / `bluetooth` kernel subsystem disabled.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-bt-ctl` (`AF_BLUETOOTH` + kernel `HCI_FILTER` dropping ACL/SCO) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-bt-ctl` helper (`cmd /usr/local/libexec/ula/ula-bt-ctl`), which validates the `ubtN` node and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `hccontrol inquiry` / `reset` |
| **macOS** | As `ula`, no privilege: `system_profiler SPBluetoothDataType` + `IOBluetooth` status. Radio power changes are not offered: there is no public API outside the console user's session (verify on a Mac) |
| **Windows** | As `ula`, no privilege: `BluetoothFindFirstRadio` / `BluetoothGetRadioInfo` status. Radio disable/enable: `ulad-svc` verb `bt-radio` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): PnP disable/enable of the Bluetooth radio device only |

## 8. Verification & Security Test Cases

1. **ACL Payload Filter Test**: Verify `getsockopt(HCI_FILTER)` inside `ula-bt-ctl` shows `HCI_ACLDATA_PKT` and `HCI_SCODATA_PKT` bits cleared in `type_mask`.
2. **Bluetooth Adapter Info Test**: Run `ula-bt-ctl info hci0` as `UID ula`; verify LMP/firmware version prints with exit `0`.
