# Approvals and rollback

## What needs approval

Actions that run as root, such as writing to `/etc` or installing packages, wait for you. Which ones is set by the `approval_policy` preference:

| Policy | Waits for approval |
| :--- | :--- |
| `tier_c_all` (default) | Every root action |
| `tier_c_pkg` | Package installation only |
| `auto` | Only installing local packages and loading kernel modules |

Change it with:

```bash
ula pref set approval_policy tier_c_pkg
```

Use `auto` only on disposable machines. The initial value comes from `/etc/ula/config.toml`; once set with `ula pref set`, the preference wins.

Actions that do not need root, such as reading logs, inspecting hardware, or restarting an allowed service, never wait. See [What the assistant may change](allowing-system-changes.md).

## Approving or denying

A task waiting for you is in state `awaiting_approval`:

```bash
ula status | grep awaiting_approval
ula logs TASK-ID                # see the pending action
ula approve TASK-ID             # allow it
ula approve --deny TASK-ID      # refuse it
```

`ula status TASK-ID` prints the pending action under `awaiting approval for:`. In the dashboard, waiting tasks appear in the approval inbox on **Overview** and on the **Tasks** page, with buttons to approve or deny.

## Packages the assistant built

Sometimes the fix is a package that is not in your distribution's repositories: an AUR package, or a DKMS driver built from source. The assistant builds it as the unprivileged user `ula`, installs any dependencies from the repositories (a normal package approval), then asks to install the archive it built with `ula-pkg-local`.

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

The task's state becomes `rolled_back`. Firmware files the task installed are removed (and the initramfs rebuilt if the install rebuilt it). Installed packages are **not** removed by a rollback.

## Support bundles

To share what a task did, for example in a bug report, export a bundle. It contains the session log, the audit trail and a replay script, all with secrets replaced by handles:

```bash
ula export TASK-ID --out /var/log/ula/TASK-ID-bundle.tar.gz
```

The daemon writes the file, so the path must be absolute and writable by the `ulad` user.
