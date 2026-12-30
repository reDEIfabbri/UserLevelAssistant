# A test VM on an Arch Linux host

A copy-pasteable guide for a throwaway **Debian 13 (Trixie)** virtual machine on **Arch Linux** with **Q35 + PCIe, 2 vCPU, 4 GB RAM, 20 GB disk, NAT networking, systemd, SSH, passwordless `sudo`, and snapshots**: the kind of disposable VM to [install ULA](installation.md) in.

Debian 13, not 12: the project needs Go 1.22 (`go.mod`), and Debian 12's `golang` package is Go 1.19.

---

## 1. Host Prerequisites (Arch Linux)

Install the virtualization stack and enable `libvirtd`:

```bash
sudo pacman -S --needed qemu-desktop libvirt virt-manager dnsmasq
sudo systemctl enable --now libvirtd
sudo usermod -aG libvirt $USER
```

*(Log out and back in once so the `libvirt` group takes effect.)*

Start and autostart the default NAT network:

```bash
sudo virsh net-start default
sudo virsh net-autostart default
```

**Verification:** Run `sudo virsh net-list --all` and confirm `default` shows **Active: yes** and **Autostart: yes**.

### Use the system libvirt instance

Without `sudo`, `virsh` and `virt-install` talk to your per-user instance (`virsh uri` prints `qemu:///session`), which has no `default` network and cannot see the VMs below. In **every terminal** you use for this guide, run first:

```bash
export LIBVIRT_DEFAULT_URI=qemu:///system
```

**Verification:** `virsh uri` prints `qemu:///system`, and `virsh net-list` (no `sudo`) lists `default`.

*(To make it permanent, add the `export` line to `~/.bashrc`.)*

---

## 2. Ensure You Have an SSH Key on Your Arch Host

If you already have `~/.ssh/id_ed25519.pub`, skip this step. Otherwise, generate one:

```bash
ssh-keygen -t ed25519 -C "arch-vm-testing"
```

**Verification:** `cat ~/.ssh/id_ed25519.pub` prints one line starting with `ssh-ed25519 ...`. Step 4 puts it into the `cloud-init` file for you.

---

## 3. Download the Pre-Built Debian 13 Cloud Image

Using an official `generic` cloud image avoids the installer ISO, missing `sudo`, and SSH setup:

```bash
sudo curl -L -o /var/lib/libvirt/images/debian-13-generic-amd64.qcow2 \
  https://cloud.debian.org/images/cloud/trixie/latest/debian-13-generic-amd64.qcow2
```

**Verification:** `ls -lh /var/lib/libvirt/images/debian-13-generic-amd64.qcow2` shows a file of roughly 400–450 MB.

---

## 4. Create Your `cloud-init` Config (`~/user-data.yaml`)

Run this whole block in a terminal. It writes `~/user-data.yaml` (replacing an existing one) and fills in your public key from Step 2. If your key has another name, change `id_ed25519.pub` in the block. The package list is what building ULA needs:

```bash
cat > ~/user-data.yaml <<EOF
#cloud-config
hostname: debian-test
users:
  - name: dev
    sudo: ALL=(ALL) NOPASSWD:ALL
    groups: sudo
    shell: /bin/bash
    ssh_authorized_keys:
      - $(cat ~/.ssh/id_ed25519.pub)
package_update: true
packages:
  - qemu-guest-agent
  - git
  - golang
  - gcc
  - make
  - curl
  - x11-utils
runcmd:
  - systemctl enable --now qemu-guest-agent
EOF
```

**Verification:** `head -n 1 ~/user-data.yaml` prints `#cloud-config`, and `grep -A1 ssh_authorized_keys ~/user-data.yaml` shows your own key. The VM reads this file only on its first boot.

---

## 5. Launch the VM with `virt-install`

This creates a thin-provisioned 20 GB overlay disk backed by the base image (keeping the base image clean for future VMs) and boots it with Q35/PCIe, host CPU passthrough, and NAT networking. Make sure `LIBVIRT_DEFAULT_URI` is set (Step 1). Note `$HOME`, not `~`: the shell does not expand `~` after `user-data=`.

```bash
virt-install \
  --name debian-cloud \
  --os-variant debian13 \
  --machine q35 \
  --cpu host-passthrough \
  --vcpus 2 \
  --memory 4096 \
  --disk size=20,backing_store=/var/lib/libvirt/images/debian-13-generic-amd64.qcow2,backing_format=qcow2,format=qcow2,bus=virtio \
  --network network=default,model=virtio \
  --cloud-init user-data=$HOME/user-data.yaml,disable=on \
  --import \
  --noautoconsole
```

**Verification:** Wait about a minute for first boot (cloud-init installs the packages), then check the assigned address:

```bash
virsh domifaddr debian-cloud
```

You should see a `192.168.122.x` IPv4 address. If the list is empty, wait and run it again.

---

## 6. Connect, Verify Specs & Copy the Repo

SSH into the VM (no password prompt):

```bash
ssh dev@<vm-ip>
```

If it says `Permission denied (publickey)`, check that you log in as `dev`. If you do, the VM has a different key than yours. Add yours from the host, without recreating the VM (this needs the guest agent, which cloud-init installs on first boot):

```bash
virsh set-user-sshkeys debian-cloud dev --file ~/.ssh/id_ed25519.pub
```

Once inside, wait for cloud-init to finish, then check the environment:

```bash
cloud-init status --wait   # Should end with: status: done
sudo whoami                # Should return: root
nproc                      # Should return: 2
free -h                    # Should show ~4 GB RAM
lspci -tv                  # Verify Q35 / PCIe topology
go version                 # Should show go1.22 or newer
```

To test your local checkout, copy it in from your **Arch host** (the VM needs no GitHub access). To test the published version, skip this and clone from GitHub inside the VM as in [Installation](installation.md).

```bash
cd /path/to/UserLevelAssistant
git bundle create /tmp/ula.bundle --all
scp /tmp/ula.bundle dev@<vm-ip>:~/
```

Then inside the VM:

```bash
git clone ~/ula.bundle ula && cd ula
```

Take the snapshot in Step 7 **now**, before installing, so you can return to a clean VM. Then continue with [Build and install](installation.md#build-and-install).

To copy a file back to the host (from your Arch terminal):

```bash
scp dev@<vm-ip>:~/some-file ./
```

---

## 7. Snapshot Workflow

Run these from your **Arch host** (with `LIBVIRT_DEFAULT_URI` set) to save and reset the VM state:

```bash
# Create a clean baseline snapshot
virsh snapshot-create-as debian-cloud clean-baseline "Fresh Debian + systemd"

# List all snapshots
virsh snapshot-list debian-cloud

# Roll back after breaking something or finishing a test
virsh snapshot-revert debian-cloud clean-baseline

# Delete a snapshot you no longer need
virsh snapshot-delete debian-cloud <snapshot-name>
```

**Verification:** `virsh snapshot-list debian-cloud` lists `clean-baseline`.

---

## 8. Quick Day-to-Day Management

```bash
virsh start debian-cloud       # Boot VM
virsh shutdown debian-cloud    # Clean ACPI shutdown
virsh reboot debian-cloud      # Reboot (see the note below)
virsh destroy debian-cloud     # Force power off
virsh undefine debian-cloud --remove-all-storage   # Delete VM & its 20 GB overlay (the base image stays)
```

The first reboot after `virt-install` (for example `sudo reboot` inside the VM) leaves the VM **shut off** instead of restarting it: until it is started again, the VM still runs with the settings virt-install used for the first boot. Start it with `virsh start debian-cloud`; from then on, reboots restart it normally.
