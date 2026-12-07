# Binary Specification: `ula-input-diag` (Zero-Keylogging Input Device Capability Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-input-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped `setgid`** |
| **Owner : Group** | `root:input` |
| **Mode & POSIX ACL** | `2750` + `setfacl -m u:ula:rx` *(zero direct `input` group membership for `ula`)* |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Inspects physical touchpad, trackpoint, touchscreen, graphics tablet, MIDI/HID control-surface, and mouse hardware capabilities (`EVIOCGNAME`, `EVIOCGID`, `EVIOCGBIT`, `EVIOCGPROP`, `EVIOCGABS`, `libinput` quirks) on laptops and quirky hardware—without allowing `UID ula` to read a single keystroke or mouse packet.

## 3. Privilege & Kernel Self-Confinement Contract

- **Mechanism**: Executes with `egid == input` (`2750` + `u:ula:rx` ACL; `UID ula` is strictly excluded from `input`). Opens `/dev/input/event*` (`O_RDONLY | O_NONBLOCK`), immediately drops `egid`, sets `PR_SET_NO_NEW_PRIVS`, and locks `seccomp-bpf`.
- **Landlock LSM**: Read-only access restricted strictly to `/dev/input` and `/sys/class/input`.
- **`seccomp-bpf` Policy**: Permits `ioctl(2)` **strictly** for `evdev` metadata opcodes (`EVIOCGVERSION`, `EVIOCGID`, `EVIOCGNAME`, `EVIOCGPHYS`, `EVIOCGUNIQ`, `EVIOCGPROP`, `EVIOCGBIT`, `EVIOCGABS`); **immediately kills the process (`SIGSYS`) if `SYS_read`, `SYS_pread64`, `SYS_readv`, `SYS_preadv`, or `SYS_recv*` is called on any `/dev/input/*` descriptor** (char major `13`). Blocks `execve` and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-input-diag --list
ula-input-diag --device </dev/input/eventN> [--bits] [--props] [--abs]
```

- `<device>` matches `^/dev/input/event[0-9]{1,3}$` strictly.

## 5. Hardcoded Safety Denylists & Boundaries

- **Mathematical Zero-Keylogging Guarantee**: `seccomp-bpf` makes reading `struct input_event` streams physically impossible at the kernel syscall boundary, while `EVIOCGKEY` (live currently-held key bitmask) is also omitted/blocked so pressed keys can never be polled either.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `INPUT dev=/dev/input/event7 name="SynPS/2 Synaptics TouchPad" bus=0x11 id=0002:0007 props=[POINTER,BUTTONPAD] abs_x=(1268..5676)`
- **Exit Codes**: `0` OK, `1` device open/ioctl failed, `2` invalid `/dev/input/eventN` path, `3` blocked `read()` / `EVIOCGKEY` call, `4` no evdev nodes present.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-input-diag` (`2750 root:input` + ACL + `seccomp` blocking `read(2)`) |
| **FreeBSD / OpenBSD** | `libinput list-devices` / `sysctl kern.evdev.input.*` |
| **macOS** | Unprivileged `ioreg -r -c IOHIDDevice` (HID descriptors only; Input Monitoring TCC not granted) |
| **Windows** | `GetRawInputDeviceList` + `GetRawInputDeviceInfoW(RIDI_DEVICEINFO)` (metadata only, no message hook) |

## 8. Verification & Security Test Cases

1. **Keylogging Prevention Test**: Attempt `read(evdev_fd, buf, sizeof(buf))` or `ioctl(evdev_fd, EVIOCGKEY(...))` in a security test build; confirm `seccomp-bpf` terminates with `SIGSYS` / exit `3`.
2. **Touchpad Quirks Test**: Run `ula-input-diag --list` as `UID ula`; verify `id ula` lacks `input` while touchpad/mouse capability descriptors print cleanly.
