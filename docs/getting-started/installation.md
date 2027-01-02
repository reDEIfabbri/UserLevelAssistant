# Installation

!!! warning
    Install ULA only in a dedicated, single-user virtual machine. The installer creates users, groups, systemd services, a polkit rule and firewall rules, and gives the assistant limited root helpers.

    No VM yet? [A test VM on an Arch Linux host](test-vm.md) sets up a suitable Debian 13 VM with libvirt.

## Requirements

- Debian, Ubuntu or Kali, or Arch, Manjaro or Artix, with systemd and nftables.
- Go 1.22 or later, a C compiler and `make` to build.
- An LLM: an OpenAI-compatible API, a model server on your network, or the built-in `demo` backend for trying things out.

The installer pulls in the remaining packages (Xvfb, i3, tmux, x11vnc, ffmpeg and others) with apt or pacman.

## Build and install

```bash
git clone https://github.com/reDEIfabbri/UserLevelAssistant.git
cd UserLevelAssistant
make
sudo sh scripts/install.sh
```

To see what the installer would do without changing anything, run `sh scripts/install.sh --dry-run`.

The installer:

- creates the service user `ulad`, the worker user `ula`, and the groups `ula-operator`, `ula-net` and `ula-uinput`;
- installs `ula` to `/usr/local/bin`, the daemons to `/usr/local/sbin` and the helpers to `/usr/local/libexec/ula`;
- installs the configuration to `/etc/ula/config.toml`, plus the polkit rule, firewall rules and systemd units;
- installs the manual pages;
- enables and starts `ula-worker`, `ula-tierc-broker` and `ulad`.

## Debian package

On Debian, Ubuntu and Kali you can install a package instead, so that `apt` updates and removes ULA. No package is published yet; build it yourself after cloning:

```bash
make deb
sudo apt install ./build/ula_*.deb
```

This does the same as `install.sh`, with these differences:

- `apt` asks before it replaces a changed `/etc/ula/config.toml`.
- A service that you turned off stays off when you update.
- An update or removal is refused while a repair, disk copy or package installation of ULA is running.

The package needs at least the C library of the system it was built on, so build it on the oldest system that should use it. Install the new package over an installation made with `install.sh` to switch; after that, `install.sh` refuses to run. The files are in `/usr/local`, as with `install.sh`.

## Arch package

On Arch Linux you can build a package for `pacman` as a normal user:

```bash
sudo pacman -S --needed base-devel git go
make arch
sudo pacman -U build/ula-*.pkg.tar.zst
sudo systemctl enable --now ula-worker ula-tierc-broker ulad
```

`make arch` packages the last commit of your clone, not uncommitted changes. If `build/` holds packages of several versions, name the one you want.

- As usual on Arch, the package does not turn the services on by itself.
- `pacman` keeps a changed `/etc/ula/config.toml` and puts the new version next to it as `config.toml.pacnew`.
- An update or removal is refused while a repair, disk copy or package installation of ULA is running. `pacman` then changes nothing, also not the other packages of the same update.
- `sudo pacman -R ula` keeps your tasks, secrets, logs and the accounts, and saves a changed `config.toml` as `config.toml.pacsave`. To delete the rest as well, run `sudo sh scripts/install.sh --uninstall --purge` afterwards.

To switch from an installation made with `install.sh`, first run `sudo sh scripts/install.sh --uninstall`, which keeps your data and settings. While the package is installed, `install.sh` refuses to run.

## Give yourself access

Only members of `ula-operator` can talk to the daemon:

```bash
sudo usermod -aG ula-operator "$USER"
```

Log out and back in, then check that the daemon answers:

```bash
ula status
```

!!! note
    Membership in `ula-operator` is administrative access: operators can ask the assistant to change system configuration.

## Check the installation

```bash
sudo ula doctor
```

Every line should say `PASS`. For anything else, follow the suggested fix; see [Troubleshooting](../troubleshooting.md).

## Connect an LLM

The daemon starts with the `demo` backend, which follows a fixed script and needs no network. To use a real model, store its API key in the vault and switch the backend:

```bash
ula secret set llm_api_key      # paste the key, then press Ctrl-D
ula pref set backend http_api
```

ULA remembers this choice after a restart. Installations that chose a model before this was saved need to run `ula pref set backend` once more.

The API address and model are set with `ulad --llm-url` and `--llm-model` (for example in a systemd drop-in for `ulad.service`). See [`ulad(8)`](../man/ulad.8.md) for all backends, including `local_lan` for a model on your own network and `ula auth login` for providers that support device login.

## Uninstall

If you installed the package, use `sudo apt remove ula`. It keeps the same data as described below; `sudo apt purge ula` deletes it, like `--purge`.

Otherwise, from the source folder:

```bash
sudo sh scripts/install.sh --uninstall
```

This stops ULA and removes its programs, services, polkit rule, udev rule and firewall rules. It keeps `/etc/ula/config.toml`, the tasks, logs, **stored secrets** and undo data under `/var`, and the accounts `ula` and `ulad` that own them. If you install again, ULA uses this data again; only `config.toml` is replaced.

To delete all of that too, including the accounts, ULA's groups and `/home/ula`:

```bash
sudo sh scripts/install.sh --uninstall --purge
```

!!! warning
    `--purge` cannot be undone. Only `/var/lib/ula-recover` (copies of broken disks) stays: delete it yourself. It also deletes the undo files of file system repairs and the history of changed configuration files. Undo what you want to undo with `ula rollback` first.

Neither command reverts what the assistant changed on the system: configuration files, installed packages and firmware, certificates and keys in `/etc/ssl` and `/etc/wireguard`. The packages that the installer added and the boot menu backup `/boot/grub/grub.cfg.ula-prev` also stay.

Add `--dry-run` to see the steps without changing anything. If a repair or package installation is still running, the uninstaller stops and removes nothing. The same happens if a program still uses an image or disk that ULA mounted in `/run/ula/mounts`; free ones are unmounted. Installing again unmounts them too.

## Docker sandbox

For a quick look without a VM, the repository contains a Docker setup that runs everything in one container with the `demo` backend:

```bash
make docker-up
```

The Web UI is then at <http://127.0.0.1:8420>.

## Configuration

The main settings live in `/etc/ula/config.toml`; see [`ula-config(5)`](../man/ula-config.5.md). Restart the daemon after changing it:

```bash
sudo systemctl restart ulad
```
