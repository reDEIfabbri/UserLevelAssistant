# Rescue image

The rescue image starts a computer from a USB stick, with ULA ready to use. It is for a computer that no longer starts, or whose disk must not be in use while it is checked or copied.

No image is published yet. You build it yourself.

!!! warning
    Writing the image to a USB stick deletes everything on the stick.

## Build the image

You need Debian 13 on `amd64` (a [test VM](test-vm.md) will do), about 6 GB of free disk space and the internet:

```bash
sudo apt install live-build make gcc golang-go
git clone https://github.com/reDEIfabbri/UserLevelAssistant.git
cd UserLevelAssistant
make iso-debian
```

The result is `build/iso/ula-rescue_<version>_amd64.iso`, about 1 GB. The folders `build/iso/build-*` are no longer needed; delete them as root.

Write the file to a USB stick with a tool such as GNOME Disks, balenaEtcher or Rufus (choose *DD mode*). Copying the file onto the stick does not work, and neither does starting the file from a folder on another disk.

## Start it

Start the computer from the stick: usually with F12, F10, F8 or Esc right after switching it on. It works with BIOS, UEFI and Secure Boot, and needs at least 1 GB of memory. The boot menu also has a memory test under *Utilities*.

You are logged in as `rescue`, without a password. Then:

```bash
sudo loadkeys hu      # keyboard layout: hu, de, fr, ...
nmtui                 # Wi-Fi; a cable works by itself
sudo ula doctor       # is ULA itself all right?
```

Choose an AI model. Until then, ULA only uses its built-in demo:

```bash
ula secret set openrouter_api_key
ula pref set backend openrouter     # or openai, gemini
```

Now ask, and decide about each request as usual ([Approvals and rollback](../guide/approvals-and-rollback.md)):

```bash
ula ask "Why does the disk in this computer not boot?"
ula status
ula approve TASK-ID
```

## What it does with your disks

**Nothing, until you decide.** Starting the image mounts no disk, uses no swap space on a disk, and starts no RAID array and no LVM volume. ULA asks before every repair and every copy of a disk.

- To look at files yourself: `sudo mount -o ro /dev/sdX1 /mnt`. After a crash, even this can write to an ext4 or XFS disk. For a disk that is failing, [make a copy first](../guide/approvals-and-rollback.md#rescuing-data-from-a-failing-disk).
- RAID and LVM: `sudo mdadm --assemble --scan` and `sudo vgchange -ay`.

## What to keep in mind

- **Everything is gone after a restart:** keys, tasks, logs and settings exist only in memory. Copy what you need first, for example with `ula export`.
- **Whoever sits at the computer is in control.** There is no password, so do not leave it running unattended. Nothing can be reached from the network: there is no SSH server, and the Web UI answers only on the computer itself.
- **Changes to `/etc` and packages affect only the rescue system,** not the system installed on the disk. ULA cannot repair an installed system's settings or boot loader from here yet.
- There is no graphical desktop or browser for you, only the text console.
