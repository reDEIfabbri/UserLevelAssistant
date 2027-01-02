# Rescue image

The rescue image starts a computer from a USB stick, with ULA ready to use. It is for a computer that no longer starts, or whose disk must not be in use while it is checked or copied.

No image is published yet. You build it yourself. To try it safely before you need it, follow [Test the rescue image](rescue-image-test.md).

!!! warning
    Writing the image to a USB stick deletes everything on the stick.

## Build the image

You need Debian 13 on `amd64` (a [test VM](test-vm.md) will do), about 6 GB of free disk space and the internet:

```bash
sudo apt install live-build age make gcc golang-go
git clone https://github.com/reDEIfabbri/UserLevelAssistant.git
cd UserLevelAssistant
make iso-debian
```

The result is `build/iso/ula-rescue_<version>_amd64.iso`, about 1 GB. The folders `build/iso/build-*` are no longer needed; delete them as root.

Write the file to a USB stick with a tool such as GNOME Disks, balenaEtcher or Rufus (choose *DD mode*). Copying the file onto the stick does not work, and neither does starting the file from a folder on another disk.

## Prepare it for your own place

For an office, a home lab or a server room, you can give the image your logins and settings, a **profile**. Then nobody has to type them at the broken computer.

### Save the settings of a computer that works

On a computer with ULA and the package `age`:

```bash
sudo ula-rescue-profile export office.age
```

It offers your secrets, networks (from NetworkManager) and certificate authorities in a numbered list. Only the names are shown:

```text
Secrets (only the names are shown)
   1  openrouter_api_key   (key of the AI model in use)
   2  office_wifi_psk
Networks
   3  Office   (Wi-Fi)
Which ones? Numbers such as 1 4-5, "all" or "none" [1]:
```

The keyboard layout, the time zone, the AI model and ULA's configuration are always saved. Then you choose a passphrase. If you leave it empty, `age` makes up a good one and shows it: write it down.

There are two ways to use the file:

- **Keep it on a second USB stick.** In the rescue system, mount that stick and load the file:

  ```bash
  lsblk                               # find the stick, for example /dev/sdb1
  sudo mount -o ro /dev/sdb1 /mnt
  sudo ula-rescue-profile import /mnt/office.age
  ```

- **Build it into the image:** `make iso-debian PROFILE=office.age`

A cable that is plugged in switches to the connection from the profile. If that does not work, it goes back to automatic settings.

Details are in **ula-rescue-profile**(8).

### Write a profile yourself

Make a folder with any of these:

| File | Content |
| :--- | :--- |
| `settings` | Lines such as `KEYBOARD=hu`, see below |
| `secrets` | Lines `NAME=VALUE` for ULA's [secret vault](../guide/secrets.md), for example `openrouter_api_key=...` |
| `config.toml` | ULA's configuration (**ula-config**(5)), for example another approval policy |
| `network/*.nmconnection` | NetworkManager connections: Wi-Fi (also company logins), fixed addresses, WireGuard |
| `network/certs/*` | Certificates and keys for these connections. They end up in `/etc/NetworkManager/certs/` |
| `ca/*.crt` | Certificates of your own certificate authority |

`settings` knows `KEYBOARD`, `TIMEZONE`, `HOSTNAME`, and for the AI model `BACKEND`, `LLM_URL` and `LLM_MODEL`:

```text
KEYBOARD=hu
TIMEZONE=Europe/Budapest
HOSTNAME=office-rescue
BACKEND=openrouter
```

For a model server of your own, use `BACKEND=local_lan` and `LLM_URL=http://192.168.1.20:11434/v1`.

On a computer with NetworkManager, you can copy a connection that works from `/etc/NetworkManager/system-connections/`. Remove the lines `interface-name=` and `mac-address=`, because the other computer has different ones.

Then build:

```bash
make iso-debian PROFILE=~/office-profile
```

You are asked for a passphrase. An image with a profile asks for it on its first console and then loads the profile. Without it, the image works as if it had no profile. `sudo ula-rescue-profile unlock` asks again.

!!! warning
    - **The passphrase protects your logins if the stick is lost or copied,** so make it long. Nothing limits how often someone can guess.
    - Use an API key only for these sticks, with a spending limit, so that you can cancel it.
    - Delete the profile folder, or keep it as safe as a password.
    - Never publish an image with a profile. Its name ends in `_private.iso`.

`make iso-debian PROFILE=... UNENCRYPTED=1` leaves out the encryption, for a server room where nobody can type. **Everyone who gets hold of the image or the stick can read the logins in it.** Delete `build/iso/build-*` afterwards: it also holds a copy.

Loading an encrypted profile needs about 300 MB of free memory.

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

### Use the dashboard

If you prefer the dashboard to commands, open it on the screen of the computer:

```bash
ula-rescue-dashboard        # or with your keyboard layout: ula-rescue-dashboard hu
```

It fills the screen and is already logged in. **Ctrl+Q** closes it, and **Ctrl+Alt+F2** switches to another console while it stays open. There is no desktop around it, and the browser can show nothing but the dashboard.

It needs about 700 MB of free memory, so a computer with 2 GB or more, and a graphics card that Linux knows. Without these it says so, and the text console still does everything.

## What it does with your disks

**Nothing, until you decide.** Starting the image mounts no disk, uses no swap space on a disk, and starts no RAID array and no LVM volume. ULA asks before every repair and every copy of a disk.

- To look at files yourself: `sudo mount -o ro /dev/sdX1 /mnt`. After a crash, even this can write to an ext4 or XFS disk. For a disk that is failing, [make a copy first](../guide/approvals-and-rollback.md#rescuing-data-from-a-failing-disk).
- RAID and LVM: `sudo mdadm --assemble --scan` and `sudo vgchange -ay`.

## What to keep in mind

- **Everything is gone after a restart:** keys, tasks, logs and settings exist only in memory. Copy what you need first, for example with `ula export`.
- **Whoever sits at the computer is in control.** There is no password, so do not leave it running unattended. Nothing can be reached from the network: there is no SSH server, and the Web UI answers only on the computer itself.
- **Changes to `/etc` and packages affect only the rescue system,** not the system installed on the disk. ULA cannot repair an installed system's settings or boot loader from here yet.
- There is no graphical desktop. The only graphical program is [the dashboard](#use-the-dashboard).
