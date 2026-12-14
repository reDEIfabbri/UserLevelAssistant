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

In the dashboard, waiting tasks appear in the approval inbox on **Overview** and on the **Tasks** page, with buttons to approve or deny.

## Rolling back

Before a task's first change to `/etc`, ULA takes a snapshot. To undo all of that task's `/etc` changes:

```bash
ula rollback TASK-ID
```

The task's state becomes `rolled_back`. Installed packages are **not** removed by a rollback.

## Support bundles

To share what a task did, for example in a bug report, export a bundle. It contains the session log, the audit trail and a replay script, all with secrets replaced by handles:

```bash
ula export TASK-ID --out /var/log/ula/TASK-ID-bundle.tar.gz
```

The daemon writes the file, so the path must be absolute and writable by the `ulad` user.
