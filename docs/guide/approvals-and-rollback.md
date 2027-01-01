# Approvals and rollback

## What needs approval

Actions that run as root, such as writing to `/etc` or installing packages, wait for you. Which ones is set by the `approval_policy` preference:

| Policy | Waits for approval |
| :--- | :--- |
| `tier_c_all` (default) | Every root action |
| `tier_c_pkg` | Installing packages and firmware, loading kernel modules, repairing file systems |
| `auto` | The same: these are always asked |

Change it with:

```bash
ula pref set approval_policy tier_c_pkg
```

Use `auto` only on disposable machines. The initial value comes from `/etc/ula/config.toml`; once set with `ula pref set`, the preference wins.

Actions that do not need root, such as reading logs, inspecting hardware, or restarting an allowed service, do not wait. The one exception is optional: with `ask_unlisted = true`, [downloads from hosts you have not listed](downloads.md#choosing-how-open-to-be) wait under every policy. See [What the assistant may change](allowing-system-changes.md).

## Approving or denying

A task waiting for you is in state `awaiting_approval`:

```bash
ula status | grep awaiting_approval
ula logs TASK-ID                # see the pending action
ula approve TASK-ID             # allow it
ula approve --deny TASK-ID      # refuse it and end the task
ula approve --deny --reason "only 50 MB of my quota left" TASK-ID
```

With a reason, the task goes on: the assistant gets your text, may not ask for the same thing again, and makes another plan. Do not put passwords in it.

`ula status TASK-ID` prints the pending action under `awaiting approval for:`, and says when the action is one that is always asked (local packages, firmware, kernel modules) or one the assistant asked you about itself. In the dashboard, waiting tasks appear in the approval inbox on **Overview** and on the **Tasks** page, with buttons to approve or deny.

## Installing packages

If a tool or package is missing, the assistant first checks whether your distribution's package sources have it. This changes nothing.

- **Not available**, not from a signed source, or not enough disk space: you are not asked, and the assistant makes another plan. It may not get the program from elsewhere.
- **Available**: you are always asked, under every `approval_policy`. You may know about a disk quota or a rule the assistant cannot see. The request shows the result of ULA's own check:

```text
ula-pkg-install install -- xfsprogs

PKG_CHECK manager=apt package=xfsprogs version=6.13.0-2 installed=no
PKG_PLAN new=2 upgraded=0 removed=0 download=1.2MiB disk=4.3MiB free=12000MiB signed=yes index_age_days=1
PKG_ALL libinih1=59-1 xfsprogs=6.13.0-2
```

`disk` is an upper limit; for upgrades, the space of the old version is not subtracted.

On Arch Linux, a new package can break programs when the rest of the system is older. So while upgrades are pending, the assistant gets `PKG_BLOCKED` and installs nothing. It cannot upgrade the system itself: run `sudo pacman -Syu`, then let it try again. Packages you hold back with `IgnorePkg` do not count.

## Repairing file systems

The assistant can check an unmounted ext, XFS, FAT or Btrfs file system without asking: that changes nothing. A repair (ext, XFS and FAT) always asks. The request names the file system by its UUID and says whether the repair can be undone:

```text
ula-fsck repair --uuid 7e8ae8c5-1e47-41bb-9d37-5baf2e5cd62d /dev/sdb1

REPAIR_PLAN dev=/dev/sdb1 type=ext uuid=7e8ae8c5-... size_mib=953 disk_health=PASSED tool=/usr/sbin/e2fsck
UNDO file with every overwritten block in /var/lib/ula-fsck (free_mib=16201)
```

**Copy important data off the disk before you approve.** A repair can remove damaged files, and an undo is not a backup.

- ext: everything the repair overwrites is saved in `/var/lib/ula-fsck`. The result shows the `e2undo` command that puts it back.
- XFS and FAT: a full copy is saved if the file system is at most 2 GiB. Above that there is no undo, and the request says so.
- A disk that reports it is failing is not repaired. The running system's own disk needs a rescue system, such as the [rescue image](../getting-started/rescue-image.md).
- A repair is not stopped half way. If it takes longer than 14 minutes, it goes on in the background. Do not restart ULA or the computer until `ula-fsck check` no longer reports `FSCK_BUSY`.

If the start of an ext file system is destroyed, the assistant can use one of its backup copies. The request then has a `WARN` line. Approve it only if you know that the disk really had an ext file system: such a copy can be left over from an earlier format.

The next repair deletes saved files that are more than 30 days old; the request then has a `CLEANUP` line. To keep one longer, copy it elsewhere. You can delete them yourself, as root, at any time.

## Rescuing data from a failing disk

The assistant can copy a disk that is failing, was formatted by mistake or lost its partition table, and then look for files in the copy. It needs `ddrescue` and `testdisk`; if they are missing, it asks to install them first.

**Mount a large enough disk first.** The copy needs as much free space as the whole broken disk, on a different disk with a Linux file system such as ext4:

```bash
sudo mkdir -p /var/lib/ula-recover
sudo mount /dev/sdX1 /var/lib/ula-recover
```

Copying always asks:

```text
ula-recover image /dev/sdb old-laptop

RECOVER_PLAN op=image dev=/dev/sdb model=WDC_WD5000 size_mib=476940 disk_health=FAILED name=old-laptop
TARGET /var/lib/ula-recover/old-laptop free_mib=1800321 (a file system mounted there)
NOTE the disk is only read, never written. The copy holds everything on it, also private files; only root can open it
WARN the disk reports that it is failing, and every read can make it worse. For data that cannot be replaced, a data recovery company may be the better choice
```

- **Check `dev`, `model` and `size_mib`** before you approve.
- A copy can take many hours and goes on in the background. If it is stopped, or the computer restarts, the same request continues it.
- Areas that cannot be read are skipped. `retry` tries them once more. That strains the disk, so it asks again.
- Searching the copy for files (`ula-recover files`) asks too. The original disk is not needed for it.
- **The assistant sees only numbers,** such as how many pictures were found. Look at the files yourself, as root, in `/var/lib/ula-recover/<name>/files-<time>/`. Names, folders and dates are lost, and some files may be damaged.
- ULA never deletes the copies, not even when you uninstall it with `--purge`. They hold everything from that disk: delete them when you no longer need them.

The running system's own disk needs a rescue system, such as the [rescue image](../getting-started/rescue-image.md). SSDs usually return nothing for files that were deleted.

## Loading and unloading drivers

Kernel modules (drivers) run with full control over the computer, so loading, unloading and reloading one always asks. The request shows everything that goes and comes, and which connections drop:

```text
ula-kmod reload iwlwifi power_save=0

KMOD_PLAN action=reload module=iwlwifi loaded=yes params="power_save=0"
UNLOAD iwlmvm iwlwifi
LOAD iwlwifi
LOAD AGAIN iwlmvm
FILE /lib/modules/6.12.122+deb13-amd64/kernel/drivers/net/wireless/intel/iwlwifi/iwlwifi.ko.xz
WARN iwlmvm drives the network interface wlan0 (up): its connections drop
UNTIL the next boot; nothing is written to the disk
```

- **If you are connected over that interface, or ULA uses a cloud model over it, the connection is gone for a moment,** and for good if the driver does not come back.
- Only modules installed for the running kernel can be loaded. `NOTE ... not part of the distribution's kernel package` means a third-party driver.
- Drivers of disks, keyboards, mice and the power button are never unloaded, and a module you turned off with an `install` line in `/etc/modprobe.d` is not loaded.
- If the kernel refuses the new parameters, the driver is loaded again without them.

## Looking into images and USB sticks

The assistant can open an ISO or disk image it downloaded, or a USB stick or SD card, to read drivers or firmware from it. The request shows what it is:

```text
ula-mount-ctl mount /dev/sdb1 stick

MOUNT_PLAN src=/dev/sdb1 target=/run/ula/mounts/stick type=vfat label="DRIVERS" size_kib=61440 flags=ro,nosuid,nodev,noexec
```

- **If you approve, the assistant can read the files on it,** and a cloud model may see what it reads. Do not approve a stick with private files.
- Nothing on the disk is changed: it is always read-only, and programs on it cannot be started from there.
- Only removable disks are accepted, never the computer's own disks, and none that is mounted already. Unmount a stick your desktop opened by itself first.
- It stays mounted until the assistant unmounts it (which does not ask) or the computer restarts. To do it yourself: `sudo umount /run/ula/mounts/stick`.
- With `tier_c_pkg` or `auto`, mounting does not ask.

## Changes to /etc

When the assistant wants to change a file in `/etc` (a Wi-Fi profile, a module option, a sysctl, a package mirror), ULA first previews the change itself, without writing anything, and puts the result under the command in the approval request:

```text
ula-etc-patch --target /etc/NetworkManager/system-connections/Home.nmconnection --template ... --sha256 7481…

ETC_DIFF target=/etc/NetworkManager/system-connections/Home.nmconnection status=changed mode_before=0644 mode_after=0600 added=2 removed=1 secrets=[wifi_psk] sha256=7481…
--- /etc/NetworkManager/system-connections/Home.nmconnection
+++ /etc/NetworkManager/system-connections/Home.nmconnection (after patch)
@@ -8,3 +8,4 @@
 [wifi-security]
 key-mgmt=wpa-psk
-psk=<value hidden>
+psk={{ULA_SECRET:wifi_psk}}
```

- Lines starting with `-` are removed, lines starting with `+` are added; `status=new` means the file does not exist yet.
- Values of password and key settings are shown as `<value hidden>`, and passwords inside URLs as `<credentials hidden>`, both in the current file and in the new one. Secrets from the vault stay as `{{ULA_SECRET:<name>}}`; they are filled in only when the file is written.
- `mode_before`/`mode_after` show a permission change (Wi-Fi profiles are always written `0600`).
- The request pins the SHA-256 of the template ULA previewed. If the template changes before the write, ULA refuses it, so what you approved is what gets written.

If the preview fails (a target that is not allowed, a line a validator rejects, a secret without a binding), the change is refused without asking you, exactly as the write would have been.

### Boot settings

A change to `/etc/default/grub` takes effect only after GRUB's configuration is regenerated, so it comes as two requests: the file change (with its preview), then `ula-etc-patch --grub-rebuild`. Before regenerating, ULA checks the current `/etc/default/grub` again, because GRUB runs it as a script as root; a file with content ULA does not accept is refused, and you rebuild by hand (`update-grub` or `grub-mkconfig -o /boot/grub/grub.cfg`). The previous configuration is kept as `grub.cfg.ula-prev` next to `grub.cfg`.

## Packages the assistant built

Sometimes the fix is a package that is not in your distribution's repositories: an AUR package, or a DKMS driver built from source. The assistant builds it as the unprivileged user `ula`, installs any dependencies from the repositories (a normal package approval), then asks to install the archive it built with `ula-pkg-local`.

For the AUR, ULA must be allowed to download the files first; see [AUR packages](downloads.md#aur-packages).

This always waits for you, even with `approval_policy = auto`. The package's install scripts run as root, so no automatic check can make an arbitrary package safe. Before asking, ULA inspects the archive itself, and the request shows:

- the package name, version and dependencies
- a count of its files, including any in `/etc`, systemd units, kernel modules and udev rules
- the full text of every install script (`postinst`, `.INSTALL`, ...), each line starting with `| `

The request also has a `PROVENANCE` line: the URL if `ula-fetch` downloaded this exact file, otherwise a warning that the AI built or copied it. Read the scripts before you approve. The request also pins the archive's SHA-256, so a different file cannot be installed in its place. ULA refuses on its own any package that contains a setuid program or files in sensitive places (sudoers, polkit, PAM, `/etc/shadow`, ULA's own files). Install scripts run without network access.

## Firmware

When a device needs firmware your distribution does not ship (`dmesg` shows `Direct firmware load for <name> failed`), the assistant can download it with `ula-fetch` and ask to install it with `ula-fw-install`. This always waits for you, even with `approval_policy = auto`: firmware runs on the device, and most devices can access memory directly. The request shows:

- `PROVENANCE`: where the file was downloaded from, or a warning that the AI did not download it with `ula-fetch`
- its SHA-256, size and type
- where it goes (always `/lib/firmware/updates/<name>`) and which distribution file, if any, it overrides

Only approve firmware from a source you trust, such as the `linux-firmware` repository or the device vendor. ULA never overwrites the distribution's firmware files and never installs CPU microcode, AMD security-processor firmware or `regulatory.db`; those come from packages.

## Rolling back

Before a task's first change to `/etc`, ULA takes a snapshot. To undo all of that task's `/etc` changes:

```bash
ula rollback TASK-ID
```

The task's state becomes `rolled_back`. Firmware files the task installed are removed (and the initramfs rebuilt if the install rebuilt it). If `/etc/default/grub` is restored, GRUB's configuration is regenerated from it; if that is not possible, the rollback summary says so and you rebuild by hand. Installed packages are **not** removed by a rollback.

## Support bundles

To share what a task did, for example in a bug report, export a bundle. It contains the session log, the audit trail and a replay script, all with secrets replaced by handles:

```bash
ula export TASK-ID --out TASK-ID-bundle.tar.gz
```

`ula` writes the file as you, with mode 0600, and never overwrites an existing file. Without `--out` the file is `./TASK-ID-bundle.tar.gz`; `--out -` writes the archive to standard output.

## Replaying a task on another machine

The bundle's `reproduce.sh` repeats the task's successful changes without the AI. Steps that failed or were refused are left out, and so are previews such as `ula-etc-patch --diff`. ULA must be installed on the target machine, because the script calls the same helpers.

Preview the steps first. Nothing is changed:

```bash
tar xzf TASK-ID-bundle.tar.gz
DRY_RUN=1 sh TASK-ID/reproduce.sh
```

Then run it as root:

```bash
sudo sh TASK-ID/reproduce.sh
```

What the script needs from you:

- **Secrets.** The header lists the secrets the `/etc` templates use. Add each one on the target machine with `ula secret set`, and bind it with `ula secret bind`, before replaying. The script never contains their values.
- **Input files.** `/etc` templates are in the bundle under `patches/`. Local packages and firmware files are not: put them in an `inputs/` directory next to `reproduce.sh`, or set `ULA_INPUTS` to the directory that holds them. Every input is checked against the SHA-256 that was approved on the original machine. If a file is missing or different, the script prints `MISSING_INPUT` with the expected hash and where the file came from, then stops (exit 3).
- **Skipping steps.** To continue past missing inputs, run with `ON_MISSING=skip`. Those steps are skipped and reported.

Keys made by `ula-cert-op` are generated again on the new machine, not copied, and a key that already exists there is kept. A rotation is never replayed.
