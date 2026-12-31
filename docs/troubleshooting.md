# Troubleshooting

## Start here: `ula doctor`

```bash
sudo ula doctor
```

It checks the services, users, file permissions, firewall, sandbox, virtual desktop and configuration, and suggests a fix for each problem. It changes nothing itself. Without `sudo`, some checks are skipped. Right after an installation or a boot it waits up to 20 seconds for the services.

| Result | Meaning |
| :--- | :--- |
| `FAIL` | Something is broken or insecure |
| `WARN` | Works, but limited or not as shipped |
| `SKIP` | Could not be checked, usually because it needs root |

## `ula` says the daemon is unreachable

- Is it running? `systemctl status ulad`
- Are you in the `ula-operator` group? Check with `id`. After `usermod -aG`, log out and back in.
- Is the daemon using another socket? `ula --sock /path/to/operator.sock status`

## The daemon does not start

Read its log:

```bash
journalctl -u ulad -b
```

A common cause is an invalid `[fetch]` section in `/etc/ula/config.toml`; the log names the problem.

## The Web UI shows "unauthorized" or 403

- Log in again with the token from `ula token`. The token changes when the daemon restarts with a new runtime directory.
- Open the page as `http://127.0.0.1:8420` or `http://localhost:8420`. Other host names are refused on purpose, to protect against DNS rebinding.

## The live view is black or missing

- Is the worker running? `systemctl status ula-worker`
- Players need the token in the URL: `.../stream.ts?token=...`.

## The virtual desktop stops, or `ula doctor` says any local user can control it

A start-up file such as `/home/ula/.bashrc` runs `xhost +...`, which lets other users in. ULA then stops the desktop; `journalctl -u ula-worker -b | grep SECURITY` shows the reason. Manjaro's default `.bashrc` contains such a line. Remove it, then run `sudo systemctl restart ula-worker`. Running `scripts/install.sh` again also disables the line.

## A task is stuck

Check its state with `ula status`:

| State | Meaning | What to do |
| :--- | :--- | :--- |
| `awaiting_approval` | Waiting for you | `ula approve TASK-ID` or `ula approve --deny TASK-ID` |
| `paused_quota` | The LLM provider's rate limit was hit | Wait; it resumes on its own |
| `interrupted` | The daemon restarted during the task | Submit the task again |

## A download or package installation fails

The download rules may not allow the host. Refused downloads show `FETCH_DENY` in the task log, and the daemon logs every refused proxy request:

```bash
ula logs TASK-ID | grep FETCH_DENY
journalctl -u ulad | grep 'fetch-proxy DENY'
```

Add the host to `allowed_hosts` or change `mode` in the `[fetch]` section; see [Downloads](guide/downloads.md).

## The assistant cannot restart a service or change a file

Only some services and files are allowed. See [What the assistant may change](guide/allowing-system-changes.md). The task log shows `POLICY_DENY` when a request is outside these limits.
