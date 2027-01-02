# System Specification: Rescue Image Editions (Home and Pro)

> **Scope**: Two editions of the Debian rescue image, and what Home needs from the dashboard: a network page and the AI app in the browser. **Status (T86):** proposal. Home depends on ULA Connect (T85, `ula_connect.md`).

---

## 1. Purpose

One image cannot suit both groups. Someone with little technical knowledge and a basic AI subscription needs a screen that explains itself. An administrator wants a console, prepared settings and a small system.

| | **Home** | **Pro** |
| :--- | :--- | :--- |
| For | Private users with an AI subscription | IT companies, home labs, server rooms |
| At the start | The dashboard, full screen | The text console, as now |
| Network | Chosen in the dashboard (section 3) | Cable, `nmtui` or a profile, as now |
| AI | The provider's app in the dashboard (section 4), or an API key | Profile: API key or own server |
| Profiles | Yes, the same | Yes |
| Dashboard | Always | On request, as now |
| Memory | About 3 GB, to be measured | 512 MB for the console |

What holds today holds for both: no disk is touched without approval, nothing can be reached from the network, nothing is kept after a restart, and no image contains credentials unless its owner builds them in.

## 2. One build

`make iso-debian` builds Pro, as now. `make iso-debian EDITION=home` builds Home. The file names contain the edition.

Home is Pro **plus** one directory, `deploy/iso/debian-live/editions/home/`, with an autostart unit, one polkit rule and two settings. No file exists in two versions, so a fix reaches both. CI checks both file lists, and the boot test runs for both.

On a computer with too little memory, Home explains this and falls back to the console.

## 3. Network page

The dashboard lists the Wi-Fi networks with their strength. The user picks one and types the password. A cable works by itself, as now.

- **Who does it:** `ulad`, through NetworkManager, for a request with the operator's token. It is **not** a helper: the AI can neither start it nor see the password.
- **Permission:** a polkit rule for the user `ulad`, for three NetworkManager actions: `network-control`, `wifi.scan` and `settings.modify.system`. Measured in the rescue image on 2027-01-02: without the rule NetworkManager asks for an administrator, with it `ulad` can add a Wi-Fi network.
- **Only in the Home image.** The installer never installs the rule. `settings.modify.system` allows a change to *every* connection, and on an installed system that is too much.
- **The password** goes to NetworkManager through D-Bus or standard input, never on a command line. It is not logged, and it is added to the secret filter.
- **Not supported at first:** company Wi-Fi with user names (use a profile), and networks with a login page, as in hotels: the browser of the image opens no other websites. A phone that shares its connection by USB works.

## 4. The AI app in the dashboard

A page shows the app's own terminal. The app is unchanged, and the user signs in with the app's own login.

```text
Browser ── token ── ulad ── /run/ula/connect-term.sock ── systemd ── app, as ula-app, closed off
                                                                      └── connect.sock ── ulad
```

- **Starting it:** a systemd socket unit that only `ulad` can open. For each connection, systemd starts the app in the closed-off area of ULA Connect. The options are the same as of `ula connect`, in a unit file instead of a command line, from one source.
- **No password prompt, no setuid program, no new root service.** `ulad` gets no further right: it can start this one unit, not choose what runs in it.
- **In the browser:** [xterm.js](https://xtermjs.org/), a **new dependency** of the dashboard. Events from `ulad` to the browser and ordinary requests back, so no WebSocket library is needed in Go.
- **Off by default** outside the Home image: `[connect] terminal = true`.

Measured in the rescue image on 2027-01-02 (4 GB of memory):

| Check | Result |
| :--- | :--- |
| `ulad` connects | A terminal as `ula-app`, without home directories and disks |
| `ula` or `ula-app` connects | Refused |
| Claude Code through it | Its start screen appears; the process needs about 130 MB |
| Claude Code installed | 312 MB, in memory because nothing is written to a disk |
| Memory in use with it, without the browser | About 810 MB. The browser needs about 550 MB more |

Rules:

- **Keystrokes pass through `ulad`**, the sign-in code included. `ulad` copies the bytes and never records, logs or reads them. Whether that is "not touching the credentials" in the sense of Anthropic's rules has to be confirmed before a release.
- **What the terminal shows is not trusted.** It is shown only inside the terminal. Links are not opened, and the app cannot use the clipboard, change the page or its title.
- **Approvals stay outside.** They appear in the dashboard around the terminal, never in it, so the app cannot imitate one convincingly. The app cannot reach the dashboard.
- One terminal at a time. Closing the page ends the app after one minute.

## 5. First start of Home

1. Language and keyboard.
2. Network, if no cable is connected.
3. "How do you want to use AI?": **Claude** (Pro or higher), **API key**, or **without AI** (demo and tools).
4. The app is downloaded from its provider: about 300 MB, with a progress bar. It may not be shipped in the image.
5. Sign in. The page also shows the address as a QR code for a phone. The code the provider shows afterwards is typed into the terminal.
6. What the AI provider will see, in two sentences, and a field for the question.

Steps 4 and 5 are needed after **every** restart, because nothing is kept. An encrypted profile could carry the login later; that needs its own look at the providers' rules.

**Antigravity** has a free tier and would suit Home best. It can be added once ULA Connect supports it.

## 6. Decisions for the operator

1. **Two editions from one build**, Pro being today's image. Recommended.
2. **The polkit rule for `ulad`**, in the Home image only. Recommended.
3. **The app's terminal in the dashboard**, with xterm.js as a new dependency. Recommended; off by default on installed systems.
4. **Sign-in with a phone** (QR code), or open the provider's sign-in pages in the image's browser as well? The phone is recommended: the browser stays closed to all other websites. But the code has to be typed by hand.

## 7. Order of work

1. ULA Connect (T85) is tested and accepted.
2. Terminal page: unit, `ulad`, dashboard. Useful on installed systems too.
3. Network page.
4. The Home edition, its first start and its boot test.

Each is a task of its own.
