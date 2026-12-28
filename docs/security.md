# Security model

ULA lets an AI change your system, so it is built around limiting what the AI can do, rather than trusting it.

## The pieces

| Program | Runs as | Job |
| :--- | :--- | :--- |
| `ulad` | user `ulad` | Talks to the LLM, keeps the vault, scrubs output, serves the Web UI, decides what needs approval |
| `ula-worker` | user `ula`, network blocked | Runs the unprivileged tools and owns the virtual desktop |
| `ula-tierc-broker` | root | Runs the few root tools, only for `ulad` and only after approval |
| `ula` | you (`ula-operator` group) | Command-line client |

The AI's tools run as `ula`. That user has no `sudo`, cannot reach the operator socket (so it cannot approve its own actions), cannot read the vault, and has no network access apart from the local connections it needs.

## What is protected

- **Secrets** are replaced by handles everywhere the AI or a log could see them. See [Secrets](guide/secrets.md).
- **Root actions** are limited to a short list of tools and files, and wait for approval by default. See [What the assistant may change](guide/allowing-system-changes.md).
- **Network access** is limited to downloads through a filtered proxy and pages from five documentation sites, both fetched by the daemon. See [Downloads](guide/downloads.md).
- **The Web UI and stream** listen on loopback only and require the operator token.

## Known limits

- ULA is experimental. Use a disposable virtual machine.
- The vault is protected by file permissions, not encryption.
- An approved package installation runs the package's install scripts as root. They run without network access, but they can still change the system. Approve packages only from repositories you trust.
- The AI sees everything on its desktop and in the tool output. Do not leave unrelated private data where it can be read.
- Wiki pages, downloaded files and program output can contain text written to mislead the AI. Read what an approval request will do before you approve it.
- Anyone in `ula-operator` effectively has administrative access.

The full list of open issues is in [`SECURITY.md`](https://github.com/reDEIfabbri/UserLevelAssistant/blob/main/.github/SECURITY.md), which also explains how to report a vulnerability.
