---
title: ULA
section: 1
header: User Commands
footer: UserLevelAssistant
date: December 2026
---

<!-- Source of man/ula.1. Edit this file, then run `make man`. -->

## NAME

ula - operator command-line client for the UserLevelAssistant daemon

## SYNOPSIS

**ula** \[**\-\-sock** *path*\] \[**\-\-json**\] *command* \[*args*...\]

**ula ask** \[**\-\-wait**\] *goal*

**ula status**

**ula logs** *task-id*

**ula approve** \[**\-\-deny**\] *task-id*

**ula rollback** *task-id*

**ula export** *task-id* \[**\-\-out** *file.tar.gz*\]

**ula pref** \[**list** | **set** *key value*\]

**ula token**

**ula secret set** *name* \[*value* | **\-\-stdin**\] \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

**ula secret list** \[**\-\-vault-file** *path*\]

**ula secret rm** *name* \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

**ula auth login** *provider* \[**\-\-device-url** *url*\] \[**\-\-token-url** *url*\] \[**\-\-client-id** *id*\] \[**\-\-scope** *scope*\] \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

## DESCRIPTION

**ula** is the operator interface to **ulad**, the UserLevelAssistant control-plane daemon. **ulad** plans and runs autonomous troubleshooting and configuration tasks. It drives an LLM backend, executes typed, sandboxed helper programs through an isolated, network-blocked worker (**ula-worker**) on a virtual X11 display (**:99**), and records a replayable, secret-scrubbed audit trail for every task.

**ula** talks to **ulad** over a local Unix domain socket (by default */run/ula/operator.sock*), which is restricted to members of the **ula-operator** group. Every response from **ulad** passes through its data-loss-prevention (DLP) scrubber, so registered secrets never appear in task output, logs, or exports. The only exception is **ula token**, which returns the Web UI operator token by design.

Tasks run asynchronously. **ula ask** returns a task ID immediately (or after a short wait with **\-\-wait**). Progress can then be followed with **ula status**, **ula logs**, or live in the Web UI.

## GLOBAL OPTIONS

Global options must appear *before* the command name. Anything after the command is passed to that command. For example, use **ula \-\-json status** and not **ula status \-\-json**.

**\-\-sock** *path*
:   Path of the **ulad** operator socket. Overrides **ULA_OPERATOR_SOCK** and **ULA_RUN_DIR**.

**\-\-json**
:   Print the raw JSON response from **ulad** instead of the condensed *KEY=value* text output. Useful for scripting with **jq**(1).

## COMMANDS

### Tasks

**ask** \[**\-\-wait**\] *goal*
:   Submit a new task described in natural language. All remaining arguments are joined with spaces to form the goal, so quoting is optional but recommended. Prints *TASK_ID=... STATE=... STEP=... SUMMARY=...*.

    With **\-\-wait**, block until the task finishes or stops at an approval gate, for at most 30 seconds. After that, the current state is printed and the task continues in the background. **\-\-wait** must come before the goal text; otherwise it is treated as part of the goal.

**status**
:   Show the daemon PID, active LLM backend, Web UI address, and one line per known task with its state, step counter, last tool used, and summary. With **\-\-json**, it also includes the system fact cache, the preferences, whether a worker is connected, and the number of live-stream viewers.

**logs** *task-id*
:   Print the DLP-scrubbed session log of a task (*/var/log/ula/tasks/TASK-ID/session.log* on the daemon side).

**approve** \[**\-\-deny**\] *task-id*
:   Resolve a pending approval gate for a task in state **awaiting_approval**. Without **\-\-deny** the pending action is allowed. With it, the action is refused. Writing the word **deny** after the task ID has the same effect as **\-\-deny**. Waits up to 20 seconds for the task to react, then prints its new state. Which actions need approval is set by the **approval_policy** preference (see **APPROVAL POLICY**).

**rollback** *task-id*
:   Revert the */etc* changes a task made. **ulad** restores the pre-task snapshot taken by **ula-etc-snapshot** before the task's first privileged write. The task state becomes **rolled_back**. Package installations are not undone.

