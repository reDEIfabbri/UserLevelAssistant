# Binary Specification: `ula-svc` (Scoped System Service Lifecycle Controller)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-svc` |
| **Privilege Tier** | **Tier B — Zero-Root System D-Bus / Polkit Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Provides a single-purpose, passwordless service controller (`status`, `start`, `stop`, `restart`, `reload`, `daemon-reload`) over System D-Bus (`org.freedesktop.systemd1`) governed by `/etc/polkit-1/rules.d/90-ula.rules`, allowing `ula` to apply and verify service changes without a `UID 0` shell or touching protected security daemons.

## 3. Privilege & Kernel Self-Confinement Contract

- **Privilege Mechanism**: Runs as `UID ula`, `GID ula` (`euid != 0`); sends D-Bus messages strictly to `org.freedesktop.systemd1` on `/run/dbus/system_bus_socket`, authorized non-interactively by `polkitd` (`/etc/polkit-1/rules.d/90-ula.rules`).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)`.
- **Landlock LSM**: RO on `/etc/systemd/system`, `/usr/lib/systemd/system` (for unit existence validation). Landlock does not mediate `connect()` to `/run/dbus/system_bus_socket`; that is fine, because polkit (below) is the boundary.
- **`seccomp-bpf` Policy**: Permits `AF_UNIX` only; blocks `AF_INET`/`AF_INET6`/`AF_NETLINK` and `execve`.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-svc list [--active|--failed|--all] [--dry-run]
ula-svc status <unit> [--dry-run]
ula-svc <start|stop|restart|reload> <unit> [--dry-run]
ula-svc <enable|disable> <unit>   # always POLICY_DENY (exit 3): operator-only
ula-svc daemon-reload [--dry-run]
```

- Validates `<unit>` against `^[A-Za-z0-9@._-]+(\.(service|socket|timer|target))?$`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Polkit is the boundary**: `UID ula` can call `systemctl`/`busctl` directly from `:99`, so helper checks are not a security boundary. `90-ula.rules` grants `manage-units` only when `action.lookup("verb")` is a lifecycle verb **and** `action.lookup("unit")` is in the explicit `ULA_MANAGED_UNITS` allowlist; everything else (transient `systemd-run` units, `debug-shell.service`, `emergency`/`poweroff` targets, `manage-unit-files`, `set-environment`) is denied.
- **Early Protected-Unit Rejection** inside `ula-svc` (clear error before the D-Bus call; these units must also never appear in `ULA_MANAGED_UNITS`):
  - `ulad.service`, `nftables.service`, `iptables.service`, `ufw.service`, `firewalld.service`,
  - `sshd.service`, `polkit.service`, `dbus.service`, `systemd-logind.service`,
  - `display-manager.service`, `gdm*.service`, `lightdm.service`, `sddm.service`, `getty@*`, `ula-worker.service`.
- **`stop` is refused for the services that hold the network connection** (`NetworkManager`, `systemd-networkd`, `systemd-resolved`, `wpa_supplicant`, `iwd`, `ModemManager`), in `ula-svc` and in the polkit rule: the assistant would lose its AI model and could not start them again. `restart` is allowed.
- **`status` is allowed for protected units**, as a fixed list of states without processes; changes stay refused. See [ula-journal.md](ula-journal.md) section 4.2.
- **No Unit File Creation**: Cannot write or override `.service` unit files (service file edits go through audited Tier C `ula-etc-patch`).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `SVC_OK action=restart unit=NetworkManager active=active sub=running`
- **`reproduce.sh` Emission**: On verified state changes (`start`, `restart`), emits idempotent `systemctl restart ...` lines into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` systemd unit failed/inactive, `2` invalid action/unit syntax, `3` protected unit or `enable`/`disable` (policy), `4` D-Bus / `systemd1` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Service Lifecycle Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-svc` (`org.freedesktop.systemd1` + Polkit unit allowlist) |
| **FreeBSD / OpenBSD** | `doas` rule pinned to the `ula-svc` helper (`cmd /usr/local/libexec/ula/ula-svc`), which validates the unit against the same managed-unit list as Linux polkit and enters Capsicum / `pledge`+`unveil` before acting; never a raw-binary rule and runs `service <unit> ...` / `rcctl`; `pf`, `sshd` and `ulad` are excluded |
| **macOS** | Broker verb `svc` (`ula-tierc-broker`, root, no approval; fixed argv, output parsed and capped like Linux): `launchctl kickstart -k` / `bootout` / `bootstrap` on allowlisted labels only; refuses `com.openssh.sshd` and `org.ula.*` (same lists as the Linux polkit rule) |
| **Windows** | As `ula`, through per-service DACLs set by the installer: `SERVICE_START`/`SERVICE_STOP` granted to `ula` on allowlisted services only; never on `WinDefend`, `MpsSvc`, `ulad`, `ulad-svc`, `ula-tierb-svc` |

## 8. Verification & Security Test Cases

1. **Protected Unit Block Test**: Run `ula-svc stop nftables.service` and `ula-svc restart ulad.service`; verify exit code `3` and verify direct `systemctl`/`dbus-send` for `ulad.service`, `systemd-run`, and `debug-shell.service` is also rejected by `/etc/polkit-1/rules.d/90-ula.rules`.
2. **Non-Interactive Restart Test**: Run `ula-svc restart NetworkManager.service` inside `:99`; confirm exit `0` with zero Polkit popup dialogs.
3. **Replay Emission Test**: Run `ula-svc restart bluetooth.service` and verify `systemctl restart bluetooth.service` is appended to task `reproduce.sh`; `ula-svc enable bluetooth.service` exits `3`.
