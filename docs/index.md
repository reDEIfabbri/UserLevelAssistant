# UserLevelAssistant

UserLevelAssistant (ULA) is an AI assistant that troubleshoots and configures a Linux machine for you. You describe the problem in plain language, for example *"connect wlan0 to MyNetwork"* or *"why is the audio device missing?"*, and ULA works through it step by step. You can watch every step live.

!!! warning "Experimental software"
    ULA is pre-1.0. Run it only in a dedicated, disposable virtual machine or in the Docker sandbox, never on a machine you depend on. See [Security model](security.md) for what is and is not protected yet.

## How it works

- **You stay in control.** By default every change to the system (configuration files, packages, firmware) waits for your approval. Changes to `/etc` can be [rolled back](guide/approvals-and-rollback.md).
- **The AI never sees your secrets.** Passwords such as a Wi-Fi passphrase are kept in a vault. The AI only sees a placeholder like `{{ULA_SECRET:wifi_psk}}`; the real value is filled in at the last moment by a small root helper. See [Secrets](guide/secrets.md).
- **The AI has no network access of its own.** It runs as a separate user with all network traffic blocked. Downloads go through a proxy that you configure. See [Downloads](guide/downloads.md).
- **Everything is recorded.** Each task keeps a log with secrets removed and a replay script.
- **You can watch.** The assistant works on its own virtual desktop, which you can view in the browser or a video player. See [Watching the assistant](guide/live-view.md).

## Where to start

1. [Install ULA](getting-started/installation.md) in a virtual machine.
2. [Run your first task](getting-started/first-task.md).
3. Look up commands in the manual pages: [`ula(1)`](man/ula.1.md), [`ulad(8)`](man/ulad.8.md), [`ula-config(5)`](man/ula-config.5.md); for the two helper services, [`ula-worker(8)`](man/ula-worker.8.md) and [`ula-tierc-broker(8)`](man/ula-tierc-broker.8.md); for the rescue image, [`ula-rescue-profile(8)`](man/ula-rescue-profile.8.md).
