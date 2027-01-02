# What the assistant may change

ULA does not give the assistant general root access. It can only use a fixed set of small tools, and each one is limited further by the operating system.

## Without approval

These work without asking you, because they are limited by polkit and file permissions:

- **Read-only diagnostics:** kernel log, journal, hardware and PCI devices, network interfaces, sockets, firewall rules, failed services. From the journal, the assistant sees what services write, so it can tell why one failed. It never sees logins, `sudo` or what people run, and about protected services such as SSH only what systemd says. Known secrets are removed, but a password that a service logs in an unknown form is not recognised.
- **Network:** bring links down and up, and list the Wi-Fi networks nearby. Switching off the only connection is refused, because the assistant would lose its AI model and could not switch it on again.
- **Services:** start, stop, restart or reload these services, and nothing else:
  NetworkManager, wpa_supplicant, iwd, systemd-networkd, systemd-resolved, bluetooth, avahi-daemon, cups, ModemManager, systemd-timesyncd, chronyd, nginx, apache2, httpd, postgresql, mariadb, mysql, docker, containerd.
  The first five and ModemManager can be restarted but not stopped, because they hold the network connection.
  Enabling or disabling services at boot is not allowed.
- **System settings:** timezone, NTP, locale, keyboard layout and hostname.
- **Its own desktop:** open programs, click and type on display `:99`.

## With approval

These run as root through a separate broker and wait for `ula approve` under the default policy:

- **Configuration files**, only these, and only lines that pass a per-file check:

    | File | Allowed content |
    | :--- | :--- |
    | `/etc/NetworkManager/system-connections/*.nmconnection` | Connections (no VPN plug-ins); may hold secrets |
    | `/etc/wpa_supplicant.conf`, `/etc/wpa_supplicant/*.conf` | Networks; may hold secrets |
    | `/etc/modprobe.d/*.conf` | `options` and `blacklist` lines |
    | `/etc/sysctl.d/*.conf` | `net.*`, `vm.*`, `fs.inotify.*`, `fs.file-max` |
    | `/etc/resolv.conf` | `nameserver`, `search`, `domain`, `options`, `sortlist` |
    | `/etc/apt/sources.list`, `/etc/apt/sources.list.d/*.list` | `deb`/`deb-src` lines with keys from the standard keyring folders |
    | `/etc/apt/sources.list.d/*.sources` | The same in the newer format; nothing that turns off signature checks |
    | `/etc/systemd/network/*.network` | Addresses, routes, DNS and DHCP client settings |
    | `/etc/pacman.d/mirrorlist` | `Server =` lines |
    | `/etc/default/grub` | Known `GRUB_` settings, without risky kernel options such as `init=` |

- **Packages** from the configured repositories, downloaded through the [download proxy](downloads.md).

Every `/etc` change can be [rolled back](approvals-and-rollback.md).

## Never

- Changing files outside the list above, including `/etc/sudoers`, `/etc/shadow`, systemd units and polkit rules.
- Reading the vault, or the operator socket that approves actions.
- Opening network connections from the assistant's own tools.
