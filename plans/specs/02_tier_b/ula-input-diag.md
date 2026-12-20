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
| **Status** | *Not implemented* (Milestone 3). Redesigned 2026-12-14; see §3.3. |

## 2. Purpose & Single Responsibility

Inspects touchpad, trackpoint, touchscreen, graphics tablet, MIDI/HID control-surface and mouse capabilities (device name and IDs, supported event types and codes, input properties, absolute-axis ranges) on laptops and quirky hardware, without letting `UID ula` read a single keystroke, pointer packet, or which keys are currently held down.

## 3. Privilege & Kernel Self-Confinement Contract

The guarantee is structural: after the device is opened, the process has no system call that can return input data, on any file descriptor.

### 3.1 Phases

1. **Metadata from sysfs (no device open)**: `--list` reads only `/sys/class/input/event*/device/{name,phys,uniq,id/*,capabilities/*,properties}` (world-readable) and exits. No `/dev/input` node is opened for `--list`.
2. **Open (`--device` only)**: with `egid == input`, opens exactly the one validated node `O_RDONLY | O_NONBLOCK | O_CLOEXEC`, then permanently drops the group (`setresgid(rgid, rgid, rgid)`; setgid execution adds no supplementary group) and sets `PR_SET_NO_NEW_PRIVS`. Landlock (read-only `/sys/class/input` and `/sys/devices`, nothing under `/dev`) is applied right after the open, so no second device can be opened.
3. **Ioctl-only phase**: installs the `seccomp-bpf` filter below, then issues the metadata ioctls and prints the result with `write(2)` to fd 1.

### 3.2 Ioctl-only `seccomp-bpf` filter

- **No read path at all**: `read`, `readv`, `pread64`, `preadv`, `preadv2`, `recvfrom`, `recvmsg`, `recvmmsg`, `splice`, `tee`, `sendfile`, `copy_file_range`, `mmap`, `mremap`, `io_uring_setup`, `io_uring_enter` and `io_uring_register` are denied (`EPERM`) for every file descriptor. `seccomp-bpf` cannot tell an evdev fd from any other (it sees no device major), so the filter does not try to: the helper simply has nothing left to read after phase 2.
- **No new files or processes**: `open`, `openat`, `openat2`, `creat`, `open_by_handle_at`, `execve`/`execveat`, `socket`, `ptrace` and `process_vm_*` are denied.
- **`write`** only to fd 1 and 2 (checked on the fd argument).
- **`ioctl` allowlist by request number**, matching the evdev encoding `_IOC(dir, 'E', nr, size)`:
  - `EVIOCGVERSION`, `EVIOCGID`;
  - `EVIOCGNAME(len)`, `EVIOCGPHYS(len)`, `EVIOCGUNIQ(len)`, `EVIOCGPROP(len)`: read direction, type `'E'`, `nr` `0x06`/`0x07`/`0x08`/`0x09`, any size (the filter masks out the size field);
  - `EVIOCGBIT(ev, len)`: read direction, type `'E'`, `nr` `0x20..0x3f` (which event codes the device *supports*, not their state);
  - `EVIOCGABS(abs)`: read direction, type `'E'`, `nr` `0x40..0x7f`, size `sizeof(struct input_absinfo)` (axis min/max/resolution; see the note below).
- **Explicitly denied ioctls** (any request not on the allowlist is denied; these are named because they leak live state): `EVIOCGKEY` (`nr 0x18`, keys currently held), `EVIOCGLED` (`0x19`), `EVIOCGSND` (`0x1a`), `EVIOCGSW` (`0x1b`, switch state such as lid or headphone jack), `EVIOCGMTSLOTS` (`0x0a`, live multitouch slot values), `EVIOCGKEYCODE`/`EVIOCGKEYCODE_V2`, `EVIOCGRAB`/`EVIOCREVOKE`, `EVIOCSCLOCKID`, `EVIOCSMASK`, and every set/force-feedback request.
- **`EVIOCGABS` note**: `struct input_absinfo` also carries the axis' current `value` (for example the last touch position). The helper zeroes and never prints `value`; only `minimum`, `maximum`, `fuzz`, `flat` and `resolution` are reported. Polling it in a loop is not possible because the helper takes a single `--device`, makes one call per axis, and exits.

### 3.3 Why the earlier design could not hold

The first version of this spec promised that `seccomp-bpf` would kill the process "if `read()` is called on any `/dev/input/*` descriptor (char major 13)". A `seccomp` filter only sees the syscall number and raw arguments: it cannot resolve a file descriptor to a device, so that rule cannot be written. It also left `EVIOCGKEY`/`EVIOCGSW` polling as an implementation promise. The redesign removes every read-type syscall instead and allows only an enumerated set of metadata ioctls.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-input-diag --list
ula-input-diag --device </dev/input/eventN> [--bits] [--props] [--abs]
```

- `<device>` matches `^/dev/input/event[0-9]{1,3}$` exactly and must be a character device with major 13 (`fstat` after open; otherwise exit `3`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero-keylogging guarantee**: no `struct input_event` can be read (no read-type syscall exists after the open), no key/LED/switch/multitouch state can be polled (ioctl allowlist), and no device can be grabbed.
- **One device, one shot**: a single `--device` per run; no watch or repeat mode.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `INPUT dev=/dev/input/event7 name="SynPS/2 Synaptics TouchPad" bus=0x11 id=0002:0007 props=[POINTER,BUTTONPAD] abs_x=(1268..5676 res=42)`
- **Exit Codes**: `0` OK, `1` device open/ioctl failed, `2` invalid arguments, `3` not an evdev character device or other policy refusal, `4` no evdev nodes present.
- **Replay**: read-only; nothing is written to `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-input-diag` (`2750 root:input` + ACL; open, drop `egid`, then ioctl-only `seccomp-bpf` with no read-type syscalls) |
| **FreeBSD / OpenBSD** | `sysctl kern.evdev.input.*` / `usbhidctl -r` (report descriptor only) |
| **macOS** | As `ula`, no privilege: `ioreg -r -c IOHIDDevice` (HID descriptors only; Input Monitoring TCC is never granted) |
| **Windows** | As `ula`, no privilege: `GetRawInputDeviceList` + `GetRawInputDeviceInfoW(RIDI_DEVICEINFO)` in `ula`'s own session (metadata only, no message hook) |

## 8. Verification & Security Test Cases

1. **No Read Test**: in a test build, a hook that calls `read`, `readv`, `pread64`, `io_uring_setup` or `mmap` on the open evdev fd after phase 2 gets `EPERM`; the helper exits `3`.
2. **State Ioctl Test**: hooks issuing `EVIOCGKEY`, `EVIOCGSW`, `EVIOCGLED`, `EVIOCGMTSLOTS` and `EVIOCGRAB` all get `EPERM`.
3. **Group Drop Test**: after phase 2, `/proc/self/status` shows `Gid:` without `input` in any position.
4. **Capability Report Test**: with a `uinput`-created test touchpad, `--device /dev/input/eventN --bits --props --abs` prints its name, `INPUT_PROP_POINTER`, and axis ranges, and never a `value=` field.
5. **Membership Test**: `id ula` lacks `input`; `--list` works without opening any `/dev/input` node.
