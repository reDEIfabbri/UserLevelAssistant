# Binary Specification: `ula-fw-install` (Inspected, Contained Firmware Install)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-fw-install` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Staging Directory** | `/var/cache/ula/fw-stage` (`0711 root:root`, created by `install.sh` and `ula.tmpfiles`) |
| **Install Directory** | `<firmware root>/updates/` only (`/lib/firmware/updates`, which is `/usr/lib/firmware/updates` on merged-`/usr` systems) |
| **Network Egress Policy** | None. Downloads are made by `ulad`'s `ula-fetch`, which records their SHA-256 |
| **Status** | Implemented (Milestone 2) |

## 2. Purpose & Single Responsibility

Installs one firmware file that a driver requests but the distribution does not ship, or ships in a version that does not work. Examples: a newer `iwlwifi-*.ucode`, or `rtl_bt/rtl8761bu_fw.bin`. Optionally it rebuilds the initramfs, for drivers that load before the root filesystem is mounted.

## 3. Security Model

Firmware runs on the device, and most devices can read and write host memory (DMA) unless an IOMMU confines them, so a malicious blob is close to kernel code. **No format check can tell good firmware from bad.** The boundary is the operator's approval: `ulad` asks before every `install` and `remove`, under every `approval_policy`, including `auto`. The approval is made informed, binding and contained:

- **Provenance**: `ulad` records the SHA-256 and URL of every `ula-fetch` download in `/var/lib/ula/fetch-ledger.tsv` (`0600`; `sha256 TAB url TAB time TAB task-id`, older lines without the task id). The Web UI lists it, newest first, at `GET /api/fetch-log`. The approval request states one of:
  - `PROVENANCE downloaded by ula-fetch from <url> at <time>`
  - `PROVENANCE NOT downloaded by ula-fetch: built, edited or copied by the AI. Check where it came from before approving`
  - `PROVENANCE NOT downloaded by ula-fetch since <time> (older records were removed): built, edited or copied by the AI, or downloaded before that. Check where it came from before approving`

  The last form appears once the ledger has been pruned: above 10,000 entries or 4 MiB, `ulad` drops the oldest and keeps at most 5,000 entries and 2 MiB. A `# pruned, complete since <time>` line at the top of the file records it.

  The hash comes from `ulad`'s own `inspect`, not from the AI.
- **Binding**: `install` takes the SHA-256 printed by `inspect`. The file is copied into a root-owned staging directory, hashed there, and installed from that copy. A different hash exits `3`.
- **Contained**: files go only into `<firmware root>/updates/<dest>`. The kernel searches `updates/` before the distribution's files, and no package owns it, so:
  - nothing the distribution installed is ever overwritten;
  - the report shows which distribution file (plain, `.zst` or `.xz`) the new file shadows;
  - `remove`, and `ula rollback` for the task, deletes it again.

  Directories are created and walked with `O_NOFOLLOW`, so a symlink in `updates/` cannot redirect the write.
- **Packages only (exit `3`)**: CPU microcode (`intel-ucode/`, `amd-ucode/`), AMD PSP/SEV firmware (`amd/`) and the signed Wi-Fi regulatory database (`regulatory.db*`).
- **No ELF ban**: the earlier draft rejected ELF and `#!` files. That bans real firmware (Qualcomm `.mdt`/`.mbn` images are ELF), and the kernel never runs firmware on the CPU. The detected type (`elf`, `zstd`, `xz`, `gzip`, `script-text`, `text`, `data`) is reported instead. Likewise there is no extension allow-list: the name is the one the driver requests.

## 4. CLI Synopsis & Argument Validation

```text
ula-fw-install inspect --dest <rel-path> <file>
ula-fw-install install --sha256 <64 hex> --dest <rel-path> [--rebuild-initramfs] <file>
ula-fw-install remove --dest <rel-path> [--rebuild-initramfs]
```

- `--dest` is the name the driver requests (see `dmesg`: `Direct firmware load for <name> failed`):
  - relative segments of `[A-Za-z0-9._+-]`
  - no segment starting with `.` (this also rules out `..`)
  - no empty segments
  - at most 6 levels and 200 bytes
- `<file>`:
  - its `realpath` lies under `/home/ula`, `/tmp/ula-work` or `/var/lib/ula/workspace` (where `ula-fetch` saves downloads);
  - it is opened `O_PATH|O_NOFOLLOW` and must be a regular, single-link file owned by `ula` or `ulad`, 1 byte to 128 MiB;
  - only then is it read, through `/proc/self/fd`. The staging code is shared with `ula-pkg-local` (`ula_stage_copy` in `helpers/common/ula_pkg.c`).
- The staging directory must be root-owned and not writable by others, otherwise exit `4`.
- `--rebuild-initramfs` runs the first tool found:
  - `update-initramfs -u -k all`
  - `mkinitcpio -P`
  - `dracut --regenerate-all --force`

