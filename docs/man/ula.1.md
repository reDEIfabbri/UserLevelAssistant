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

**ula status** \[*task-id*\]

**ula logs** \[**-f**\] *task-id*

**ula fetch-log** \[**-n** *count*\] \[*task-id*\]

**ula approve** \[**\-\-deny**\] *task-id*

**ula rollback** *task-id*

**ula export** *task-id* \[**\-\-out** *file.tar.gz* | **\-\-out -**\] \[**\-\-with-prompts**\]

**ula prompts** *task-id*

**ula pref** \[**list** | **set** *key value*\]

**ula connect** \[**\-\-show**\] *app* \[**\-\-** *options*...\]

**ula token**

**ula doctor** \[**-v**\]

**ula secret set** *name* \[*value* | **\-\-stdin**\] \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

**ula secret list** \[**\-\-vault-file** *path*\]

**ula secret rm** *name* \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

**ula secret bind** *name* *target* **\-\-ssid** *ssid* \[**\-\-eap-domain** *domain*\] \[**\-\-vault-file** *path*\]

**ula secret unbind** *name* \[*target*\] \[**\-\-vault-file** *path*\]

**ula auth login** *provider* \[**\-\-device-url** *url*\] \[**\-\-token-url** *url*\] \[**\-\-client-id** *id*\] \[**\-\-scope** *scope*\] \[**\-\-vault-file** *path*\] \[**\-\-pid** *n*\]

## DESCRIPTION

**ula** is the operator interface to **ulad**, the UserLevelAssistant control-plane daemon. **ulad** plans and runs autonomous troubleshooting and configuration tasks. It drives an LLM backend, executes typed, sandboxed helper programs through an isolated, network-blocked worker (**ula-worker**) on a virtual X11 display (**:99**), and records a replayable, secret-scrubbed audit trail for every task.

**ula** talks to **ulad** over a local Unix domain socket (by default */run/ula/operator.sock*), which is restricted to members of the **ula-operator** group. Every response from **ulad** passes through its data-loss-prevention (DLP) scrubber, so registered secrets never appear in task output, logs, or exports. The only exception is **ula token**, which returns the Web UI operator token by design.

Tasks run asynchronously. **ula ask** returns a task ID immediately (or after a short wait with **\-\-wait**). Progress can then be followed with **ula status**, **ula logs**, or live in the Web UI.

## GLOBAL OPTIONS

Global options and a command's own options may appear anywhere on the command line, before or after the command and its arguments: **ula status \-\-json** and **ula \-\-json status** are the same. An unknown option is an error. **\-\-** ends option parsing, so text after it is used literally, for example **ula ask \-\- "explain the \-\-json flag"**.

**\-\-sock** *path*
:   Path of the **ulad** operator socket. Overrides **ULA_OPERATOR_SOCK** and **ULA_RUN_DIR**.

**\-\-json**
:   Print the raw JSON response from **ulad** instead of the condensed *KEY=value* text output. Useful for scripting with **jq**(1).

## COMMANDS

### Tasks

**ask** \[**\-\-wait**\] *goal*
:   Submit a new task described in natural language. All remaining arguments are joined with spaces to form the goal, so quoting is optional but recommended. Prints *TASK_ID=... STATE=... STEP=... SUMMARY=...*.

    With **\-\-wait**, block until the task finishes or stops at an approval gate, for at most 30 seconds. After that, the current state is printed and the task continues in the background.

**status** \[*task-id*\]
:   With a *task-id*, show only that task (with **\-\-json**, as a JSON object). If the task is waiting for approval, the pending action follows under **awaiting approval for:** (marked when it is always asked, whatever the **approval_policy**, or when the assistant itself asked for approval; with **\-\-json**, the fields **pending_tool** and **approval_reason**, one of **always**, **policy** or **requested**); for **ula-pkg-local** this includes ulad's inspection of the package with the full text of its install scripts, for **ula-fw-install** the firmware's provenance and target, and for **ula-etc-patch** a diff of the */etc* change with secret values hidden. Otherwise show the daemon PID, active LLM backend, Web UI address, whether the prompt history is on, the AI model in use with the name of its key in the vault, and one line per known task with its state, step counter, last tool used, and summary. With **\-\-json**, it also includes the system fact cache, the preferences, whether a worker is connected, and the number of live-stream viewers.