**export** *task-id* \[**\-\-out** *file.tar.gz*\]
:   Write a sanitized support bundle (session log, audit trail, and the generated *reproduce.sh* replay script, with secrets kept as **{{ULA_SECRET:**_name_**}}** handles) as a gzip-compressed tar archive.

    The archive is written by the **ulad** process, not by **ula**. The path must therefore be absolute and writable by the **ulad** service user, for example a path under */var/log/ula*. Without **\-\-out**, the bundle goes to *$TMPDIR/TASK-ID-bundle.tar.gz* of the daemon. When **ulad** runs under systemd with **PrivateTmp=yes**, that location is not visible to other users.

### Configuration

**pref** \[**list**\]
:   Print the current daemon preferences as JSON. This always prints JSON, regardless of **\-\-json**.

**pref set** *key value*
:   Set a preference. Changes are saved to */var/lib/ula/prefs.json*, take effect immediately, and override the matching setting in **ula-config**(5). Known keys include **approval_policy** and **backend**.

**token**
:   Print the Web UI operator bearer token. Use it to log in to the dashboard at *http://127.0.0.1:8420* (or the address shown by **ula status**). Every dashboard API and the live stream require it; for players that cannot log in, append it to the stream URL: *http://127.0.0.1:8420/stream.ts?token=TOKEN*. Fails if Web UI authentication is disabled.

### Secrets

Secrets are stored in the vault (*/var/lib/ula/secrets.vault*, mode 0600, owned by **ulad**) and loaded into the **ulad** DLP scrubber. The LLM and all task output only ever see the opaque handle **{{ULA_SECRET:**_name_**}}**. The real value is injected in memory by the Tier C helper **ula-etc-patch** when a configuration file is written. Secret names must match **\[A-Za-z0-9_.-\]+**.

**secret set** *name* \[*value* | **\-\-stdin**\]
:   Create or replace a secret. If no *value* is given, or **\-\-stdin** is used, the value is read from standard input (up to 64 KiB, with trailing newlines stripped). Prefer standard input: a value given on the command line is visible in shell history and in **ps**(1).

    Without **\-\-vault-file**, the secret is sent to **ulad**, which stores it in its vault. **ulad** is the only writer of the vault; there is no second copy.

    With **\-\-vault-file** *path*, **ula** writes the vault file itself. It then tries to sync the secret to a running **ulad** and sends it **SIGHUP** so that the DLP scrubber is rebuilt. This mode works even when the daemon is not running, for example during provisioning.

**secret list**
:   List the names of stored secrets. Values are never printed. With **\-\-vault-file**, the names are read from that file instead of asking **ulad**.

**secret rm** *name*
:   Remove a secret, using the same daemon and vault-file logic as **secret set**.

**\-\-vault-file** *path*
:   Vault file to edit directly, for offline use while **ulad** is stopped (normally */var/lib/ula/secrets.vault*; run as **ulad** or root).

**\-\-pid** *n*
:   PID of **ulad** to signal with **SIGHUP** after a vault-file change. By default the PID is read from *ulad.json* next to the operator socket.

### Authentication

**auth login** *provider*
:   Run an RFC 8628 OAuth 2.0 device-authorization login. This is meant for headless machines. **ula** prints *OAUTH_USER_CODE=... VERIFICATION_URI=...* to standard error. Open the URI on any device, enter the code, and **ula** polls until the login completes or 5 minutes have passed. The issued tokens are stored straight into the vault as *PROVIDER_oauth_access_token* and *PROVIDER_oauth_refresh_token* and are never printed.

    Built-in endpoint presets exist for **github**, **openai**, **gemini** (alias **google**), and **openrouter**. Any other provider name needs **\-\-device-url** and **\-\-token-url**.

**\-\-device-url** *url*
:   Device-authorization endpoint.

**\-\-token-url** *url*
:   Token endpoint.

**\-\-client-id** *id*
:   OAuth client ID. Defaults to **ULA_OAUTH_CLIENT_ID** or, if that is unset, **ula-cli-device**.

**\-\-scope** *scope*
:   Override the requested scope.

## TASK STATES

**queued**
:   Accepted and waiting for a worker.

**running**
:   The agent loop is active.

**awaiting_approval**
:   Stopped before a gated Tier C action; see **ula approve**.

**paused_quota**
:   The LLM provider quota is exhausted. The task resumes on its own when the quota resets.

**interrupted**
:   The daemon restarted while the task was running.

**done**
:   Finished successfully.

**failed**
:   Finished with an error.

**denied**
:   The operator refused a gated action.

**rolled_back**
:   Its */etc* changes were reverted by **ula rollback**.

## APPROVAL POLICY

