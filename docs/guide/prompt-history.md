# Prompt history

ULA always records what it **did**: every step, its result and your approvals (`ula logs TASK-ID`). For audits, it can also keep what the AI model **was told** and its complete answers. This is off by default.

## Turn it on

In `/etc/ula/config.toml`, as root:

```toml
[history]
prompts = true
keep_days = 30
max_mb = 256
```

Then restart the daemon when no task is running, and check it:

```bash
sudo systemctl restart ulad
ula status          # prompt_history=on
```

Only tasks that run from now on are recorded. The built-in demo sends nothing, so it leaves no record.

!!! warning "If the history cannot be written, tasks stop"
    When the disk is full, for example, ULA does not send the prompt and the task fails with the reason. A record with gaps that nobody notices would be useless for an audit. Free some space, or turn the history off.

## Read it

```bash
ula prompts TASK-ID
ula prompts --json TASK-ID                 # one JSON object per line
ula export --with-prompts TASK-ID          # add it to the support bundle
```

Every attempt has a `REQUEST` with the exact messages, the model and the host they went to, and an `ANSWER`. The step number is the same as in the log of the task. A request without an answer was interrupted.

`ula export` leaves the history out unless you ask for it, because bundles are made for sharing.

## Who can read it

Members of the group `ula-operator`, through the commands above, and root. The assistant cannot: its user has no access to the folder `/var/lib/ula/prompt-history`.

Treat the history like a backup of the computer:

- Secrets from the vault, private keys and common API keys are removed. **A password that is neither in the vault nor in a known format stays in it**; it was also sent to the model. Store passwords with [`ula secret set`](secrets.md).
- Prompts contain names, addresses and parts of files and logs of this computer.
- It is not encrypted, and root can change it. If you need proof against changes, copy the files to another system.

## How long it is kept

ULA deletes the record of a task 30 days after its last entry, and the oldest ones if all together are larger than 256 MB. It checks when it starts and once a day. Unfinished tasks are kept. After you turn the history off, old records still expire in the same way.
