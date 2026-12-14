# Your first task

## From the command line

Ask for something harmless first:

```bash
ula ask --wait "diagnose hardware and summarize PCI devices"
```

`ula` prints the task ID and its state. The task keeps running in the background; follow it with:

```bash
ula status            # all tasks, one line each
ula logs TASK-ID      # what the assistant did, with secrets removed
```

## In the Web UI

Open <http://127.0.0.1:8420> on the machine running ULA. The page asks for the operator token, which you get with:

```bash
ula token
```

The dashboard opens on **Overview**: a box to describe a task, counters for running tasks and tasks waiting for you, and an approval inbox. The sidebar leads to the other pages:

- **Tasks**: every task with its timeline, session log and replay script; approve, deny, roll back or export from here.
- **Live desktop**: the assistant's screen while it works.
- **Brain**, **Vault & DLP** and **Policy**: the LLM backend, stored secrets and the approval policy.

Pages marked with a milestone tag such as `M2` are previews of planned features and show example data, not your system.

!!! tip "Remote access"
    The Web UI only listens on the local machine. From another computer, use an SSH tunnel: `ssh -L 8420:127.0.0.1:8420 user@vm`, then open <http://127.0.0.1:8420> locally.

## Approving a change

Ask for something that changes the system:

```bash
ula ask "set vm.swappiness to 10 permanently"
```

When the assistant wants to make a privileged change, the task stops in state `awaiting_approval`. Look at what it wants to do in the log or the Web UI, then decide:

```bash
ula approve TASK-ID          # allow
ula approve --deny TASK-ID   # refuse
```

More on this in [Approvals and rollback](../guide/approvals-and-rollback.md).