## 5. Output Micro-Grammar & Exit Codes

```text
FW_INSPECT src=<name> sha256=<hex> size=<bytes> type=<elf|zstd|xz|gzip|script-text|text|data>
FW_TARGET dest=<fwroot>/updates/<rel> status=new|same|replaces-earlier-ula-file shadows=<distro file>|none
FW_INSPECT_OK src=<name> sha256=<hex>
FW_OK dest=<fwroot>/updates/<rel> sha256=<hex> status=installed|unchanged shadows=<...> initramfs=updated|failed|unavailable|not-requested
FW_REMOVED dest=<fwroot>/updates/<rel> status=removed|absent [initramfs=...]
```

| Exit | Meaning |
| :--- | :--- |
| `0` | Inspected / installed / removed (an absent file is not an error) |
| `1` | Write failed, a path in `updates/` is a symlink, or the initramfs rebuild failed (the file stays installed) |
| `2` | Bad arguments or `--dest`, source outside the roots, not a regular single-link file owned by `ula`/`ulad` |
| `3` | Packages-only destination, the file changed since inspection, or the destination is not a regular file |
| `4` | Firmware root or `sha256sum` missing, unsafe staging directory, or `--rebuild-initramfs` with no initramfs tool |

## 6. `ulad` Integration

- `inspect` needs no approval. `install` and `remove` always need it (`Ask: Always` in `internal/helpers`).
- For `install`, `ulad`:
  1. runs `inspect` itself through the broker;
  2. prefixes the report with the `PROVENANCE` line;
  3. records an `install_inspect` audit entry;
  4. rewrites the command to `install --sha256 <hash from inspect> --dest <rel> [--rebuild-initramfs] <file>`. If the AI passed a different `--sha256`, the step fails with exit `3` and no approval is requested;
  5. appends the report to the approval request (`pending_command`).
- A successful install with `status=installed` is recorded in the task (`firmware_files`), which makes the task rollback-able. `ula rollback <task>` runs `remove`, with `--rebuild-initramfs` if the install used it. A re-install of identical content (`unchanged`) is not recorded, so a rollback never removes a file an earlier task installed.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `ula-fw-install` via `ula-tierc-broker` (`<fwroot>/updates/` + `update-initramfs`/`mkinitcpio`/`dracut`) |
| **FreeBSD / OpenBSD** | Same model via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, always approved): FreeBSD firmware `.ko` from packages / `fwget`, OpenBSD `fw_update`. No `doas` rule |
| **macOS** | Not applicable (firmware ships with macOS and signed driver extensions) |
| **Windows** | `ulad-svc` verb `fw-install` (always approved): the whole driver package (INF + CAT + SYS) is staged into a SYSTEM-only directory and hash-pinned like the Linux inspect step, then `pnputil /add-driver <staged>.inf /install`; the OS signature check is reported, not a substitute for approval. Rollback `pnputil /delete-driver oemNN.inf /uninstall` (recorded per task) |

## 8. Verification (`tests/milestone1_helpers_test.sh`, `tests/milestone2_daemon_test.sh`, `cmd/ulad/fetch_ledger_test.go`)

Unprivileged test mode (`euid != 0`) uses these variables:

- `ULA_TEST_FW_SRC_ROOT`, `ULA_TEST_FW_STAGE`
- `ULA_TEST_FW_ROOT` (stands in for `/lib/firmware`)
- `ULA_TEST_FW_INITRAMFS` (fake rebuild tool)

The broker drops every `ULA_TEST_*` variable, and the helper ignores them as root.

1. `inspect` reports the hash, size, type, the `updates/` target and the shadowed `.zst` distribution file. It writes nothing and leaves the staging directory empty.
2. `install` writes a `0644` copy into `updates/` only, leaves the distribution file untouched and rebuilds the initramfs on request. A second install of the same content is `unchanged`.
3. Exit `3`:
   - a wrong `--sha256`
   - `intel-ucode/`, `amd-ucode/`, `amd/`, `regulatory.db` and `updates/` destinations
4. Exit `2`:
   - a missing `--sha256`
   - `..`, hidden names, absolute paths, empty segments and spaces in `--dest`
   - a source outside the roots
5. A symlinked directory inside `updates/` is not followed (exit `1`, nothing written to the link target).
6. `remove` deletes only the `updates/` copy and reports `absent` on a second run.
7. The fetch ledger records the provenance, escapes tabs and newlines, is `0600`, survives a daemon restart, and is pruned by entries and by size without calling a removed download the AI's own file.
8. `ulad` demo flow (`install firmware <file> as <rel>`): the approval request shows the `PROVENANCE NOT downloaded` line, the `FW_TARGET` report and the pinned hash. After approval the file is in `updates/`, and `ula rollback` removes it.
