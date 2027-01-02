# Binary Specification: `ula-bt-ctl` (Bluetooth HCI Reset, Firmware & Safe Scan Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-bt-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero IP network access (raw HCI sockets only) |
| **Status** | Implemented (T14). Tests: `tests/c/bt_ctl.c` |

## 2. Purpose & Single Responsibility

Shows the state of a Bluetooth adapter (on, blocked, hanging, version), restarts a hung one, switches it on or off, and lists the named devices nearby. Pairing and connecting are not offered.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_net_admin=p`. Measured on Linux 6.12 and 7.2: `info` needs none (the kernel lets anybody read the adapter state and send `Read_Local_Version_Information`); `reset` and `power` need it for `HCIDEVDOWN`/`HCIDEVUP`; `scan` needs it while the management socket is bound. It is effective only for these calls and dropped for good before anything from outside is parsed. An earlier draft also had `cap_net_raw`; with it the kernel accepts any HCI command and passes on link keys, so it is not given.
- **Startup Self-Confinement**: `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: read-only access to `/sys/class/{bluetooth,rfkill,input}`, `/sys/bus/hid` and `/sys/devices`.
- **`seccomp-bpf`**: `socket()` only as `AF_BLUETOOTH`, `SOCK_RAW`, `BTPROTO_HCI`; `ioctl()` only `HCIGETDEVINFO` and `HCIGETCONNLIST`, plus `HCIDEVUP`/`HCIDEVDOWN` for `reset` and `power`; `setsockopt()` only for the filters below. `scan` gives up `socket()` and `setsockopt()` before it binds.
- **No payload, no keys (raw socket)**: without `CAP_NET_RAW` the kernel's own filter (`hci_sec_filter`) never passes ACL/SCO data, commands or key events to the socket, whatever `HCI_FILTER` asks for.
- **No keys (management socket)**: the kernel reports new link keys and long-term keys to every management socket that `CAP_NET_ADMIN` has bound. So a classic BPF socket filter is attached and locked (`SO_LOCK_FILTER`) before the bind. It passes `Device Found`, `Discovering` and the answers to `Start`/`Stop Discovery`; the kernel drops the rest. Verified by pairing two adapters while listening: without the filter the keys arrive, with it they do not.
- **Code-only part**: a bound management socket stays trusted, so a taken-over process could still *send* other management commands (for example switch the adapter off) until it ends. It could not read keys.
- **No driver loading**: without `/sys/class/bluetooth` no socket is opened, because that would load the kernel's Bluetooth code.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-bt-ctl info [<hciN>]
ula-bt-ctl reset <hciN>
ula-bt-ctl power <hciN> <on|off>
ula-bt-ctl scan <hciN> [--timeout <1..15>]
```

- `<hciN>` is `hci0` to `hci9`.
- `reset` switches the adapter off and on, which sets it up again. A bare `HCI_Reset` would leave it without its settings. It runs in its own session, so the adapter comes back even if the task is cancelled halfway. An adapter that is off is not reset.
- `scan` uses the kernel's device discovery, which pauses and resumes its own scans. It lasts 12 s by default; the kernel ends it after about 10 s.

## 5. Hardcoded Safety Denylists & Boundaries

- **Input devices**: `reset` and `power off` are refused while a Bluetooth keyboard, mouse or controller is connected. `power off` also needs a keyboard that does not use Bluetooth, because a sleeping one could not connect again.
- **No Pairing Key Reads**: see §3; `/var/lib/bluetooth` is not reachable either.
- **Names from strangers**: device names are cut to 39 printable ASCII characters and quoted. Nameless devices are only counted, and addresses are shortened to their last two bytes.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `BT_INFO dev=hci0 bus=USB port=1-10 addr=xx:xx:xx:xx:12:34 up=true blocked=no answers=true bluetooth=5.2 maker="Realtek" fw_rev=0x127c fw_sub=0xfd78 connections=0 errors_rx=0 errors_tx=0`, and a `NEXT:` line if something is wrong
  - `BT_OK action="reset" dev=hci0 up=true answers=true`
  - `BT_SCAN dev=hci0 named=2 unnamed=5`, then up to 20 lines `BT_DEVICE name="Headset" kind=audio type=classic rssi=-60 addr=xx:xx:xx:xx:56:78`
- **Exit Codes**: `0` OK, `1` the adapter hangs, is off, blocked or busy, `2` invalid arguments, `3` refused (§5), `4` no adapter or missing capability.
- **Replay**: temporary changes; nothing is written to `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-bt-ctl` (raw HCI socket without `CAP_NET_RAW`; management socket with a locked filter) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-bt-ctl` helper (`cmd /usr/local/libexec/ula/ula-bt-ctl`), which validates the `ubtN` node and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `hccontrol inquiry` / `reset` |
| **macOS** | As `ula`, no privilege: `system_profiler SPBluetoothDataType` + `IOBluetooth` status. Radio power changes are not offered: there is no public API outside the console user's session (verify on a Mac) |
| **Windows** | As `ula`, no privilege: `BluetoothFindFirstRadio` / `BluetoothGetRadioInfo` status. Radio disable/enable: `ulad-svc` verb `bt-radio` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): PnP disable/enable of the Bluetooth radio device only |

## 8. Verification & Security Test Cases

1. **Keys**: `tests/c/bt_ctl.c` sends every event code through the socket filter; only the scan results arrive, and the filter cannot be removed.
2. **Parser**: 200,000 random messages under AddressSanitizer.
3. **VM** (emulated adapters, `btvirt`): all actions, a hung adapter (`answers=false`), `rfkill`, a made-up Bluetooth keyboard, pairing during a scan.
4. **Real adapter** (Realtek RTL8852B, passed through to the VM): all actions; 20 resets killed at random moments always left it on.
5. Not tested: other makes, a real hang, a real Bluetooth keyboard, adapters that are not USB.
