# System Specification: Prompt History

> **Scope**: An optional, complete record of what `ulad` sent to an AI model and what came back, for audits. **Status (T64):** built as agreed with the operator on 2027-01-02.

---

## 1. Purpose

`audit.jsonl` already records what ULA **did**: each step, its arguments, its result and each approval. It does not show what the model **was told** or its full answer. An audit may need both, for example: "Which data left this computer?" and "Why did the assistant want to change this file?"

The history is **off by default**. Nobody needs it to use ULA, and it is one more place with details about the computer and the people who use it.

## 2. Settings

In `/etc/ula/config.toml`, which only root can change. A change needs a restart of `ulad`.

```toml
[history]
# Keep the complete prompts and answers of the AI model (secrets removed).
prompts = false
# Delete the history of a task this many days after its last entry (1 to 3650).
keep_days = 30
# Above this size in total, delete the oldest tasks first (1 to 10240).
max_mb = 256
```

- An invalid value or an unknown key in this section stops `ulad` at the start, as for `ask_unlisted`. A typo must not silently turn an audit record off.
- There is no `ula pref` for it: an operator without root cannot turn off a record that an administrator wants.
- `ula status` and the journal say at the start whether the history is on.

## 3. What is recorded

One file per task, one JSON object per line. Each attempt has two entries: `request`, written **before** it is sent, and `answer`, written after it. So a crash or a timeout still leaves a trace of what was sent.

| Field | Entry | Content |
| :--- | :--- | :--- |
| `v`, `ts`, `type`, `task_id`, `step` | both | Version 1, time (UTC), `request` or `answer`, and the same step number as in `audit.jsonl` |
| `attempt` | both | Counts the attempts of the task; joins the two entries. A second model after a failure is an attempt of its own; a repeat with a renewed login token is not |
| `backend`, `model`, `host` | `request` | For example `http_api`, the model name and `openrouter.ai`. For `cli_bridge`: `program`, the name of the program, instead of `model` and `host` |
| `messages` | `request` | Exactly the messages that were sent, after the secret filter |
| `status`, `duration_ms` | `answer` | HTTP status or exit code, and the time it took |
| `host` | `answer` | Only if a redirect led to another host, which then received the messages too |
| `text` | `answer` | The raw text of the model, after the secret filter, also if it was not usable. At most 1 MiB, which is the limit for an answer; `cut` marks a shortened one |
| `error` | `answer` | Why there is no usable answer |

**Never recorded:** API keys, login tokens, request headers, the query part of an address, and the environment or arguments of a CLI program. The `demo` backend sends nothing, so it leaves no entries.

Approvals, results and the operator's reasons stay in `audit.jsonl`; the step number links the two.

## 4. Where, and who can read it

`/var/lib/ula/prompt-history/<task-id>.jsonl`: folder `0700 ulad`, files `0600 ulad`.

**Not in `/var/log/ula/tasks/<task-id>/`.** The group `ula` can read that folder, so the AI's own worker could read the history of every other task, and text in old prompts could influence a new one. No helper gets access to the new folder.

Operators (group `ula-operator`) read it through `ulad`, as they already do with the logs of all tasks:

| Command | Effect |
| :--- | :--- |
| `ula prompts TASK-ID` | Prints the history of a task in readable form; `--json` prints the entries |
| `ula export --with-prompts TASK-ID` | Adds it to the support bundle as `prompts.jsonl` |

Without the option, `ula export` leaves the history out and says so. Bundles are made for sharing, and complete prompts contain much more about the computer than the log of the steps.

There is no command to delete entries: `ulad` deletes them by age and size, and root can delete files. The dashboard does not show the history at first.

## 5. Secrets

1. The request entry is written from the same text that is sent, so the filter cannot differ between the two.
2. Answers pass the filter before they are turned into JSON. Otherwise a secret with a quotation mark or line break would be escaped and not match.
3. Printing and exporting filter again. That also covers secrets that were stored in the vault after the entry was written.

**Limit:** the filter knows the secrets in the vault and common key formats. A password that is in neither stays in the history, as it was also sent to the model. So the history needs the same care as a backup.

## 6. Failures

- **If an entry cannot be written** (disk full, wrong permissions), nothing is sent, no other model is tried, and the task fails with the reason. If the answer cannot be written, the task fails as well, before the answer is used. A record with silent gaps is useless for an audit. Without the history, tasks run as now.
- A broken last line, after a power cut, is skipped when reading and reported.
- The file is synced to the disk after each `request` entry.

## 7. Cleaning up

At the start of `ulad` and once a day: first tasks past `keep_days`, then the oldest until the total is below `max_mb`. Tasks that are not finished are never deleted, so the total can be above the limit for a while. Each clean-up writes one line to the journal with the number of deleted tasks.

After `prompts = false`, nothing new is recorded, and what exists is still deleted by age.

Size: a request with its answer was about 8 KB on average in an evaluation run (10 KB at most, with short outputs), and a task has at most 12 steps. About 5,000 such tasks with 6 requests each fit into 256 MB.

## 8. Not included

- **Proof against tampering.** Root and `ulad` can change the files. Who needs proof should copy the files to another system.
- Encryption of its own. The vault is not encrypted either; use disk encryption.
- A record of what a provider does with the prompts.

## 9. Changes

| Part | Change |
| :--- | :--- |
| `internal/history/` (new) | Writing, reading, cleaning up |
| `internal/brain` | One hook for each attempt, in `HTTPBrain` and `CLIBridgeBrain`; not in the failover layer, which does not see the text |
| `cmd/ulad`, `cmd/ula` | Settings, `ula prompts`, `ula export --with-prompts` |
| `ula doctor` | Checks owner and mode of the folder, and reports whether the history is on |
| Rescue image | Works, but is gone after a restart like all other data |
| Documents | `ula-config(5)`, `ula(1)`, `ulad(8)`, a guide page, `ARCHITECTURE.md` |

## 10. Tests

1. Off: no folder, no entry. An invalid value: `ulad` does not start.
2. A planted vault secret (also one with a quotation mark and a line break), a private key and an API key in a tool output and in an answer: none of them is in the file, the output of `ula prompts` or the bundle.
3. The recorded messages are equal to what a fake server received, for a normal answer, HTTP 429, a timeout, a second model and a CLI program. No header or token is in the file.
4. A folder that cannot be written: the fake server receives nothing, and the task fails with the reason.
5. Cleaning up by age and by size; an unfinished task stays.
6. In the VM: `UID ula` can neither list nor read the folder, directly or with any helper; an operator can with `ula prompts`, another user cannot.
