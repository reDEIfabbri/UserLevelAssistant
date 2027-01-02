# ULA Connect (preview)

With ULA Connect, the official app of an AI provider looks at your computer through ULA. You sign in to the app with your own subscription, so you need no API key. So far it works with **Claude Code** (Claude Pro or higher), and it can only **look**: it cannot change anything.

!!! warning "What the AI provider sees"
    What you type and what ULA finds (logs, processes, hardware, network names) goes to the provider of the app. ULA removes known secrets from its findings, but not from what you type.

!!! note "Whose terms apply"
    Claude Code is made by Anthropic and is not part of ULA. You sign in with your own account, under [Anthropic's Consumer Terms](https://www.anthropic.com/legal/consumer-terms) for Pro and Max, or the [Commercial Terms](https://www.anthropic.com/legal/commercial-terms) for Team, Enterprise and API keys. ULA shows this before the first start. It does not read or store your login.

## Turn it on

In `/etc/ula/config.toml`, as root:

```toml
[connect]
enabled = true
```

Then restart the daemon when no task is running: `sudo systemctl restart ulad`

## Install Claude Code for it

The app runs as a separate user, `ula-app`, which cannot use the programs in your home directory. Open a shell there and use [Anthropic's installer](https://code.claude.com/docs/en/setup):

```bash
ula connect shell
curl -fsSL https://claude.ai/install.sh | bash
exit
```

Your system asks for an administrator's password at each start.

## Use it

```bash
ula connect claude
```

Sign in the first time. Then ask, for example: *Which services failed since the last start, and why?*

`ula status` shows each session as a task, and `ula logs TASK-ID` shows every call.

## What the app can reach

- **ULA's read-only helpers**, and nothing else of ULA. It cannot approve anything.
- **The internet**, but not this computer's own services or your local network.
- **Its own folder**, `/var/lib/ula-app`, which also holds your login. It sees no home directories and no disks.

To sign out, use `/logout` in the app. To remove everything it stored, delete the contents of `/var/lib/ula-app` as root.

Show how the app is confined, without starting it: `ula connect --show claude`
