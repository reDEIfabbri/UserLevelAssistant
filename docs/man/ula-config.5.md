---
title: ULA-CONFIG
section: 5
header: File Formats
footer: UserLevelAssistant
date: December 2026
---

<!-- Source of man/ula-config.5. Edit this file, then run `make man`. -->

## NAME

ula-config - configuration file of the UserLevelAssistant daemon

## SYNOPSIS

*/etc/ula/config.toml*

## DESCRIPTION

**ulad**(8) reads this file at start-up when it is given with **\-\-config** (the shipped *ulad.service* does this). Restart **ulad** after changing it.

The file uses a small subset of TOML: **key = value** lines grouped under **[section]** headers, with **#** comments. Strings are quoted, lists are written as **["a", "b"]**.

The file must be mode 0644 and owned by root. Do not put secrets in it; store them with **ula secret set** instead.

Settings are applied in this order, later ones winning: built-in defaults, this file, environment variables, command-line options of **ulad**, and finally preferences set with **ula pref set** (for **approval_policy** and **backend**).

## [daemon]

**listen_http** = "*address*"
:   Web UI and live-stream address. Default **"127.0.0.1:8420"**. Keep it on loopback.

**approval_policy** = "*policy*"
:   Which privileged actions wait for **ula approve**: **"tier_c_all"** (default), **"tier_c_pkg"** or **"auto"**. Unknown values count as **"tier_c_all"**. See **APPROVAL POLICY** in **ula**(1).

## [brain]

**strict_local_llm** = *bool*
:   Only allow LLM endpoints on loopback or a private network. Also applies to models chosen in the Web UI, and turns off the cloud providers that **cli_bridge** falls back to. The tool that **cli_bridge** runs is not checked. Default **false** (always on with the **local_lan** backend).

**quota_sleep_enabled** = *bool*
:   Pause rate-limited tasks in **paused_quota** instead of failing them. Default **true**.

## [display]

**display** = "*name*"
:   X11 display of the worker desktop. Default **":99"**.

## [doc_proxy]

**offline_only** = *bool*
:   Never contact documentation sites. Default **false**; any value other than **false** counts as **true**.

The assistant's **ula-doc wiki** tool reads pages of *wiki.archlinux.org*, *wiki.debian.org*, *wiki.gentoo.org*, *docs.freebsd.org* (the FreeBSD Handbook) and *manpages.debian.org*. **ulad** fetches them over HTTPS and contacts no other host for this, whatever **[fetch]** allows. Only the page name is sent, a name that contains a vault secret is refused, and at most 30 new pages are fetched per hour. Pages are kept in */var/lib/ula/docs-offline* and fetched again after 7 days.

**ulad** also stays offline when **strict_local_llm** is on, when the **local_lan** backend is in use, and when **[fetch]** **mode** is **"off"**. With **mode** = **"allowlist"**, the sites must be listed in **allowed_hosts**. Offline, pages fetched earlier and the manuals installed on this machine still work.

## [fetch]

The worker has no network access. **ulad** downloads on its behalf in two ways:

- Package managers started by **ula-tierc-broker** use a proxy run by **ulad** on **proxy_listen**.
- The assistant's **ula-fetch** *url* tool saves a file to */var/lib/ula/workspace/downloads*.

Both follow the rules below. Only GET and HEAD requests are allowed, plus CONNECT for HTTPS. Every redirect is checked again. URLs that contain a vault secret, or text that looks like a credential, are refused; the redirect from *github.com* to its download server is searched for vault secrets only. Loopback and private addresses are refused unless the host is listed in **allowed_hosts**.

**mode** = "*mode*"
:   What may be downloaded:

    **"off"**
    :   Nothing.

    **"allowlist"**
    :   Only **allowed_hosts**. Use this to restrict downloads to a company's own mirrors.

    **"sources"**
    :   The hosts of the configured apt and pacman sources (*/etc/apt/sources.list*, *sources.list.d/*, */etc/pacman.d/mirrorlist*), plus **allowed_hosts**. This is the default.

    **"any"**
    :   Any public host.

