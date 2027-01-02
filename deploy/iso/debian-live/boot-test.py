#!/usr/bin/env python3
"""Boots a rescue image in QEMU and checks it. No root, no network, no real disk.

Usage: boot-test.py IMAGE.iso WORK-DIR [MEMORY-MIB]

For an image with an encrypted profile, set RESCUE_PASSPHRASE. To also load a
profile from a second stick, set RESCUE_IMPORT=FILE.age (same passphrase).

1. The image sets up test disks (image files): a file system with an unwritten
   journal, swap, RAID and LVM. Then the power is cut.
2. It boots again with those disks. ULA must work, and the disks must be
   byte for byte the same afterwards.
3. Control: mounting the file system read-only does change them.

Needs qemu-system-x86_64 and xorriso; /dev/kvm makes it fast.
"""
import hashlib
import os
import re
import socket
import subprocess
import sys
import time

DISKS = [("sys", 1024), ("raid-a", 128), ("raid-b", 128), ("lvm", 128)]
PASSED, FAILED = [], []


def check(name, ok, detail=""):
    (PASSED if ok else FAILED).append(name)
    print(("[PASS] " if ok else "[FAIL] ") + name + ("" if ok else "\n" + detail), flush=True)


class VM:
    def __init__(self, work, iso, memory, kernel, initrd, append, passphrases=(), stick2=None):
        sock = os.path.join(work, "serial.sock")
        if os.path.exists(sock):
            os.unlink(sock)
        cmd = ["qemu-system-x86_64", "-m", str(memory), "-smp", "2", "-display", "none", "-nic", "none",
               "-kernel", kernel, "-initrd", initrd, "-append", append,
               "-serial", f"unix:{sock},server=on,wait=off", "-no-reboot",
               # Like a USB stick: it shows up later than the built-in disks.
               "-device", "qemu-xhci", "-drive", f"if=none,id=stick,format=raw,readonly=on,file={iso}",
               "-device", "usb-storage,drive=stick,removable=on"]
        if os.access("/dev/kvm", os.W_OK):
            cmd += ["-accel", "kvm", "-cpu", "host"]
        if stick2:
            cmd += ["-drive", f"if=none,id=stick2,format=raw,readonly=on,file={stick2}",
                    "-device", "usb-storage,drive=stick2,removable=on"]
        for name, _ in DISKS:
            cmd += ["-drive", f"if=virtio,format=raw,file={os.path.join(work, name + '.img')}"]
        self.log = open(os.path.join(work, "console.log"), "ab")
        self.proc = subprocess.Popen(cmd)
        self.buf = b""
        self.sock = socket.socket(socket.AF_UNIX)
        for _ in range(50):
            try:
                self.sock.connect(sock)
                break
            except OSError:
                time.sleep(0.2)
        self.sock.settimeout(1)
        self.profile = ""
        while True:
            _, m = self.expect(rb"rescue@[\w-]+:~\$ |Load it\? \[Y/n\] |Enter passphrase: ", 600)
            if m.group(0).startswith(b"rescue@"):
                break
            if m.group(0).startswith(b"Load"):
                self.sock.sendall(b"y\n" if passphrases else b"n\n")
            else:
                self.sock.sendall(passphrases.pop(0).encode() + b"\n")
                _, m = self.expect(rb"(The profile is loaded[^\r\n]*|age: error[^\r\n]*)[\r\n]", 120)
                self.profile += m.group(1).decode() + "\n"
        self.run("bind 'set enable-bracketed-paste off'; export TERM=dumb PAGER=cat; PS1=; stty -echo cols 250")

    def expect(self, pattern, timeout):
        end = time.time() + timeout
        while True:
            m = re.search(pattern, self.buf)
            if m:
                before, self.buf = self.buf[:m.start()], self.buf[m.end():]
                return before, m
            if time.time() > end or self.proc.poll() is not None:
                raise SystemExit("ERROR: no answer from the VM. Last output:\n" + self.buf[-3000:].decode("utf-8", "replace"))
            try:
                data = self.sock.recv(65536)
            except TimeoutError:
                continue
            self.log.write(data)
            self.log.flush()
            self.buf += data

    def run(self, command, timeout=180):
        """Returns (exit status, output)."""
        self.sock.sendall(command.encode() + b'; echo "@@RC""=$?@@"\n')
        out, m = self.expect(rb"@@RC=(\d+)@@\r?\n", timeout)
        text = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", out.decode("utf-8", "replace"))
        return int(m.group(1)), text.replace("\r", "").strip()

    def load(self, path, passphrase, answer):
        """Loads a profile from a file. Returns (exit status, output)."""
        self.sock.sendall(f'sudo ula-rescue-profile import {path}; echo "@@RC""=$?@@"\n'.encode())
        out, _ = self.expect(rb"Enter passphrase: ", 60)
        self.sock.sendall(passphrase.encode() + b"\n")
        more, m = self.expect(rb"Load it\? \[y/N\] |@@RC=(\d+)@@\r?\n", 120)
        out += more
        if m.group(1) is None:
            self.sock.sendall(answer + b"\n")
            more, m = self.expect(rb"@@RC=(\d+)@@\r?\n", 180)
            out += more
        return int(m.group(1)), out.decode("utf-8", "replace").replace("\r", "").strip()

    def cut_power(self):
        self.proc.kill()
        self.proc.wait()

    def power_off(self):
        self.sock.sendall(b"sudo poweroff\n")
        for _ in range(60):
            # It asks to remove the stick and waits for Enter.
            try:
                self.sock.sendall(b"\n")
                self.log.write(self.sock.recv(65536))
            except OSError:
                pass
            if self.proc.poll() is not None:
                return
            time.sleep(2)
        self.cut_power()
        raise SystemExit("ERROR: the VM did not switch off")