**logs** \[**-f** | **\-\-follow**\] *task-id*
:   Print the DLP-scrubbed session log of a task (*/var/log/ula/tasks/TASK-ID/session.log* on the daemon side). With **-f**, keep printing new lines until the task finishes; this continues through approval gates and quota pauses, which can be resolved from another terminal or the Web UI. **-f** cannot be combined with **\-\-json**.

**fetch-log** \[**-n** *count*\] \[*task-id*\]
:   List the files the assistant downloaded with **ula-fetch**, newest first: time, task, SHA-256 and URL. With a *task-id*, only the downloads of that task. **-n** sets how many are shown (default 20); only the newest 500 downloads are searched. Packages downloaded by apt or pacman are not listed.

**approve** \[**\-\-deny** \[**\-\-reason** *text*\]\] *task-id*
:   Resolve a pending approval gate for a task in state **awaiting_approval**. Without **\-\-deny** the pending action is allowed. With it, the action is refused and the task ends. With **\-\-reason** the task continues instead: the assistant gets the text (at most 500 characters), may not request the same action again, and makes another plan. Writing the word **deny** after the task ID has the same effect as **\-\-deny**. Waits up to 20 seconds for the task to react, then prints its new state. Which actions need approval is set by the **approval_policy** preference (see **APPROVAL POLICY**).

**rollback** *task-id*
:   Revert the */etc* changes a task made. **ulad** restores the pre-task snapshot taken by **ula-etc-snapshot** before the task's first privileged write. The task state becomes **rolled_back**. Package installations are not undone.

**export** *task-id* \[**\-\-out** *file.tar.gz* | **\-\-out -**\] \[**\-\-with-prompts**\]
:   Save a sanitized support bundle (session log, audit trail, and the generated *reproduce.sh* replay script, with secrets kept as **{{ULA_SECRET:**_name_**}}** handles) as a gzip-compressed tar archive. Files in the archive are under a *TASK-ID/* directory.

    **ulad** builds and scrubs the bundle and sends it over the operator socket; **ula** writes it as the calling user, with mode 0600. Without **\-\-out** the file is *./TASK-ID-bundle.tar.gz* in the current directory. An existing file is never overwritten. **\-\-out -** writes the archive to standard output.

    The prompt history of the task is left out, with a note on standard error, because it says much more about the computer than the other files. **\-\-with-prompts** adds it as *prompts.jsonl*, and fails if there is none.

**prompts** *task-id*
:   Show everything that was sent to the AI model for a task, and its complete answers, with secrets removed. Needs **prompts** = **true** in the **[history]** section of **ula-config**(5) while the task runs; **ula status** shows whether it is on. Each attempt has a **REQUEST** and an **ANSWER**; the step number is the same as in the audit trail. An attempt without an answer was interrupted. With **\-\-json**, print one JSON object per line.

### Configuration

**pref** \[**list**\]
:   Print the current daemon preferences as JSON. This always prints JSON, regardless of **\-\-json**.

**pref set** *key value*
:   Set a preference. Changes are saved (**backend** in */var/lib/ula/backend.json*, others in *prefs.json*), take effect immediately, and override the matching setting in **ula-config**(5). Known keys include **approval_policy** and **backend**.

**token**
:   Print the Web UI operator bearer token. Use it to log in to the dashboard at *http://127.0.0.1:8420* (or the address shown by **ula status**). Every dashboard API and the live stream require it; for players that cannot log in, append it to the stream URL: *http://127.0.0.1:8420/stream.ts?token=TOKEN*. Fails if Web UI authentication is disabled.

### AI apps

**connect** \[**\-\-show**\] *app* \[**\-\-** *options*...\]
:   Preview. Start the official app of an AI provider so that it can look at this computer through the read-only helpers. *app* is **claude** (Claude Code) or **shell** (a shell in the same closed-off area, for installing an app). The app runs as the user **ula-app**, without access to other files, the local network or approvals. **systemd-run**(1) asks for an administrator's password. Needs **enabled = true** in the **[connect]** section of **ula-config**(5). Before the first start, it names the provider's terms that apply to your account and waits for Enter. **\-\-show** prints the command instead of running it. *options* go to the app.

**mcp**
:   The MCP server on standard input and output that **connect** gives to the app. Not for use by hand.

