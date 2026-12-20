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
| **Status** | *Not implemented* (Milestone 3, domain B6) |

## 2. Purpose & Single Responsibility

Answers "why is there no sound / why is the camera not found" without letting `UID ula` hear, record or see anything. It reports sound-card and codec identity, PCM device list, mixer control names with their switch and volume state (for example "Master is muted"), jack-detect state, and V4L2 camera capabilities and formats.

It replaces the `video`, `audio` and `render` group memberships that `UID ula` had before 2026-12-14. Those groups give whole-device access: on most distributions `audio` opens `/dev/snd/pcmC*D*c` (microphone capture) and `video` opens `/dev/video*` (camera capture) and `/dev/fb*` (the physical console framebuffer). `UID ula` must not be able to capture the operator's room, voice or screen; it perceives only its own `:99` display through `ula-see`.

## 3. Privilege & Kernel Self-Confinement Contract

The helper runs in two phases. The second phase cannot read data from any device, so capture is impossible by construction, not by argument checking.

- **Capability**: `cap_dac_read_search=ep`, used only to open control and camera nodes `O_RDONLY`; all other capabilities are dropped at start.
- **Startup Self-Confinement**: `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: read-only access to `/proc/asound`, `/sys/class/sound`, `/sys/class/video4linux`, and to these device files, added one rule per file: `/dev/snd/controlC<N>` and `/dev/video<N>`. Landlock has no rule for `/dev/snd/pcm*`, `/dev/snd/hw*`, `/dev/snd/midi*`, `/dev/snd/seq`, `/dev/snd/timer`, `/dev/fb*` or `/dev/dri/*`, so they cannot be opened even with the capability.
- **Phase 1 — text metadata**: reads `/proc/asound/cards`, `/proc/asound/card<N>/{id,codec#*,pcm*/info}` and the `/sys/class` attributes.
- **Phase 2 — ioctl-only**: before the first device open, the helper adds a second `seccomp-bpf` filter (filters stack and cannot be removed):
  - `openat` only with `O_RDONLY|O_CLOEXEC` (checked on the flags argument);
  - `read`, `readv`, `pread64`, `preadv`, `preadv2`, `mmap`, `mremap`, `splice` and `sendfile` are denied (`EPERM`);
  - `write` only to fd 1 and 2 (checked on the fd argument);
  - `ioctl` only with these request numbers: ALSA `SNDRV_CTL_IOCTL_PVERSION`, `CARD_INFO`, `ELEM_LIST`, `ELEM_INFO`, `ELEM_READ`, `TLV_READ`; V4L2 `VIDIOC_QUERYCAP`, `VIDIOC_ENUM_FMT`, `VIDIOC_ENUM_FRAMESIZES`, `VIDIOC_ENUMINPUT`, `VIDIOC_G_FMT`. `ELEM_WRITE`, `ELEM_LOCK`, `VIDIOC_REQBUFS`, `VIDIOC_STREAMON`, `VIDIOC_QBUF`/`DQBUF` and every other request are denied.
  - `execve`, `socket` and `ptrace` are denied in both phases.
- **Why the control node is safe**: an ALSA control device (`controlC<N>`) carries mixer and jack metadata only; audio samples flow only through PCM nodes, which Landlock never allows. A V4L2 node can deliver frames only through `read()` or mapped buffers (`REQBUFS` + `mmap` + `STREAMON`), all denied in phase 2.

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
- **Control names only**: mixer output reports control names, switch state and volume percentage; it never prints card-specific firmware blobs or TLV binary data beyond dB ranges.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `AV_SND card=0 id=PCH drv=snd_hda_intel codec="Realtek ALC257" pcm=[0p,0c,3p,7p] jacks=[Headphone:unplugged,Mic:unplugged]`
  - `AV_MIXER card=0 control="Master Playback Switch" value=off` / `AV_MIXER card=0 control="Master Playback Volume" value=74%`
  - `AV_CAM dev=0 driver=uvcvideo card="Integrated Camera" caps=[capture,streaming] formats=[MJPG:1280x720,YUYV:640x480]`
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

1. **No PCM Open**: run `ula-av-diag snd` under `strace -f`; verify no `openat` of `/dev/snd/pcm*`, and that a test build that tries to open `pcmC0D0c` gets `EACCES` from Landlock.
2. **No Device Read**: in phase 2, a test hook calling `read()` on the open `controlC0` fd is killed or gets `EPERM`.
3. **No Camera Streaming**: with a `vivid` test camera, a test hook issuing `VIDIOC_REQBUFS` gets `EPERM`, and no `mmap` succeeds.
4. **Group Removal**: `id ula` on an installed system lists none of `video`, `audio`, `render`; `scripts/install.sh` removes them on upgrade.
5. **Mixer Report**: on a machine with `Master Playback Switch` off, `ula-av-diag mixer --card 0` prints `value=off` for that control and exits `0`.