The **approval_policy** preference (initial value taken from **ula-config**(5)) decides which privileged Tier C actions pause the task for operator approval:

**tier_c_all**
:   Every mutating Tier C helper, including */etc* patches, firmware installation, and certificate or key operations. This is the default; unknown values are treated as **tier_c_all**.

**tier_c_pkg**
:   Package installation only (**ula-pkg-install**, **ula-pkg-local**).

**auto**
:   Do not ask, except for helpers that run third-party code as root or in the kernel (**ula-pkg-local**, **ula-kmod**), which always wait for approval. Use only on disposable machines.

## ENVIRONMENT

**ULA_OPERATOR_SOCK**
:   Full path of the operator socket.

**ULA_RUN_DIR**
:   Runtime directory used when **ULA_OPERATOR_SOCK** is unset; the socket is *$ULA_RUN_DIR/operator.sock*. Default: */run/ula*.

**ULA_OAUTH_CLIENT_ID**
:   Default OAuth client ID for **ula auth login**.

## FILES

*/run/ula/operator.sock*
:   Operator IPC socket (mode 0660, group **ula-operator**).

*/run/ula/ulad.json*
:   Daemon metadata, including the PID used for **SIGHUP**.

*/run/ula/x11/vnc.passwd*
:   Password for the VNC view of the **:99** desktop (*127.0.0.1:5900*), regenerated at every boot. Readable by members of **ula-operator**.

*/etc/ula/config.toml*
:   Daemon configuration, including what the assistant may download; see **ula-config**(5).

*/var/lib/ula/secrets.vault*
:   The only secret and credential vault (mode 0600, owner **ulad**). Plaintext, protected by file mode and user separation; not encrypted.

*/var/lib/ula/prefs.json*
:   Persisted preferences.

*/var/log/ula/tasks/TASK-ID/*
:   Per-task session log, audit trail, and *reproduce.sh*.

## EXIT STATUS

**0**
:   Success.

**1**
:   Error: the daemon is unreachable, the daemon returned an error (the HTTP status and message are printed), a subcommand was missing a required argument, or a vault file could not be read or written.

**2**
:   No command or an unknown command was given, or an option was invalid.

## EXAMPLES

Give your user access to the daemon (log in again afterwards):

```
sudo usermod -aG ula-operator "$USER"
```

Get the Web UI token and copy it to the clipboard:

```
ula token | wl-copy        # or: xclip -selection clipboard
```

Store a Wi-Fi passphrase without it appearing in shell history:

```
read -rs PSK && printf '%s' "$PSK" | ula secret set --stdin wifi_psk
unset PSK
```

Submit tasks from the command line:

```
ula ask --wait "diagnose hardware and summarize PCI devices"
ula ask "connect wlan0 to MyNetwork using {{ULA_SECRET:wifi_psk}}"
```

Capture the task ID for later commands:

```
id=$(ula --json ask "why is the audio device missing?" | jq -r .id)
```

Check tasks by ID:

```
ula status                                  # all tasks, one per line
ula --json status | jq '.tasks[] | select(.id == "'"$id"'")'
ula logs "$id"                              # scrubbed session log
watch -n 2 ula status                       # poll progress
```

Handle an approval gate:

```
ula status | grep awaiting_approval
ula approve "$id"            # allow
ula approve --deny "$id"     # refuse
```

Require approval for every privileged change:

```
ula pref set approval_policy tier_c_all
ula pref list
```

Undo a task's configuration changes and export a support bundle:

```
ula rollback "$id"
ula export "$id" --out /var/log/ula/"$id"-bundle.tar.gz
```

Log in to a provider from a headless server:

```
ula auth login openrouter
```

Talk to a daemon running on a non-default socket (for example in a container):

```
ula --sock /tmp/ula-dev/operator.sock status
ULA_RUN_DIR=/tmp/ula-dev ula ask "list failed systemd units"
```

## SECURITY NOTES

The AI worker runs as user **ula**, which is not a member of **ula-operator**. The worker can therefore never reach the operator socket to approve its own actions or read secrets. Treat membership in **ula-operator** as administrative access: an operator can submit tasks that change system configuration through the Tier B and Tier C helpers.

The output of **ula token** is a credential. Do not paste it into task goals, tickets, or chat.

## SEE ALSO

**ulad**(8), **ula-config**(5), **systemctl**(1), **jq**(1)

Online documentation: *https://redeifabbri.github.io/UserLevelAssistant/*
