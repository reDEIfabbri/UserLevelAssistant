# System Specification: ULA Connect

> **Scope**: The official app of an AI provider, signed in by the user with their own subscription, looks at the computer through ULA's helpers. **Status (T85):** proposal with a read-only prototype, off by default. Section 9 lists what the operator has to decide.

---

## 1. Purpose

ULA's own loop needs an API key or a local model. Many people have neither, only a basic AI subscription, and the providers do not let other programs use those subscriptions ([subscription logins](subscription_logins.md)).

ULA Connect turns the direction around. The provider's app stays in charge, unchanged and with its own login. ULA is its plugin: an [MCP](https://modelcontextprotocol.io) server that offers the helpers as tools.

| | ULA (own loop) | ULA Connect |
| :--- | :--- | :--- |
| Who talks to the model | `ulad` | The provider's app |
| Paid with | API key, or a local model | The user's subscription |
| Who decides the next step | `ulad`, from the model's answer | The app |
| Who decides what is **allowed** | `ulad` | `ulad` |
| Secret filter | Everything that is sent | What the helpers return, **not** what the user types |

## 2. What the providers allow

Read on 2027-01-02 from the providers' own pages. A careful reading, not legal advice; read them again before a release.

| App | In the prototype | Why |
| :--- | :--- | :--- |
| **Claude Code** | Yes | [Anthropic](https://code.claude.com/docs/en/legal-and-compliance) lets end users sign in to the unmodified Claude Code with their own plan, also where another product hosts it. That product must accept the Commercial Terms, must not change or restrict the login methods, must not touch the credentials, and must not use Anthropic's names or logos as its own. Needs Pro or higher |
| **Antigravity** (`agy`) | Not yet | [Google's terms](https://antigravity.google/terms) permit the unmodified app with MCP servers, and there is a free tier. Its settings for switching off its own tools still have to be tested |
| **Codex** | No | It supports MCP, but OpenAI's rules for running it inside another product are not clear to us |

Ruled out:

- **A browser that reads the answers of a chat page.** OpenAI forbids automatic extraction of output, and Anthropic forbids access by bots without an API key.
- **Gemini Gems.** They have no interface for programs.

**Who accepts what:** the publisher of ULA accepts the Commercial Terms. A user agrees with Anthropic only, for their own account: the Consumer Terms with Pro or Max, the Commercial Terms with Team, Enterprise or an API key. `ula connect claude` says so once before the first start, and waits for Enter. Anthropic's page does not say whether a free program that only starts a Claude Code installed by the user is "running Claude Code in your products"; we act as if it were.

So ULA never sees, stores or renews a login, never changes the app, and does not ship it. The user gets the app from its provider.

## 3. A user of its own: `ula-app`

The app runs as `ula-app`, which has no other purpose, no password, no shell and no other groups.

It cannot be `ula`: that user has no internet access, and may start the helpers directly, past `ulad`. It should not be the operator either: an app that runs as the operator could read their files and run `ula approve`.

`ula connect APP` starts it as a temporary systemd unit. systemd asks for an administrator's password through polkit. ULA gets no new setuid program and no new root service for it.

| | In the closed-off area |
| :--- | :--- |
| **Files** | An empty root directory with `/usr` and `/opt`, a few files of `/etc` (names, certificates, libraries), all read-only. Only `/var/lib/ula-app` is writable. No home directories, disks, logs or other configuration |
| **ULA** | Only `/run/ula/connect/connect.sock`. Not the sockets of operators, the worker or the broker |
| **Rights** | No capabilities, `no_new_privs` (so no `sudo`), no namespaces, a system call filter, other users' processes hidden, at most 4 GB of memory and 512 tasks |
| **Network** | Ports 80 and 443 on the internet, and DNS. Not this computer, not private networks ([`91-ula-connect.nft`](../../../configs/91-ula-connect.nft)) |

The firewall rules are loaded before each start. If that fails, the app does not start.

Claude Code is started with its own shell and file tools switched off and with no MCP server except ULA. That only keeps the answers clear. The protection is the closed-off area, because the app controls its own options.

## 4. The path of a call

```text
Claude Code ── stdio, MCP ── ula mcp ── connect.sock ── ulad ── worker.sock ── ula-worker ── helper
└──────────── user ula-app ─────────┘                └ checks, filters, records
```

- `ula mcp` only translates. It belongs to the app, so nothing is decided there.
- `ulad` accepts `ula-app` on `connect.sock` (`SO_PEERCRED`; also root, as on its other sockets).
- Only calls that `helpers.ReadOnly` lists run ([`reads.go`](../../../internal/helpers/reads.go)). "Does not ask" is not enough: `ula-svc restart` never asks, but changes something. Nothing of Tier C, no desktop, no downloads.
- Results pass the secret filter and the usual shortening.
- If a result cannot be recorded, the app does not get it.
- Limits: 4 sessions, 300 calls per session, 32 arguments of 1024 characters, and a session ends after 30 minutes without a call.

A session is an ordinary task, from its first call to the end of the app. `ula status`, `ula logs`, `ula export` and the dashboard show it, refused calls included.

## 5. Settings

```toml
[connect]
enabled = false
```

Only root can change it. ULA does not start with `strict_local_llm = true` and `enabled = true` together, because the findings go to a provider.

## 6. What it does not protect

- **What the user types** goes to the provider unfiltered, and the conversation is not in ULA's prompt history.
- **What the helpers find** goes to the provider: logs, process names, hardware, network names. The filter removes known secrets only.
- The app has internet access, so a manipulated app or answer could send those findings elsewhere.
- The area shares the kernel and the network stack with the computer. It is weaker than a virtual machine. Abstract Unix sockets, such as that of an X server, are visible; they have their own access control.
- The firewall blocks private address ranges. Neighbours with public IPv6 addresses stay reachable on ports 80 and 443.

## 7. Later

1. **Changes, with approval.** A call that needs approval waits as in ULA's own tasks, and the user approves it with `ula approve` or in the dashboard, which the app cannot reach.
2. **Antigravity**, for people without any paid plan.
3. **An easier start**, without a terminal and a password each time.
4. **Finding and installing the app** from the provider, in one step. [OpenBot](https://github.com/openbot-hub/openbot) does this well, and shows several apps in one simple window. Its agents run as the user with full access by default; ours do not. Its README says that it is not free software, so none of its code may be copied.

## 8. Two editions of the rescue image

Proposed by the operator. Task T86; not part of the prototype.

| | **Home** | **Pro** |
| :--- | :--- | :--- |
| For | People with a basic subscription and little technical knowledge | IT companies, home labs, server rooms |
| At the start | The dashboard, full screen | The text console, as now |
| Network | Chosen in the dashboard: list of Wi-Fi networks, password | Profile, `nmtui` |
| AI | ULA Connect, or an API key | Profile: API key or own server |
| Memory | More: a browser and an app | 512 MB is enough |

Both should come from one build with one switch, so that fixes reach both. To solve first:

- The dashboard has no network page. Connecting needs a helper that takes the password without showing it to the AI.
- The app may not be shipped in the image, so it is downloaded at each start (about 300 MB for Claude Code).
- The browser of the image blocks other websites, so the user signs in to the app with a phone or another computer.
- Nothing is kept after a restart, the login included.

## 9. Decisions of the operator (2027-01-02)

1. **The new user `ula-app`** and its firewall rules, as in section 3: yes.
2. **Anthropic's Commercial Terms**: read and accepted for publishing ULA with this feature.
3. **Two editions** of the rescue image, from one build: yes, see [rescue_editions.md](rescue_editions.md).

Still open: changes with approval, as a task of its own. Until then it is read-only.

## 10. Verification

- Go tests: the list of read-only calls, sessions, limits, refused calls, the MCP messages, the confinement options.
- `tests/security_boundary_test.sh`: the firewall rules and the options of the unit.
- In a VM, on a real installation: see the table in the pull request. Signing in, and so a real conversation, can only be tested by someone with a subscription.