### Diagnostics

**doctor** \[**-v** | **\-\-verbose**\]
:   Check the installation on this machine: service users and their rights, services and sockets, owners, permissions and capabilities of the installed files, both firewall tables, Landlock, the virtual desktop, and */etc/ula/config.toml*. It only reads; it never changes anything. Problems are printed with a suggested fix. **-v** also lists every check that passed. Run it with **sudo** for a complete result: without root, checks that need it are reported as **SKIP**, never as passed. If checks fail and the services were started only seconds ago, it waits for them for up to 20 seconds. With root, it also opens one local connection as the user **ula** to test that the firewall blocks it. Linux with systemd only. See **EXIT STATUS** for use in scripts.

### Secrets

Secrets are stored in the vault (*/var/lib/ula/secrets.vault*, mode 0600, owned by **ulad**) and loaded into the **ulad** DLP scrubber. The LLM and all task output only ever see the opaque handle **{{ULA_SECRET:**_name_**}}**. The real value is injected in memory by the Tier C helper **ula-etc-patch** when a configuration file is written. Secret names must match **\[A-Za-z0-9_.-\]+**.

**secret set** *name* \[*value* | **\-\-stdin**\]
:   Create or replace a secret. If no *value* is given, or **\-\-stdin** is used, the value is read from standard input (up to 64 KiB, with trailing newlines stripped). Prefer standard input: a value given on the command line is visible in shell history and in **ps**(1).

    Without **\-\-vault-file**, the secret is sent to **ulad**, which stores it in its vault. **ulad** is the only writer of the vault; there is no second copy.

    With **\-\-vault-file** *path*, **ula** writes the vault file itself. It then tries to sync the secret to a running **ulad** and asks it to reload the vault so that the DLP scrubber is rebuilt: first through the operator socket, then with **SIGHUP** if the socket cannot be reached. This mode works even when the daemon is not running, for example during provisioning.

**secret list**
:   List the names of stored secrets. Values are never printed. With **\-\-vault-file**, the names are read from that file instead of asking **ulad**.

**secret rm** *name*
:   Remove a secret, using the same daemon and vault-file logic as **secret set**. Its bindings are removed too.

**secret bind** *name* *target* **\-\-ssid** *ssid* \[**\-\-eap-domain** *domain*\]
:   Allow **ula-etc-patch** to place secret *name* only into an */etc* file matching *target* (a path or **fnmatch**(3) glob relative to */etc*, for example *NetworkManager/system-connections/Home.nmconnection*) and only into a Wi-Fi profile whose SSID is exactly *ssid* (for wpa_supplicant, the SSID of the **network={...}** block that holds the secret). A secret can have several bindings. **ula-etc-patch** refuses a secret that has no matching binding, so the assistant cannot put a stored password into a profile for a network it chose. **secret list** shows the bindings as **BIND** lines.

    For an enterprise (EAP) password or private-key passphrase, also give **\-\-eap-domain** with the RADIUS server's domain. **ula-etc-patch** then injects the secret only into a profile that verifies the server against the system CA store (**ca_cert**/**ca-cert** under */etc/ssl/certs* and similar, or **system-ca-certs=true**) and whose single **domain_suffix_match** or **domain-suffix-match** equals *domain*; without that, a rogue access point with the same SSID could collect the password.

**secret unbind** *name* \[*target*\]
:   Remove the binding of *name* for *target*, or all of its bindings when *target* is omitted.

**\-\-vault-file** *path*
:   Vault file to edit directly, for offline use while **ulad** is stopped (normally */var/lib/ula/secrets.vault*; run as **ulad** or root).

**\-\-pid** *n*
:   PID of **ulad** to signal with **SIGHUP** after a vault-file change, when the operator socket cannot be reached. By default the PID is read from *ulad.json* next to the operator socket.

### Authentication

