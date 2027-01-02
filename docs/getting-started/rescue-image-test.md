# Test the rescue image

This walkthrough tests the [rescue image](rescue-image.md) in two parts: first in a virtual machine, where nothing can break, then on a real computer. Part 1 takes about 20 minutes, part 2 about 30.

You need the image file. Here it is called `ula-rescue.iso`; yours has a longer name.

## Part 1: in a virtual machine

You need a Linux computer with QEMU and about 3 GB of free memory. On Arch Linux, install `qemu-desktop`; on Debian and Ubuntu, install `qemu-system-x86` and `qemu-system-gui`.

### 1. Make a damaged practice disk

The virtual computer gets a small disk with a broken file system, so that ULA has something to repair. It is only a file, `practice.img`. Put it in the same folder as the image:

```bash
truncate -s 1G practice.img
mkfs.ext4 -q -F -L PRACTICE practice.img
echo "my important file" > note.txt
debugfs -w -R "write note.txt note.txt" practice.img
debugfs -w -R "clri lost+found" practice.img        # this is the damage
```

### 2. Start it

```bash
qemu-system-x86_64 -accel kvm -cpu host -smp 2 -m 2048 \
  -drive file=ula-rescue.iso,format=raw,if=none,id=stick,readonly=on \
  -device qemu-xhci -device usb-storage,drive=stick,removable=on,bootindex=1 \
  -drive file=practice.img,format=raw,if=virtio
```

A window opens. Press **Enter** in the boot menu and wait about a minute. If the window holds your mouse, **Ctrl+Alt+G** releases it.

**You should see** a page of hints and then `rescue@ula-rescue:~$`, without having to log in.

### 3. Check ULA

```bash
sudo loadkeys hu      # only if your keyboard is not a US one: hu, de, fr, ...
sudo ula doctor
```

**You should see** `0 failed` in the last line.

### 4. Check that the disk is left alone

```bash
lsblk -f
cat /proc/swaps
```

**You should see** the disk `vda` with the label `PRACTICE` and nothing under `MOUNTPOINTS` for it. The second command shows only its heading line.

### 5. Open the dashboard

```bash
ula-rescue-dashboard        # or: ula-rescue-dashboard hu
```

**You should see** the dashboard on the whole screen, already logged in. Type something into the goal field to check your keyboard. Then press **Ctrl+Q**: you are back at the text console.

### 6. Let the AI repair the disk

This step needs an AI model. Without one, go to step 7.

```bash
ula secret set openrouter_api_key     # paste the key; it is not shown
ula pref set backend openrouter       # or: openai, gemini with their keys
ula ask "The file system on /dev/vda is damaged. Check it and repair it."
ula status
```

ULA checks the disk by itself, because that changes nothing. Before the repair it stops, and `ula status` shows the task as waiting for you, with the plan:

```text
REPAIR_PLAN dev=/dev/vda type=ext uuid=... size_mib=1024 ...
UNDO file with every overwritten block in /var/lib/ula-fsck ...
```

**Check before you approve:** is it `/dev/vda`, and is there an `UNDO` line? Then:

```bash
ula approve TASK-ID
```

If ULA repairs the disk **without asking**, that is a serious fault. Please write down exactly what you did. If the AI gives up or chooses something odd, try another model: free ones are less reliable.

### 7. Or repair it without an AI

These are the same steps that ULA would take:

```bash
sudo /usr/local/libexec/ula/ula-fsck check /dev/vda
```

The output contains `state=errors` and ends with a `NEXT` line. Run the command from that line with `sudo /usr/local/libexec/ula/` in front of it.

### 8. Check the result

```bash
sudo e2fsck -fn /dev/vda
sudo mount -o ro /dev/vda /mnt && cat /mnt/note.txt
sudo umount /mnt
```

**You should see** no more questions or warnings from the first command, and then `my important file`.

Switch off with `sudo poweroff`. To start again with a damaged disk, repeat step 1.

## Part 2: on a real computer

!!! warning
    - Use a computer whose important files have a backup.
    - Writing the image **deletes everything on the USB stick**.
    - **Approve no repair and no copy on this computer.** This part only checks that the image starts and leaves the disks alone.

### 1. Write the stick

Take a stick with at least 2 GB. Use GNOME Disks (*Restore Disk Image*), balenaEtcher or Rufus (*DD mode*). Check the name and size of the stick twice before you confirm.

### 2. Start from it

Plug in the stick and restart the computer. On Windows, choose *Restart*, not *Shut down*: Windows often only hibernates then, and its disk stays in use. As soon as the computer starts again, press F12, F10, F8 or Esc repeatedly and choose the stick.

Leave Secure Boot on: the image should start with it.

### 3. Repeat the checks

Do steps 3, 4 and 5 of part 1. Now `lsblk -f` shows the computer's own disks. **None of them may have a mount point**; only the stick has one. Then check what a virtual machine cannot show:

| Check | How | Should be |
| :--- | :--- | :--- |
| Wi-Fi | `nmtui`, then `ping -c 3 debian.org` | Three answers |
| Graphics | `ula-rescue-dashboard` | A sharp picture that fills the screen |
| Live view | *Live desktop* in the dashboard | A moving picture, not "no signal" |
| Keyboard | Type in the goal field | Your letters, also accented ones |
| Touchpad or mouse | Move and click in the dashboard | Works |
| Disks | `lsblk` | Every built-in disk is listed |
| Memory | `free -m` while the dashboard is open | More than 200 under *available* |

If you have a key for an AI model, ask for something that changes nothing:

```bash
ula ask "Which disks are in this computer, and are they healthy?"
```

### 4. Go back

```bash
sudo poweroff
```

Remove the stick and start the computer normally. **It should start as always**, without a disk check.

## Report a problem

Write down the step, what you saw instead, and the computer's model. These commands collect the details; take a photo if there is no network:

```bash
sudo ula doctor
sudo journalctl -b -p warning --no-pager | tail -n 50
lspci -k | grep -A 3 -iE 'vga|network'
```

Everything in the rescue system is gone after a restart, so collect them first. The output can contain names of your networks and devices; read it before you publish it in an [issue](https://github.com/reDEIfabbri/UserLevelAssistant/issues).

| Problem | Try |
| :--- | :--- |
| The stick is not offered at the start | Another USB port; write the stick again in DD mode |
| The screen stays black | The second entry of the boot menu, *fail-safe mode*. The dashboard may not work then |
| "this graphics card has no driver here" | Start without fail-safe mode, or use the text console |
| "only ... MB of memory are free" | The computer has too little memory for the dashboard; the text console does everything |
| `qemu` says that KVM cannot be used | Turn on virtualization in the computer's firmware settings, or replace `-accel kvm -cpu host` with `-accel tcg`, which is very slow |
