# Binary Specification: `ula-av-diag` (Sound Card, Mixer & Camera Metadata Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-av-diag` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |
| **Status** | Implemented (T15). Tests: `tests/c/av_diag.c` |

## 2. Purpose & Single Responsibility

Answers "why is there no sound / why is the camera not found" without letting `UID ula` hear, record or see anything. It reports sound-card and codec identity, PCM device list, mixer control names with their switch and volume state (for example "Master is muted"), jack-detect state, and V4L2 camera capabilities and formats.

It replaces the `video`, `audio` and `render` group memberships that `UID ula` had before 2026-12-14. Those groups give whole-device access: on most distributions `audio` opens `/dev/snd/pcmC*D*c` (microphone capture) and `video` opens `/dev/video*` (camera capture) and `/dev/fb*` (the physical console framebuffer). `UID ula` must not be able to capture the operator's room, voice or screen; it perceives only its own `:99` display through `ula-see`.

## 3. Privilege & Kernel Self-Confinement Contract

The helper runs in two phases. In the second one a device is open and the process can only send a few queries, so capture is impossible by construction, not by argument checking.

- **Capability**: `cap_dac_read_search=p`, effective only while the control and camera nodes are opened `O_RDONLY`, then dropped for good. `snd` works without it, except for the jacks.
- **Startup Self-Confinement**: `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: read-only access to `/proc/asound`, `/sys/class/sound`, `/sys/class/video4linux` and `/sys/devices`, and one rule per device file: `/dev/snd/controlC<N>` or `/dev/video<N>`, whose device number must be the one in sysfs. There is no rule for `/dev/snd/pcm*`, `/dev/snd/hw*`, `/dev/snd/midi*`, `/dev/snd/seq`, `/dev/snd/timer`, `/dev/fb*` or `/dev/dri/*`, so they cannot be opened even with the capability.
- **Phase 1 — public files**: cards, drivers, codecs, streams and whether they run, from `/proc/asound` and `/sys/class`.
- **Phase 2 — queries only**: once the nodes are open, a second `seccomp-bpf` filter kills the process for everything except `exit_group`, `write` to fd 1 and 2, and `ioctl` with one of these requests: ALSA `ELEM_LIST`, `ELEM_INFO`, `ELEM_READ`; V4L2 `QUERYCAP`, `ENUM_FMT`, `ENUM_FRAMESIZES`, `ENUMINPUT`. So there is no `read`, `mmap` or `openat`, and no `REQBUFS`, `STREAMON`, `ELEM_WRITE` or any other request. (This is stricter than the draft, which refused these calls one by one.) The process is not dumpable, so that others with the same UID cannot take over its open devices.
- **Why the control node is safe**: an ALSA control device (`controlC<N>`) carries mixer and jack metadata only; audio samples flow only through PCM nodes, which Landlock never allows. A V4L2 node can deliver frames only through `read()` or mapped buffers (`REQBUFS` + `mmap` + `STREAMON`), all deadly in phase 2. Level meters are mixer controls that follow the sound in the room: volatile controls are never read.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-av-diag snd [--card <0..31>]
ula-av-diag mixer --card <0..31>
ula-av-diag cam [--dev <0..63>]
```

- `--card` and `--dev` are decimal indexes only; no paths are accepted.
- No subcommand changes a mixer value or starts a stream. Unmuting or changing a volume stays with the operator (or a later, separately specified helper with its own review).

## 5. Hardcoded Safety Denylists & Boundaries

- **No capture**: no PCM, framebuffer, DRM or raw HID node can be opened (Landlock), and no device data can be read in phase 2 (`seccomp-bpf`).
- **No physical screen or camera images, ever**: `ula-see` stays limited to `:99`. A screenshot of the operator's own screen is something the operator attaches to a task; no helper takes one.
- **Control names only**: mixer output reports control names, switch state and volume percentage; byte and TLV data are never read.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `AV_SND card=0 id=PCH drv=snd_hda_intel name="HDA Intel PCH" codec="Realtek ALC257" pcm=[0c,0p,3p] running=[0p] jacks=[Headphone:unplugged; Mic:unplugged]`
  - `AV_MIXER card=0 controls=18 off_or_zero=1`, then one line per control, those that are off or at 0 % first: `control="Master Playback" switch=off volume=74%`. A switch and a volume with the same name share a line; channels are listed if they differ.
  - `AV_CAM dev=0 driver=uvcvideo card="Integrated Camera" bus=usb-0000:00:14.0-3 kind=camera streaming=yes formats=[MJPG:1280x720,YUYV:640x480]` (largest size per format)
- **Exit Codes**: `0` OK, `1` card or device not present, `2` invalid arguments, `3` policy refusal, `4` UNAVAILABLE (no ALSA / no V4L2 on this kernel, or the capability is missing).
- **Replay**: read-only; nothing is written to `reproduce.sh`.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-av-diag` (`cap_dac_read_search` + Landlock per-file device rules + phase-2 ioctl-only `seccomp-bpf`) |
| **FreeBSD** | `/dev/sndstat` text (world-readable) and `mixer(8)` read-only via `/dev/mixer*` ioctls; no `/dev/dsp*` access |
| **OpenBSD** | `sndioctl -n` read-only listing through `sndiod`; no `audio(4)` device access |
| **macOS** | As `ula`, no privilege: CoreAudio device/property enumeration only; TCC microphone/camera permission is never requested |
| **Windows** | As `ula`, no privilege: MMDevice API endpoint state only; no capture endpoint is activated |

## 8. Verification & Security Test Cases

1. **Nodes**: in `tests/c/av_diag.c`, of a made-up `/dev` only the control node that sysfs confirms can be opened, not PCM, hardware, timer, framebuffer, DRM or other camera nodes, and nothing for writing.
2. **No capture**: each of `read`, `readv`, `pread64`, `mmap`, `openat`, `write` to a device, and 14 requests such as `REQBUFS`, `STREAMON`, `READI_FRAMES` and `ELEM_WRITE` kills a process in phase 2.
3. **VM**: `snd-dummy` and `vivid`; without the capability exit `4`.
4. **Real hardware** (laptop: SOF/HDA sound card, USB camera): cards, jacks, muted controls and camera formats.
5. Not tested: USB sound cards, cameras that are not USB.
