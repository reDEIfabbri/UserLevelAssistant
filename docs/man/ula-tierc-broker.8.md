---
title: ULA-TIERC-BROKER
section: 8
header: System Administration
footer: UserLevelAssistant
date: December 2026
---

<!-- Source of man/ula-tierc-broker.8. Edit this file, then run `make man`. -->

## NAME

ula-tierc-broker - runs the root helpers of UserLevelAssistant for ulad

## SYNOPSIS

**ula-tierc-broker** \[**\-\-sock** *path*\] \[**\-\-libexec-dir** *dir*\] \[**\-\-allowed-user** *user*\] \[**\-\-fetch-proxy** *url*\]

## DESCRIPTION

**ula-tierc-broker** runs the helpers that need root (Tier C): **ula-etc-snapshot**, **ula-etc-patch**, **ula-pkg-install**, **ula-pkg-local**, **ula-fw-install**, **ula-cert-op**, **ula-fsck**, **ula-kmod**, **ula-mount-ctl** and **ula-recover**. It runs as root and accepts requests only from **\-\-allowed-user** (normally **ulad**) and root. The kernel reports the caller's user (SO_PEERCRED), so the AI worker, user **ula**, has no way to reach it.

**ulad**(8) sends a job here only after the approval gate has passed (see **APPROVAL POLICY** in **ula**(1)). The broker does not check approvals itself; it relies on being reachable only by **ulad**.

Each job names one helper and its arguments. Any other name, or a path, is refused with **POLICY_DENY** and exit code 3. The helper runs in */* with a fixed environment: a standard **PATH**, **HOME=/root**, non-interactive settings for apt, and only **ULA_TASK_DIR**, **LANG** and **LC_ALL** from the request. With **\-\-fetch-proxy**, the proxy variables for apt, pacman, git and curl are added. A helper is killed after its time limit: 60 seconds unless the job asks for up to 900.

The broker runs in *ula-worker.slice*, so the egress firewall also applies to the helpers: their only way out is the **ulad** download proxy. Package install scripts do not get even that: **ula-pkg-install** downloads first and then installs without the proxy variables, in an empty network namespace.

Normally **ula-tierc-broker** is started by systemd (*ula-tierc-broker.service*) after *ula-worker.service*, which loads the firewall.

## OPTIONS

**\-\-sock** *path*
:   Socket to listen on, created with mode 0660 (default */run/ula/tierc.sock*).

**\-\-libexec-dir** *dir*
:   Directory of the helper programs (default */usr/local/libexec/ula*).

**\-\-allowed-user** *user*
:   The only user besides root that may send jobs (default **ulad**).

**\-\-fetch-proxy** *url*
:   Download proxy of **ulad**, as **http://127.0.0.1:***port*. It must be a loopback address, or the broker does not start. It must match **proxy_listen** in **[fetch]** of **ula-config**(5). Without it, package helpers have no network access.

## PROTOCOL

HTTP over the Unix socket:

```
POST /v1/exec  {"tool": "ula-etc-patch", "args": [...], "env": [...], "timeout_sec": 60}
-> 200         {"output": "...", "exit_code": 0}
```

## SIGNALS

**SIGTERM**, **SIGINT**
:   Close the socket and exit within 3 seconds.

## FILES

*/run/ula/tierc.sock*
:   Job socket.

*/usr/local/libexec/ula/*
:   Helper programs.

## SEE ALSO

**ula**(1), **ula-config**(5), **ulad**(8), **ula-worker**(8)
