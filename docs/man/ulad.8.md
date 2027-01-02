---
title: ULAD
section: 8
header: System Administration
footer: UserLevelAssistant
date: December 2026
---

<!-- Source of man/ulad.8. Edit this file, then run `make man`. -->

## NAME

ulad - UserLevelAssistant control-plane daemon

## SYNOPSIS

**ulad** \[**\-\-config** *file*\] \[**\-\-backend** *name*\] \[*options*\]

## DESCRIPTION

**ulad** runs the tasks submitted with **ula**(1) or the Web UI. For each task it asks an LLM backend for the next step, runs that step as a typed helper program, scrubs every output for secrets, and records a replayable audit trail.

**ulad** does not run helpers itself. It runs as the unprivileged user **ulad** (group **ula-net**) and delegates:

- Unprivileged and capability-scoped helpers (Tier A and Tier B) to **ula-worker**, which runs as user **ula** inside a network-blocked cgroup and owns the virtual X11 display **:99**.
- Root helpers (Tier C), such as */etc* patches and package installation, to **ula-tierc-broker**, which only accepts requests from UID **ulad**, and only after the approval gate (see **APPROVAL POLICY** in **ula**(1)).

**ulad** is the only process with network access in this design. It talks to the LLM backend, serves the Web UI, and runs a download proxy for package managers and the **ula-fetch** tool (see **[fetch]** in **ula-config**(5)).

Normally **ulad** is started by systemd (*ulad.service*) as **ulad \-\-config /etc/ula/config.toml**.

## OPTIONS

Each option can also be set with the environment variable shown. A command-line option wins over the environment, and the environment wins over **ula-config**(5).

**\-\-config** *file*
:   Configuration file (**ULA_CONFIG**). Without it, built-in defaults are used. See **ula-config**(5).

**\-\-backend** *name*
:   LLM backend (**ULA_BACKEND**, default **demo**). A model chosen with **ula pref set backend** or in the Web UI overrides this, also after a restart; see */var/lib/ula/backend.json* in **FILES**.

    **demo**
    :   Built-in scripted planner. Needs no network or key; for testing.

    **http_api**
    :   Any OpenAI-compatible endpoint given with **\-\-llm-url**. The API key is the vault secret **llm_api_key**.

    **gemini**, **openai**, **openrouter**
    :   These providers, with the vault secret **gemini_api_key**, **openai_api_key** or **openrouter_api_key**. Without **\-\-llm-model** a built-in model is used; if it is unavailable, **gemini** and **openrouter** try another one of the same provider.

        **openrouter** uses paid models unless the chosen model's name ends in **:free**, for example *~z-ai/glm-latest:free*. It never changes from a paid model to a free one by itself, because providers of free models may keep prompts or train on them. Do not use free models on a machine whose logs and settings are confidential.

    **local_lan**
    :   A model server on loopback or the local network. Implies **\-\-strict-local-llm**.

    **oauth_device**
    :   A provider logged in with **ula auth login**; tokens are read from the vault and renewed before they end. What the renewal needs besides the tokens (token endpoint, client ID, end of the token) is in *oauth-sessions.json* next to the vault.

    **cli_bridge**
    :   An external LLM command-line tool.

**\-\-llm-url** *url*
:   Base URL of the OpenAI-compatible API (**ULA_LLM_URL**).

**\-\-llm-model** *name*
:   Model name (**ULA_LLM_MODEL**, default **default**).

**\-\-llm-key** *key*
:   API key (**ULA_LLM_KEY**). Kept in memory only and registered with the DLP scrubber; it is not written to the vault. Prefer storing the key with **ula secret set llm_api_key**, because command lines are visible in **ps**(1).

**\-\-strict-local-llm**
:   Refuse LLM endpoints that are not on loopback or a private (RFC 1918) network (**ULA_STRICT_LOCAL_LLM**).

**\-\-quota-sleep**
:   When the provider keeps answering "429 Too Many Requests", put the task into **paused_quota** and resume it later instead of failing it (**ULA_QUOTA_SLEEP**, default on). Use **\-\-quota-sleep=false** to turn it off.

**\-\-quota-short-max** *duration*
:   Longest inline back-off for a rate-limited request before the task is paused (default **15s**).