**ask_unlisted** = *bool*
:   Only with **mode** = **"any"**. If **true**, every **ula-fetch** download from a host that is not in **allowed_hosts** waits for the operator's approval, whatever the **approval_policy**. Nothing is sent to the host before that. An approval is for one download from one host: a redirect to another unlisted host is refused, and the assistant can ask for the new address. Package managers are not affected, because installing packages always asks. Default **false**. Any value other than **true** or **false** is an error.

**allowed_hosts** = \[*hosts*\]
:   Exact host names, **"\*.example.com"** for all subdomains of *example.com* (not *example.com* itself), or IP addresses. A host listed here may also resolve to a private address, for internal mirrors. If a mirror redirects to a CDN, list the CDN too. Default **[]**.

**allowed_ports** = \[*ports*\]
:   Default **[80, 443]**.

**allow_plain_http** = *bool*
:   Allow unencrypted HTTP. Default **true**, because apt and pacman check package signatures and many mirrors use plain HTTP. Set to **false** to require HTTPS.

**max_bytes** = *n*
:   Largest single download in bytes. Default **536870912** (512 MiB).

**proxy_listen** = "*address*"
:   Proxy address. Default **"127.0.0.1:3142"**. It must be a loopback address and must match the **\-\-fetch-proxy** option in *ula-tierc-broker.service* and the port in */etc/nftables.d/90-ula-egress.nft*.

An invalid **[fetch]** section stops **ulad** from starting, so a typo cannot silently open downloads.

## [history]

An optional record of everything that was sent to the AI model, and of its complete answers, for audits. Show it with **ula prompts**. Known secrets are removed, but a password that is neither in the vault nor in a known format stays in it.

**prompts** = *bool*
:   **true** turns the record on. If an entry cannot be written, for example because the disk is full, nothing is sent and the task fails. Default **false**. The **demo** backend sends nothing, so it leaves no record.

**keep_days** = *n*
:   Delete the record of a task this many days after its last entry, from 1 to 3650. Default **30**.

**max_mb** = *n*
:   If all records together are larger than this, delete the oldest first, from 1 to 10240. Default **256**.

**ulad** cleans up when it starts and once a day, also while **prompts** is **false**. It never deletes the record of an unfinished task. An invalid value or an unknown key in this section stops **ulad** from starting, so a typo cannot silently turn the record off.

## [connect]

**enabled** = *bool*
:   **true** lets an AI app, started with **ula connect**, call the read-only helpers. What they find goes to the provider of the app. Cannot be used together with **strict_local_llm**. Default **false**.

## UNUSED KEYS

**ulad** logs a warning for every key it does not use, naming the line, for example:

```
/etc/ula/config.toml: config line 4: [daemon] operator_socket is not used by ulad (see ula-config(5))
```

The daemon still starts. Keys are only read in their own section, so **display** under **[brain]** is ignored with a warning. Older versions of the shipped file contained keys that never had an effect; delete them:

- **[daemon]** **operator_socket**, **worker_socket**, **doc_proxy_socket**: the sockets are always in the **\-\-run-dir** directory.
- **[brain]** **failover_order**: use **\-\-backend** or **ula pref set backend**.
- **[display]** **backend**, **resolution**, **cursor_name**, **ffmpeg_draw_mouse**, **pointer_kinematics**.
- **[doc_proxy]** **whitelist_domains**, **max_response_bytes**: the list of documentation sites is fixed, see **[doc_proxy]** above.

## EXAMPLES

Allow downloads only from a company's own mirrors over HTTPS:

```
[fetch]
mode = "allowlist"
allowed_hosts = ["mirror.corp.example", "*.pkg.corp.example"]
allowed_ports = [443]
allow_plain_http = false
```

Use the configured package sources plus one extra download site:

```
[fetch]
mode = "sources"
allowed_hosts = ["github.com", "release-assets.githubusercontent.com"]
```

## FILES

*/etc/ula/config.toml*
:   This file.

*/var/lib/ula/docs-offline/*
:   Documentation pages fetched for **ula-doc wiki**. May be deleted at any time.

*/var/lib/ula/prompt-history/*
:   The record of **[history]**, one file per task. Only **ulad** and root can open it.

*/var/lib/ula/prefs.json*
:   Preferences that override **approval_policy**. The chosen backend is in *backend.json*; see **ulad**(8).

## SEE ALSO

**ula**(1), **ulad**(8), **ula-tierc-broker**(8), **nft**(8)
