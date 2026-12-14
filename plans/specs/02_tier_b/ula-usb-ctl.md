# Binary Specification: `ula-usb-ctl` (USB Reset, Autosuspend & Driver Rebind Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-usb-ctl` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Recovers hung USB Wi-Fi/Bluetooth dongles, USB audio DACs, serial adapters, and DVB/SDR tuners on older USB 2.0/3.0 host controllers by issuing `USBDEVFS_RESET`, toggling USB autosuspend (`/sys/bus/usb/devices/*/power/control`), and triggering driver `unbind`/`bind` without `UID 0`.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_override=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Access restricted strictly to `/dev/bus/usb` (ioctl reset), `/sys/bus/usb/devices` (`power/control`, `bInterfaceClass`, `authorized`), `/sys/bus/usb/drivers` (`bind`/`unbind`), and RO `/proc/mounts` (for mounted storage safety checks).
- **`seccomp-bpf` Policy**: Blocks `execve`, all network socket creation, and restricts ioctl on `/dev/bus/usb/*` strictly to `USBDEVFS_RESET`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-usb-ctl list
ula-usb-ctl reset <bus:dev>
ula-usb-ctl autosuspend <bus-port> <on|auto>
ula-usb-ctl rebind <bus-port> <driver>
```

- Validates `<bus:dev>` as `^[0-9]{3}:[0-9]{3}$` and `<bus-port>` as `^[0-9]+-[0-9]+(\.[0-9]+)*$`.

## 5. Hardcoded Safety Denylists & Boundaries

- **USB HID Protection**: Inspects every interface `bInterfaceClass` under `<bus-port>:*/bInterfaceClass` before acting; **hard-blocks** `0x03` (USB HID keyboards, mice, touchscreens) so `ula` can never reset or disrupt the human operator's physical input devices.
- **Mounted Mass-Storage Protection**: Hard-blocks `0x08` (USB mass storage) whenever any partition on that USB target is currently mounted in `/proc/mounts` (prevents filesystem corruption).
- **No Raw URB Bulk/Control Sniffing**: Only issues `USBDEVFS_RESET` (never `USBDEVFS_SUBMITURB` to read/snoop device traffic).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `USB_OK action=autosuspend dev=1-4 control=on`
- **Replay**: Verified `autosuspend <bus-port> on` emits a persistent `udev` rule suggestion or kernel quirk note (`usbcore.autosuspend=-1` / `ATTR{power/control}="on"` via `ula-etc-patch`) into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` USB ioctl/sysfs write failed, `2` invalid bus/port syntax, `3` HID or mounted storage device blocked, `4` target USB node missing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-usb-ctl` (`cap_dac_override=ep` + Landlock `/dev/bus/usb` & `/sys/bus/usb`) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-usb-ctl` helper (`cmd /usr/local/libexec/ula/ula-usb-ctl`), which validates the `ugenX.Y` node (refusing `ukbd`/`ums` HID nodes) and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `usbconfig reset` / `power_on` |
| **macOS** | Narrow XPC helper calling `IOUSBHostDevice::reset` (excluding `IOHIDDevice`) |
| **Windows** | Scoped PnP `SetupDiCallClassInstaller(DIF_PROPERTYCHANGE)` restart excluding HID (`GUID_DEVCLASS_KEYBOARD`/`MOUSE`) and mounted disk volumes |

## 8. Verification & Security Test Cases

1. **USB HID Block Test**: Run `ula-usb-ctl reset` or `rebind` targeting an attached physical USB keyboard (`bInterfaceClass == 03`); verify immediate exit `3` with zero USB reset sent.
2. **Mounted USB Drive Block Test**: Mount a USB flash drive (`/dev/sdb1`) and invoke `ula-usb-ctl rebind` on its bus-port; verify exit `3`.
3. **USB DAC Autosuspend Test**: Toggle `autosuspend 1-4 on` on a USB audio DAC (`0x01`); confirm `/sys/bus/usb/devices/1-4/power/control` changes to `on`.