**\-\-listen** *address*
:   Web UI and live-stream address (**ULA_WEB_ADDR**, default **127.0.0.1:8420**). Keep it on loopback; use an SSH tunnel for remote access.

**\-\-web-token-file** *file*
:   Where the Web UI operator token is kept (**ULA_WEB_TOKEN_FILE**, default *RUN-DIR/webui.token*). **ula token** prints it.

**\-\-disable-web-auth**
:   Turn off the Web UI token check. For throwaway test setups only.

**\-\-display** *name*
:   X11 display of the worker desktop (**DISPLAY**, default **:99**).

**\-\-doc-offline**
:   Never contact documentation sites for **ula-doc wiki** (**ULA_DOC_OFFLINE**). See **[doc_proxy]** in **ula-config**(5).

**\-\-run-dir** *dir*
:   Directory for sockets and runtime files (**ULA_RUN_DIR**, default */run/ula*).

**\-\-state-dir** *dir*
:   Persistent state: vault, preferences, task state, downloads (**ULA_STATE_DIR**, default */var/lib/ula*).

**\-\-log-dir** *dir*
:   Task logs and replay scripts (**ULA_LOG_DIR**, default */var/log/ula*).

**\-\-libexec-dir** *dir*
:   Directory of the helper programs (**ULA_LIBEXEC_DIR**, default */usr/local/libexec/ula*).

**\-\-etc-root** *dir*
:   Root of the configuration tree that Tier C helpers snapshot and patch (**ULA_TEST_ETC_ROOT**, default */etc*). Only change it for tests.

**\-\-dmesg-sample** *file*
:   Read kernel messages from this file instead of the kernel log (**ULA_DMESG_INPUT**). For tests.

## SIGNALS

**SIGHUP**
:   Reload the vault and rebuild the DLP scrubber. A **POST** to */v1/reload* on the operator socket does the same and is what **ula secret** uses after editing a vault file directly; it falls back to **SIGHUP** when the socket cannot be reached.

**SIGTERM**, **SIGINT**
:   Stop the Web UI and stream, and shut down. Running tasks are marked **interrupted** at the next start.

## ENVIRONMENT

Besides the variables listed under **OPTIONS**:

**ULA_FETCH_PROXY_LISTEN**
:   Overrides **proxy_listen** from the **[fetch]** section.

## FILES

*/etc/ula/config.toml*
:   Configuration, see **ula-config**(5).

*/run/ula/operator.sock*
:   Operator socket for **ula**(1); group **ula-operator**.

*/run/ula/worker.sock*, */run/ula/doc-proxy.sock*
:   Sockets used by **ula-worker**.

*/run/ula/tierc.sock*
:   Socket of **ula-tierc-broker**; only UID **ulad** may connect.

*/run/ula/webui.token*
:   Web UI operator token.

*/run/ula/ulad.json*
:   PID and addresses of the running daemon.

*/run/ula/time-hint*
:   The time from the last certificate-verified HTTPS response of the LLM backend, with the boot clock at that moment. A reference for correcting a wrong system clock. Not written with an **http://** backend.

*/var/lib/ula/secrets.vault*
:   The vault (mode 0600, owner **ulad**). Plaintext, protected by file mode and user separation; not encrypted.

*/var/lib/ula/backend.json*
:   The AI model chosen with **ula pref set backend** or in the Web UI, with its address, but never a key. Where the choice used **\-\-llm-url** or **\-\-llm-model**, their current value counts. If the choice cannot be used any more, for example because **strict_local_llm** was turned on, tasks fail with the reason until you choose again; **ulad** does not use another backend instead. Delete the file and restart **ulad** to go back to **\-\-backend**.

*/var/lib/ula/prompt-history/*
:   What was sent to the AI model and its answers, if **[history]** in **ula-config**(5) turns this on (folder mode 0700, owner **ulad**).

*/var/lib/ula/prefs.json*
:   Preferences set with **ula pref set**.

*/var/lib/ula/workspace/downloads/*
:   Files fetched with the **ula-fetch** tool.

*/var/log/ula/tasks/TASK-ID/*
:   Session log, audit trail and *reproduce.sh* of each task.

## SEE ALSO

**ula**(1), **ula-config**(5), **ula-worker**(8), **ula-tierc-broker**(8), **systemctl**(1), **nft**(8)

Online documentation: *https://redeifabbri.github.io/UserLevelAssistant/*
