---
title: ULA-WORKER
section: 8
header: System Administration
footer: UserLevelAssistant
date: December 2026
---

<!-- Source of man/ula-worker.8. Edit this file, then run `make man`. -->

## NAME

ula-worker - unprivileged helper runner and virtual display of UserLevelAssistant

## SYNOPSIS

**ula-worker** \[**\-\-sock** *path*\] \[**\-\-libexec-dir** *dir*\] \[**\-\-x11-run-dir** *dir*\] \[**\-\-x11-session** *script*\]

## DESCRIPTION

**ula-worker** runs the steps that **ulad**(8) plans for a task. It runs as the user **ula** inside *ula-worker.slice*, where the egress firewall drops all network traffic except to the **ulad** download proxy (see **[fetch]** in **ula-config**(5)).

The worker asks **ulad** for the next job over *worker.sock*, runs the named helper from **\-\-libexec-dir**, and sends back its output and exit code. **ulad** scrubs secrets from the output before anything else sees it. The worker never talks to the LLM backend and cannot reach the operator socket, the vault or the Tier C broker.

Only a fixed list of helpers can be run: the read-only diagnostics (**ula-see**, **ula-hw-probe**, **ula-dmesg**, **ula-smart-diag**, **ula-fs-diag**, **ula-proc-diag**, **ula-dmi-acpi**, **ula-crash-irq-diag**, **ula-journal**, **ula-net-diag**, **ula-pkg-verify**, **ula-sec-audit**, **ula-aur**, **ula-stress**, ...), the GUI helpers (**ula-gui**, **ula-launch**, **ula-uinput**) and a few capability-scoped helpers (**ula-net-ctl**, **ula-svc**, **ula-power-thermal**, **ula-usb-ctl**, ...). A request for any other name, or for a path, is answered with **POLICY_DENY** and exit code 3. Root helpers (Tier C) are not run here with privileges; **ulad** sends them to **ula-tierc-broker**(8) after approval.

Before each helper starts, **LD_PRELOAD**, **LD_LIBRARY_PATH** and **ULA_VAULT_PATH** are removed from its environment. A helper is killed after its time limit: 20 seconds unless the job asks for more, at most 600.

With **\-\-x11-session**, the worker starts the virtual desktop (Xvfb on **:99** with i3, tmux and optionally x11vnc) on start-up and stops it on exit. Each finished step is echoed into the desktop's tmux pane, so a person watching the stream sees what ran. The worker checks every few seconds who may connect to the desktop. If anyone but its own user could connect without the cookie, for example after **xhost +**, it stops the desktop and writes the reason to the journal; helpers that need no display keep working.

Normally **ula-worker** is started by systemd (*ula-worker.service*), which first loads the egress firewall and refuses to start the worker if that fails.

## OPTIONS

**\-\-sock** *path*
:   The worker socket of **ulad** (**ULA_WORKER_SOCK**, default */run/ula/worker.sock*).

**\-\-libexec-dir** *dir*
:   Directory of the helper programs (**ULA_LIBEXEC_DIR**, default */usr/local/libexec/ula*).

**\-\-x11-run-dir** *dir*
:   Directory for the X11 authority file, the tmux socket and the VNC password (**ULA_RUN_DIR**, default */run/ula/x11*).

**\-\-x11-session** *script*
:   Start and stop the virtual desktop with this script (**ULA_X11_SESSION**). Without it, the worker expects the display to be managed elsewhere.

## ENVIRONMENT

Besides the variables above, *ula-worker.service* sets these for the desktop script:

**ULA_ENABLE_VNC=1**
:   Also start x11vnc on 127.0.0.1:5900. Its password is in */run/ula/x11/vnc.passwd*, readable by the **ula-operator** group.

**ULA_LAUNCH_DEMO_TERM=1**
:   Open a terminal showing the step log on the desktop.

## SIGNALS

**SIGTERM**, **SIGINT**
:   Finish the current poll, stop the desktop and exit.

## FILES

*/run/ula/worker.sock*
:   Job socket, owned by **ulad**.

*/run/ula/x11/*
:   Display authority, tmux socket, VNC password and logs of the virtual desktop.

*/etc/nftables.d/90-ula-egress.nft*
:   Egress rules for *ula-worker.slice*.

## SEE ALSO

**ula**(1), **ula-config**(5), **ulad**(8), **ula-tierc-broker**(8)
