# Binary Specification: `ula-fw-install` (Verified Firmware Blob Installer & Initramfs Rebuilder)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fw-install` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Installs verified hardware firmware blobs (`.ucode`, `.bin`, `.fw`) into `/lib/firmware/` (or `/usr/lib/firmware/`) with `0644 root:root` permissions when missing from distro packages (e.g., newer Intel AX200 `.ucode` or legacy Wi-Fi/GPU blobs) and safely rebuilds the initial ramdisk (`update-initramfs -u` / `mkinitcpio -P`) without granting arbitrary root filesystem writes.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: Runs with `euid == 0` via `ula-tierc-broker` (root service that accepts jobs only from `UID ulad`, after `ulad`'s approval gate).
- **Integrity & Format Verification**: Verifies caller-supplied `--sha256 <hex>` against the staged firmware artifact, verifies the target file lacks ELF/PE executable magic headers (`\x7fELF`, `#!`), and writes atomically into the canonical firmware root (`/lib/firmware/` or `/usr/lib/firmware/`) with mode `0644 root:root`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-fw-install install --src <staged-blob> --dest <rel-firmware-path> --sha256 <64-hex> [--rebuild-initramfs]
ula-fw-install rebuild-initramfs
```

- `--dest` matches `^[A-Za-z0-9._/-]+\.(ucode|bin|fw|dat)$` with zero `..` traversal components.
- `--sha256` strictly requires 64 lowercase hex characters (`^[0-9a-f]{64}$`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Firmware Extension & Executable Reject**: Rejects `.sh`, `.so`, `.ko`, ELF binaries (`\x7fELF`), scripts (`#!`), and any destination path outside `/lib/firmware/` or `/usr/lib/firmware/`.
- **Mandatory SHA-256 Pinning**: Refuses installing unverified blobs lacking an explicit matching SHA-256 checksum.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `FW_OK dest=/lib/firmware/iwlwifi-cc-a0-77.ucode sha256=e3b0... initramfs=updated`
- **Replay Integration**: Emits SHA-256-verified firmware copy + `update-initramfs -u` / `mkinitcpio -P` step into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` write or initramfs error, `2` invalid path/extension/SHA-256 format, `3` checksum mismatch, ELF executable rejected, or traversal blocked, `4` firmware dir or initramfs tool missing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Hardware Firmware / Driver Staging Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-fw-install` (`/lib/firmware/` + `update-initramfs`/`mkinitcpio`) |
| **FreeBSD / OpenBSD** | Same helper via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only) staging firmware `.ko` / `fw_update` into `/boot/firmware/`. No `doas` rule |
| **macOS** | `launchd` XPC verb `fw-install` for signed driver/firmware bundles |
| **Windows** | `ulad-svc` Named Pipe verb `fw-install` running `pnputil /add-driver <signed.inf> /install` |

## 8. Verification & Security Test Cases

1. **ELF / Script Rejection Test**: Rename `/bin/sh` to `fake.ucode` and pass its real SHA-256 to `ula-fw-install install`; verify ELF magic detection aborts with exit `3`.
2. **Checksum Mismatch Test**: Pass an incorrect `--sha256` for a valid `.ucode` blob; confirm exit `3` and nothing written to `/lib/firmware/`.
3. **Valid Firmware & Initramfs Test**: Install a dummy `.fw` blob with valid SHA-256 and confirm `0644 root:root` permissions under `/lib/firmware/`.
