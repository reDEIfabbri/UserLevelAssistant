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
| **Status** | Implemented (Milestone 3). Redesigned 2026-12-14; see §3.3. |

## 2. Purpose & Single Responsibility

Inspects touchpad, trackpoint, touchscreen, graphics tablet, MIDI/HID control-surface and mouse capabilities (device name and IDs, supported event types and codes, input properties, absolute-axis ranges) on laptops and quirky hardware, without letting `UID ula` read a single keystroke, pointer packet, or which keys are currently held down.

## 3. Privilege & Kernel Self-Confinement Contract

The guarantee is structural: after the device is opened, the process has no system call that can return input data, on any file descriptor.

### 3.1 Phases

1. **Everything but axis ranges comes from sysfs.** `/sys/class/input/event*/device/{name,phys,id/*,capabilities/*,properties,inhibited}` is world-readable (measured on Linux 6.12 and 7.2). `--list`, `--bits` and `--props` give up the group for good before they read anything and never open a `/dev/input` node. With `--abs`, the group sleeps (`setegid`) meanwhile.
2. **Landlock comes before the open**: read-only `/sys/class/input` and `/sys/devices`, and with `--abs` the one validated node. No second device can be opened at any time.
3. **Open (`--abs` only)**: takes the group back, opens the node `O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW`, then permanently drops the group (`setresgid(rgid, rgid, rgid)`, checked) and sets `PR_SET_DUMPABLE` to 0. The caller has the same UID; without that it could trace the process or copy the open device with `pidfd_getfd`. The node must have major 13 and the device number sysfs reported.
4. **Ranges only**: installs the filter below, compares the device's ID with sysfs, asks for each axis range and writes the result.

### 3.2 The last `seccomp-bpf` filter

An allowlist; everything else, on any file descriptor, kills the process:

- `ioctl` with exactly `EVIOCGID` or `EVIOCGABS(0..ABS_MAX)`. So not `EVIOCGKEY` (keys held now), `EVIOCGLED`, `EVIOCGSND`, `EVIOCGSW` (lid, headphone jack), `EVIOCGMTSLOTS` (touch positions), `EVIOCGRAB`, nor any set request.
- `write` to fd 1 and 2.
- `exit_group`.

There is no `read`, `mmap`, `recvmsg`, `splice`, `io_uring_*` or `openat`. `seccomp-bpf` cannot tell an evdev fd from any other, so the filter does not try to.

**`EVIOCGABS` note**: `struct input_absinfo` also carries the axis' current `value` (for example the last touch position). The helper erases it at once and never prints it; only `minimum`, `maximum`, `fuzz`, `flat` and `resolution` are reported.

### 3.3 Why the earlier design could not hold

The first version of this spec promised that `seccomp-bpf` would kill the process "if `read()` is called on any `/dev/input/*` descriptor (char major 13)". A `seccomp` filter only sees the syscall number and raw arguments: it cannot resolve a file descriptor to a device, so that rule cannot be written. It also left `EVIOCGKEY`/`EVIOCGSW` polling as an implementation promise. The redesign removes every read-type syscall instead and allows only an enumerated set of metadata ioctls.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-input-diag --list
ula-input-diag --device </dev/input/eventN> [--bits] [--props] [--abs]
```

- `<device>` matches `^/dev/input/event[0-9]{1,3}$` exactly and must be a character device with major 13 (`fstat` after open; otherwise exit `3`).
- Without options only the `INPUT` line is printed. `--bits` adds the supported codes, `--props` the properties, `--abs` the axis ranges.

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero-keylogging guarantee**: no `struct input_event` can be read (no read-type syscall exists after the open), no key/LED/switch/multitouch state can be polled (ioctl allowlist), and no device can be grabbed.
- **One device, one shot**: a single `--device` per run; no watch or repeat mode.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  ```text
  INPUT dev=/dev/input/event10 kind=touchpad name="ELAN07BA:00 04F3:3276 Touchpad" bus=0x18 id=04f3:3276 ver=0100 driver=hid-multitouch phys="i2c-ELAN07BA:00" props=[POINTER,BUTTONPAD]
  BITS type=key count=3 codes=BTN_LEFT,BTN_TOOL_FINGER,BTN_TOUCH
  ABS axis=ABS_X min=0 max=3210 fuzz=0 flat=0 res=31 size_mm=103
  ```
  Keys without a listed name are numbers and ranges (`1-83`). `inhibited=yes` means the device is switched off in the kernel. `--list` ends with `INPUTS count=N`.
- **Privacy**: serial numbers (`uniq`) are never shown, Bluetooth addresses are replaced by `xx:xx:xx:xx:xx:xx`.
- **Exit Codes**: `0` OK, `1` device open/ioctl failed, `2` invalid arguments, `3` not an evdev character device or other policy refusal, `4` no input devices, or the helper is not setgid `input`.
- **Replay**: read-only; nothing is written to `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-input-diag` (`2750 root:input` + ACL; sysfs, and one open for axis ranges, then no read-type syscalls) |
| **FreeBSD / OpenBSD** | `sysctl kern.evdev.input.*` / `usbhidctl -r` (report descriptor only) |
| **macOS** | As `ula`, no privilege: `ioreg -r -c IOHIDDevice` (HID descriptors only; Input Monitoring TCC is never granted) |
| **Windows** | As `ula`, no privilege: `GetRawInputDeviceList` + `GetRawInputDeviceInfoW(RIDI_DEVICEINFO)` in `ula`'s own session (metadata only, no message hook) |

## 8. Verification & Security Test Cases

1. **No Read Test** (`tests/c/input_diag.c`): under the last filter, every read-type system call, new opens, sockets and process calls end the process with `SIGSYS`.
2. **State Ioctl Test** (same file): `EVIOCGKEY`, `EVIOCGSW`, `EVIOCGLED`, `EVIOCGMTSLOTS`, `EVIOCGRAB` and all other requests do too; only `EVIOCGID` and `EVIOCGABS` reach the kernel.
3. **Frozen Helper Test** (VM): with its output blocked while it holds a device, the helper has no `input` in any position of `Gid:`, and `ula` gets an error for `/proc/<pid>/fd`, `/proc/<pid>/mem`, `ptrace` and `pidfd_getfd`.
4. **Capability Report Test** (VM): a `uinput` touchpad with a finger on it is reported with its properties and ranges, and never with the position.
5. **Membership Test**: `id ula` lacks `input`; `--list` works without opening any `/dev/input` node.