**auth login** *provider*
:   Run an RFC 8628 OAuth 2.0 device-authorization login. This is meant for headless machines. **ula** prints *OAUTH_USER_CODE=... VERIFICATION_URI=...* to standard error. Open the URI on any device, enter the code, and **ula** polls until the login completes or 5 minutes have passed. The issued tokens are stored straight into the vault as *PROVIDER_oauth_access_token* and *PROVIDER_oauth_refresh_token* and are never printed.

    **ulad** renews the login by itself, shortly before the access token ends or when the provider refuses it, as long as the provider issued a refresh token. If the provider no longer accepts the login, the task's error says so and asks you to run this command again. Logins made with a version that did not renew them have to be made once more.

    To use the login, run **ula pref set backend oauth_device**. It uses the most recent login. A provider other than **openai**, **gemini** and **openrouter** also needs **\-\-llm-url** in **ulad**(8).

    Most providers accept only client IDs that are registered with them, so you usually need **\-\-client-id**. Providers whose token endpoint also wants a client secret, such as Google, are not supported; use an API key there.

    Built-in endpoint presets exist for **github**, **openai**, **gemini** (alias **google**), and **openrouter**. Any other provider name needs **\-\-device-url** and **\-\-token-url**.

**\-\-device-url** *url*
:   Device-authorization endpoint.

**\-\-token-url** *url*
:   Token endpoint. It must use HTTPS, except on this computer, because **ulad** sends the refresh token to it.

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
:   Every mutating Tier C helper, including */etc* patches, firmware installation, certificate or key operations, and mounting images or removable disks. This is the default; unknown values are treated as **tier_c_all**.

**tier_c_pkg**
:   Package installation only (**ula-pkg-install**, **ula-pkg-local**), and the actions that are always asked.

**auto**
:   Do not ask, except for installing packages (**ula-pkg-install install**, **ula-pkg-local**) and firmware (**ula-fw-install**), for loading and unloading kernel modules (**ula-kmod**), for repairing file systems (**ula-fsck repair**) and for copying disks and searching the copies (**ula-recover**), which always wait for approval. Use only on disposable machines.

Independently of this preference, **ask_unlisted** in the **[fetch]** section of **ula-config**(5) makes downloads from unlisted hosts wait for approval.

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

*/var/lib/ula/secrets.bind*
:   Secret bindings set with **ula secret bind** (mode 0600, owner **ulad**; one *name*, *target*, *SSID* and optional EAP *domain* per line, tab-separated). **ula-etc-patch** refuses the file if it is group- or world-writable or not owned by the vault owner or root.

*/var/lib/ula/prefs.json*
:   Persisted preferences.

*/var/lib/ula/prompt-history/TASK-ID.jsonl*
:   Prompt history of a task, if it is turned on. Only **ulad** and root can open it.

*/var/log/ula/tasks/TASK-ID/*
:   Per-task session log, audit trail, and *reproduce.sh*.

## EXIT STATUS

**0**
:   Success.

**1**
:   Error: the daemon returned an error (the HTTP status and message are printed), a task was not found, a file could not be written, or a vault file could not be read or written. For **ula doctor**: at least one check failed. Warnings and skipped checks do not change its exit status; with **\-\-json** they are counted in *warned* and *skipped*.

**2**
:   Usage error: no command, an unknown command or option, or missing or extra arguments.

**3**
:   Not allowed: the operator socket refused the connection (the user is not in **ula-operator**), or **ulad** answered 401 or 403.

**4**
:   **ulad** is not running: the operator socket does not exist or refuses connections.

## EXAMPLES

Check the installation, for example after an upgrade:

```
sudo ula doctor
```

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
ula secret bind wifi_psk NetworkManager/system-connections/Home.nmconnection --ssid 'Home Net'
```

Submit tasks from the command line:

```
ula ask --wait "diagnose hardware and summarize PCI devices"
ula ask "connect wlan0 to MyNetwork using {{ULA_SECRET:wifi_psk}}" --wait
```

Capture the task ID for later commands:

```
id=$(ula --json ask "why is the audio device missing?" | jq -r .id)
```

Check tasks by ID:

```
ula status                                  # all tasks, one per line
ula status "$id" --json | jq .state         # one task
ula logs -f "$id"                           # follow the scrubbed log until done
```

Handle an approval gate:

```
ula status | grep awaiting_approval
ula status "$id"             # read the pending action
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
ula export "$id"                            # ./<id>-bundle.tar.gz
ula export "$id" --out - | tar tzf -        # list the bundle's files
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

**ula-rescue-profile**(8), **ulad**(8), **ula-config**(5), **systemctl**(1), **jq**(1)

Online documentation: *https://redeifabbri.github.io/UserLevelAssistant/*