def digests(work):
    result = {}
    for name, _ in DISKS:
        with open(os.path.join(work, name + ".img"), "rb") as f:
            result[name] = hashlib.file_digest(f, "sha256").hexdigest()
    return result


SETUP = r"""set -e
printf 'label: gpt\nsize=600M,type=4f68bce3-e8cd-4db1-96e7-fbcaf984b709\ntype=swap\n' | sfdisk -q /dev/vda
udevadm settle
mkfs.ext4 -q /dev/vda1; mkswap /dev/vda2 >/dev/null
mdadm --create /dev/md0 --run --level=1 --metadata=1.2 --raid-devices=2 /dev/vdb /dev/vdc
mdadm --wait /dev/md0 || true
mkfs.ext4 -q /dev/md0
pvcreate -q /dev/vdd; vgcreate -q testvg /dev/vdd; lvcreate -q -an -Zn -L 64M -n data testvg
mount /dev/vda1 /mnt
echo hello > /mnt/file; sync -f /mnt
echo more > /mnt/other; sync /mnt/other
"""

# What must hold in the running image: name, command, pattern for the output.
CHECKS = [
    ("no unit failed", "systemctl --failed --no-legend", r"\A\Z"),
    ("no disk is mounted", "findmnt -rno SOURCE | grep -E '^/dev/(vd|md|mapper|dm)'", r"\A\Z"),
    ("swap on the disk is not used", "cat /proc/swaps | tail -n +2", r"\A\Z"),
    ("no RAID array was started", "grep ^md /proc/mdstat", r"\A\Z"),
    ("no LVM volume was activated", "sudo dmsetup ls", r"\ANo devices found\Z"),
    ("the disks can be seen", "lsblk -rno NAME,FSTYPE /dev/vda /dev/vdb /dev/vdd",
     r"(?s)vda1 ext4.*vda2 swap.*vdb linux_raid_member.*vdd LVM2_member"),
    ("nothing listens on the network", "sudo ss -Hltnu | awk '{print $5}' | grep -vE '^(127\\.|\\[::1\\]|\\[::ffff:127\\.)'", r"\A\Z"),
    ("the worker cannot become the operator",
     "sudo setsid -w runuser -u ula -- sh -c 'echo live | su rescue -c id; sudo -n id' </dev/null 2>&1 | grep -c uid=", r"\A0\Z"),
    ("the keyboard layout can be changed", "sudo loadkeys hu </dev/tty1 >/dev/null 2>&1; sudo loadkeys --parse hu && echo ok", r"ok\Z"),
    ("no background job is waiting", "systemctl list-timers --no-legend | grep -cE 'apt|scrub|mdcheck|fstrim|lynis'", r"\A0\Z"),
    ("no password works", "sudo awk -F: '$2 !~ /^[!*]/ {print $1}' /etc/shadow", r"\A\Z"),
]


