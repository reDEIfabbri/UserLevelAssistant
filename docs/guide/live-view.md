# Watching the assistant

The assistant works on its own virtual desktop (display `:99`). You can watch it while a task runs.

## In the browser

Open the **Live desktop** page of the dashboard at <http://127.0.0.1:8420>; the **Overview** page shows a smaller preview. Log in with the token from `ula token`.

## In a video player

The desktop is also available as an MPEG-TS stream. Players cannot log in, so add the token to the URL:

```bash
vlc "http://127.0.0.1:8420/stream.ts?token=$(ula token)"
```

Treat this URL like a password: anyone who has it can watch the desktop.

## Over VNC

If `x11vnc` is installed, the desktop is also shared over VNC on `127.0.0.1:5900`. The password is regenerated at every start and readable by members of `ula-operator`:

```bash
cat /run/ula/x11/vnc.passwd
vncviewer 127.0.0.1:5900
```

VNC lets you use the mouse and keyboard on the assistant's desktop, which can be handy to help it along.

## From another computer

Everything listens on the local machine only. Use an SSH tunnel:

```bash
ssh -L 8420:127.0.0.1:8420 -L 5900:127.0.0.1:5900 user@vm
```
