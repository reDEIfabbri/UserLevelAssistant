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

Lists USB devices and recovers hung ones (Wi-Fi/Bluetooth dongles, sound cards, serial adapters, DVB/SDR tuners) by `USBDEVFS_RESET`, autosuspend (`power/control`) or driver `unbind`/`bind`, without `UID 0`. It must never cut off the operator's keyboard or a disk in use.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_override=p` (permitted, not effective); measured as sufficient for the device node (`root:root 0664`), `power/control` (`0644`), `bind`/`unbind` (`0200`) and the exclusive open of a disk. `list` drops it first.
- **Order of an action**: 1. checks without the capability; 2. Landlock: read-only `/sys/bus`, `/sys/devices`, `/sys/block`, write access only to the files of this action, read access to the device's own disks; 3. the capability is effective while these are opened, then dropped for good; 4. the checks again, and the device must still be the same; 5. the action.
- **`seccomp-bpf` Policy**: the only `ioctl` is `USBDEVFS_RESET`; `execve`, sockets, `ptrace`, mounts and modules are blocked. `list` cannot open anything for writing.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-usb-ctl list
ula-usb-ctl reset <bus:dev | bus-port>
ula-usb-ctl autosuspend <bus-port> <on|auto>
ula-usb-ctl rebind <bus-port> <driver>
```

- `<bus:dev>` is `^[0-9]{3}:[0-9]{3}$`, `<bus-port>` is `^[0-9]+-[0-9]+(\.[0-9]+)*$` (root hubs have none), a driver name has only letters, digits, `_` and `-`.

## 5. Hardcoded Safety Denylists & Boundaries

Refused with exit `3`, for every action:

- **Hubs**: class `0x09`, or a device with ports.
- **Input devices**: an interface of class `0x03`, or an entry of `/sys/bus/hid/devices` below the device (receivers with their own driver). A sound card or headset with volume keys counts too.
- **Bluetooth adapters** while any Bluetooth input device is connected. Bluetooth LE keyboards are not below their adapter in sysfs (`uhid`), so one protects every adapter.
- **Devices without interfaces**: blocked by the system (USBGuard, `authorized=0`) or not configured. Nobody can tell what they are.
- **`usbfs`**: another program drives the device.
- **Disks in use**: every disk below the device is opened with `O_EXCL`. This finds mounts in other mount namespaces, LVM, RAID, encryption and swap, which `/proc/mounts` does not show, and nothing can start to use the disk before the action is done. If the check fails for another reason, the disk counts as in use. Only `autosuspend on` is allowed then; it does no harm.
- **Drivers** `usbhid`, `hid-generic`, `usbkbd`, `usbmouse`, `hub`, `usb`, `usbfs` for `rebind`. The kernel binds a driver only to devices it supports; `new_id` is not writable.

No other USB transfers (`USBDEVFS_SUBMITURB`, `USBDEVFS_CONTROL`), so traffic cannot be read or sent.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **`list`**: `USB 1-4 dev=001:005 id=0bda:8153 name="Realtek USB 10/100/1000 LAN" speed=5000M autosuspend=auto power=active drivers=vendor:r8152`, with `disks=` and `protected="<reason>"` where they apply. Names come from the device and are cleaned; serial numbers are never printed.
- **Actions**: `USB_OK action=autosuspend dev=1-4 old=auto control=on until=unplugged or reboot`, then `undo: ...`.
- **Replay**: not added to `reproduce.sh`; ports differ between machines. To keep `autosuspend on`, `ula` writes a udev rule with `ula-etc-patch`, which needs approval and is replayed.
- **Approval**: none, like other runtime Tier B changes.
- **Exit Codes**: `0` OK, `1` the kernel refused or the device changed meanwhile, `2` invalid syntax, `3` protected device or driver, `4` no such device.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-usb-ctl` (`cap_dac_override=p` + Landlock single-file rules) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-usb-ctl` helper (`cmd /usr/local/libexec/ula/ula-usb-ctl`), which validates the `ugenX.Y` node (refusing `ukbd`/`ums` HID nodes) and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs only `usbconfig reset` / `power_on` |
| **macOS** | Broker verb `usb-reset` (`ula-tierc-broker`, root, no approval; fixed argv, output parsed and capped like Linux): `IOUSBHostDevice` reset of a device named by location ID; refuses HID devices and disks with mounted volumes (resetting needs root) |
| **Windows** | `ulad-svc` verb `usb-restart` (LocalSystem; no approval, like Linux Tier B; needs administrator rights that no narrower account can hold, see `plans/CROSS_PLATFORM_PLAN.md` §4.9): PnP restart (`DIF_PROPERTYCHANGE`) of a device named by instance ID; refuses keyboard/mouse/HID classes and disks with mounted volumes |

## 8. Verification & Security Test Cases

1. `tests/c/usb_ctl.c` (made-up sysfs): every protected kind, names and serial numbers, a disk that cannot be checked, only the files of the action writable, only one ioctl.
2. `tests/milestone1_helpers_test.sh`: syntax, denied drivers.
3. VM with emulated devices (keyboard, tablet, hub, disk, sound card) as `ula`: all actions; refusals for input devices, hubs, a disk that is mounted, mounted in another namespace, swap, below device mapper, or has a mounted partition, a de-authorized device, and one held through `usbfs`.
4. Not tested: physical devices, a device that is really hung, a real Bluetooth keyboard.
