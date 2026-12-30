# Binary Specification: `ula-recover` (Copy a Failing Disk, Recover Files from the Copy)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-recover` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`)* |
| **Network Egress Policy** | None (socket creation denied) |
| **Tools** | `ddrescue` (Debian `gddrescue`, Arch `ddrescue`), `photorec` and `testdisk` (`testdisk`) |
| **Status** | Implemented (`helpers/tier_c/ula-recover.c`) |

## 2. Purpose & Single Responsibility

Saves what is still readable from a disk that is failing, was formatted by mistake or lost its partition table. It works in two steps:

1. `image` copies the disk once, read-only, and skips bad areas first. The original is not needed after that.
2. `partitions` and `files` work on the copy only.

It never writes to the damaged disk and does not repair it. `ula-fsck` refuses failing disks and tells the AI to copy the data first; this helper is that missing step.

## 3. CLI

```bash
ula-recover image [--dry-run] <block-dev> <name>
ula-recover retry [--dry-run] <block-dev> <name>
ula-recover partitions <name>
ula-recover files [--dry-run] [--types <jpg,pdf,...>] <name>
ula-recover status [<name>]
ula-recover stop <name>
```

| Command | Runs | Approval |
| :--- | :--- | :--- |
| `image` | `ddrescue -n <dev> disk.img disk.map`; the same command again continues it | Always |
| `retry` | `ddrescue -d -r1`: tries the bad areas once more, which strains the disk | Always |
| `partitions` | `testdisk /list`: the partition table; then `testdisk /cmd disk.img partition_gpt,analyze,list`: partitions found by their file systems, also without a table | Never |
| `files` | `photorec /cmd disk.img ...`: files found by their content | Always |
| `status`, `stop` | Progress from the map file; ends a running copy or search | Never |

- `<name>` matches `^[A-Za-z0-9_-]{1,32}$`. `<block-dev>` is checked as in `ula-fsck`.
- `--types` takes only names from a fixed list. The default leaves out `txt`, `gz`, `tar` and `bz2`, which match a lot of system data. No other option reaches a tool. `testdisk` is never started in a mode that can write a partition table.
- Exit codes: `0` finished; `1` in use, no space, still running or tool failed; `2` usage; `3` refused; `4` no such device or `TOOL_MISSING` (then the missing-tool rule applies, [ula-pkg-install §4.1](ula-pkg-install.md)).

## 4. Where the Data Goes

Everything goes to `/var/lib/ula-recover/<name>/` (`0700 root`). There is no option for another place, so the AI cannot choose where root writes. The system disk is often too small, so **the operator mounts a large enough disk at `/var/lib/ula-recover`** first.

`image` refuses to start if:

- that directory is on the disk that is to be copied (all layers are followed: partition, LVM, RAID, LUKS);
- the directory is not private to root (`0700`), which also refuses FAT, exFAT and NTFS;
- the free space is less than the size of the device plus 1 GiB. What an earlier run already copied is subtracted. The copy is sparse, but its final size is not known in advance;
- another image with this name came from a different disk. A hash of size, model, serial number and position on the disk is stored with the image, so that a continued copy cannot mix two disks.

## 5. Security Model

- **The AI does not see the contents.** The copy and the recovered files can hold private data of every user of that disk. `UID ula` cannot open the directory. The output has only numbers: size, percentage, bad areas, and files per type. Recovered file names are not printed, because `photorec` takes some of them from titles inside the files. The operator looks through the result as root.
- **Confinement** (`ula_tool.c`, as in `ula-fsck`): `UID 0` without capabilities, `no_new_privs`, no network, fixed environment. Landlock allows `ddrescue` to read that one device and write this one directory. `photorec` and `testdisk`, which parse data that whoever wrote the disk controls, get no device at all, only the directory.
- **Disk in use**: refused with `O_EXCL`. The descriptor stays open during the copy, so nobody can mount the disk meanwhile. A changing disk gives a useless copy.
- **Approval**: `ulad` runs `--dry-run` first and shows the disk (model, size, health), the target with its free space, and for a failing disk a warning that every read can make it worse and that a data recovery company may be the better choice for irreplaceable data.
- **No deletion**: the helper never deletes an image or recovered files. The operator does.

## 6. Long Runs

A copy can take many hours. The helper answers within 14 minutes (`ulad` waits 15) with `RECOVER_RUNNING`, and the tool goes on in its own session under a lock on the directory. `status` reads the map file.

A supervisor process owns the run. It holds the lock, looks every 2 seconds for a stop request, the free space and the number of files, ends the tool, and writes the outcome. If the supervisor dies, the kernel ends the tool with it, and the next `status` shows `interrupted`.

Unlike a repair, stopping is safe. After a restart of the computer or of `ula-tierc-broker`, the same `image` command continues from the map file.

`files` needs a watchdog: when the target is full, `photorec` waits for a key press instead of ending. The helper stops it when less than 1 GiB is free, and also after 500,000 files.

## 7. Measured in the VM (Debian 13, 2026-12-30)

| Question | Result |
| :--- | :--- |
| Capabilities for `ddrescue` | None. Run by `ula_tool_run` as in `ula-fsck`, it copied a device with 100 KiB of bad sectors; it needs no `ioctl` on the device |
| `photorec` unattended | Works with `/cmd` and without a terminal, with no device and no capability; exit status 0 |
| `photorec` as `nobody` | Works on a copy that it may read |
| Killed copy | The same command completed it, and the copy was identical. After 3 s the map file had no progress yet, so a kill loses the latest progress. `--mapfile-interval=5` limits that to about 5 s |
| Full target | `ddrescue` ends with status 1. `photorec` waits for input until it is killed |
| False finds | In a 64 MiB test image, 802 of 822 "files" were wrongly taken for `dovecot` data. `files` therefore needs a default list of common types instead of `everything` |
| Lost partition table | `testdisk /list` prints nothing. The search finds the partitions, but writes them only to `testdisk.log` in its working directory, with labels and file names. The helper reads the rows and deletes the log |

Not measured: disks above 1 TB, physical disks, and a disk that disappears during the copy.

## 8. Limits

- The system's own disk is in use and needs a rescue system.
- `photorec` finds files by content: names, folders and dates are lost, and fragmented files are often damaged.
- SSDs with TRIM usually return zeros for deleted files. Nothing can be recovered then.
- An encrypted disk can be copied, but `files` finds nothing in the copy.
- Mounting the copy or running `ula-fsck` on it is not part of this helper. It would be a useful next step, on a second copy.

## 9. Tests

- `tests/c/`: the source and the target on the same disk through each layer; names; the fixed list of types; `status` with damaged map files.
- `tests/milestone1_helpers_test.sh`: image files in a test directory without root; a full target; a stopped and continued copy.
- VM: a `dm-error` device with bad areas, `dm-delay` for a run of more than 14 minutes, a restart of the broker during a copy, `UID ula` denied access to the result.