def main():
    if len(sys.argv) not in (3, 4):
        raise SystemExit(__doc__)
    iso, work = os.path.realpath(sys.argv[1]), os.path.realpath(sys.argv[2])
    memory = int(sys.argv[3]) if len(sys.argv) == 4 else 2048
    os.makedirs(work, exist_ok=True)
    for name, size in DISKS:
        with open(os.path.join(work, name + ".img"), "wb") as f:
            f.truncate(size * 1024 * 1024)
    for f in ("vmlinuz", "initrd.img", "grub.cfg"):
        path = os.path.join(work, f)
        if os.path.exists(path):
            os.chmod(path, 0o600)
            os.unlink(path)
    def extract(source, target):
        subprocess.run(["xorriso", "-osirrox", "on", "-indev", iso, "-extract", source, os.path.join(work, target)],
                       check=True, stderr=subprocess.DEVNULL)

    extract("/boot/grub/grub.cfg", "grub.cfg")
    with open(work + "/grub.cfg") as f:
        # The first entry of the boot menu.
        kernel, options = re.search(r"^\s*linux\s+(\S+)\s+(boot=live.*)$", f.read(), re.M).groups()
    extract(kernel, "vmlinuz")
    extract(kernel.replace("vmlinuz", "initrd.img"), "initrd.img")
    append = options.replace("quiet", "").replace("findiso=${iso_path}", "") + " console=ttyS0"

    def boot(*passphrases, stick2=None):
        return VM(work, iso, memory, work + "/vmlinuz", work + "/initrd.img", append, list(passphrases), stick2)

    vm = boot()
    machine = vm.run("cat /etc/machine-id")[1]
    vm.run("cat > /tmp/setup <<'EOF'\n" + SETUP + "EOF\ntrue")
    rc, out = vm.run("sudo bash /tmp/setup 2>&1")
    if rc != 0:
        vm.cut_power()
        raise SystemExit("ERROR: could not set up the test disks:\n" + out)
    vm.cut_power()
    before = digests(work)

    secret = os.environ.get("RESCUE_PASSPHRASE")
    vm = boot("wrong", secret) if secret else boot()
    if secret:
        check("the profile needs the right passphrase", re.fullmatch(r"age: error.*\nThe profile is loaded\.\n", vm.profile) is not None, vm.profile)
        check("UID ula cannot read the profile", vm.run("sudo runuser -u ula -- cat /usr/lib/ula-rescue/profile.age")[0] != 0)
        rc, out = vm.run("sudo find /run /tmp -xdev -name 'ula-rescue-profile.*' ! -name '*.loaded' 2>/dev/null")
        check("no copy of the profile is left", out == "", out)
    rc, out = vm.run("for i in $(seq 60); do systemctl is-system-running | grep -qE 'running|degraded' && break; sleep 1; done; "
                     "systemctl is-active ulad ula-worker ula-tierc-broker")
    check("ULA is running", out.split() == ["active"] * 3, out)
    for name, command, pattern in CHECKS:
        rc, out = vm.run(command)
        check(name, re.search(pattern, out) is not None, out)
    check("each boot has its own machine ID", vm.run("cat /etc/machine-id")[1] != machine)
    rc, out = vm.run("sudo ula doctor 2>&1")
    check("ula doctor finds no failure", rc == 0 and "ula" in out, out)
    if secret:
        vm.run("ula pref set backend demo")  # there is no network for the one in the profile
    rc, out = vm.run("id=$(ula ask 'check the disks' | sed -n 's/^TASK_ID=\\([^ ]*\\).*/\\1/p'); for i in $(seq 60); do "
                     "ula status $id | grep -qE 'state=(done|failed|denied|awaiting)' && break; sleep 2; done; ula status $id", 300)
    check("a task runs without a network", "state=done" in out, out)
    rc, out = vm.run("free -m | awk '/Mem/ {print $7}'")
    print(f"       {out} MiB of {memory} MiB memory still available")
    vm.power_off()
    after = digests(work)
    check("the disks are unchanged", before == after, f"{before}\n{after}")

    vm = boot()
    vm.run("sudo mount -o ro /dev/vda1 /mnt && sudo umount /mnt")
    vm.power_off()
    check("control: a read-only mount changes the disk", digests(work)["sys"] != after["sys"])

    if secret and os.environ.get("RESCUE_IMPORT"):
        stick = os.path.join(work, "stick2.iso")
        if os.path.exists(stick):
            os.unlink(stick)
        subprocess.run(["xorriso", "-as", "mkisofs", "-quiet", "-R", "-V", "STICK2", "-o", stick, "-graft-points",
                        "p.age=" + os.environ["RESCUE_IMPORT"]], check=True, stderr=subprocess.DEVNULL)
        vm = boot(stick2=stick)
        names = "ula secret list; sudo ls /etc/NetworkManager/system-connections"
        vm.run("sudo mount -o ro LABEL=STICK2 /mnt; sudo cp /mnt/p.age /tmp/bad.age; echo x | sudo tee -a /tmp/bad.age")
        empty = vm.run(names)[1]
        for name, args in (("a wrong passphrase", ("/mnt/p.age", "wrong", b"y")), ("a changed file", ("/tmp/bad.age", secret, b"y")),
                           ("the answer no", ("/mnt/p.age", secret, b""))):
            rc, out = vm.load(*args)
            check(f"{name} loads nothing", rc == 1 and vm.run(names)[1] == empty, out)
        rc, out = vm.load("/mnt/p.age", secret, b"y")
        check("a profile from another stick is loaded", rc == 0 and out.endswith("The profile is loaded."), out)
        print(out + "\n" + vm.run(names + "; ula status; nmcli -t -f NAME,TYPE connection show; sudo ls -l /etc/NetworkManager/certs")[1])
        rc, out = vm.run("sudo find /run /tmp -xdev -name 'ula-rescue-profile.*' ! -name '*.loaded' 2>/dev/null")
        check("no copy of that profile is left", out == "", out)
        rc, out = vm.run("sudo ula doctor 2>&1")
        check("ula doctor finds no failure with the profile", rc == 0, out)
        vm.power_off()

    print(f"=== Rescue Image Summary: PASS={len(PASSED)} FAIL={len(FAILED)} ===")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
