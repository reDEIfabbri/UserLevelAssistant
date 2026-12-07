#!/usr/bin/env python3
"""Interactive Workstation Control Panel for UserLevelAssistant Display :99.

Renders live system badges, 5 accessible widgets (#1..#5), a mouse-kinematics
trail + click-ripple canvas, and an event log. Publishes real root coordinates
into $ULA_SEE_CACHE so ula-see and ula-gui drive real X11 clicks onto this window.
"""

import os
import sys
import time
import tkinter as tk


class WorkstationPanel:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("ULA Workstation Control Panel (:99)")
        self.root.configure(bg="#0f1419")
        self.root.geometry("620x660+650+10")

        self.run_dir = os.environ.get("ULA_RUN_DIR", "/run/ula")
        self.cache_path = os.environ.get("ULA_SEE_CACHE", os.path.join(self.run_dir, "ula-see-cache.json"))
        self.events_path = os.environ.get("ULA_PANEL_EVENTS", os.path.join(self.run_dir, "panel-events.log"))
        self.trail_pts = []

        self._build_ui()
        self.root.bind("<Configure>", lambda _ev: self.root.after(80, self.write_widget_cache))
        self.root.bind_all("<Motion>", self.on_global_motion)
        self.root.after(250, self.write_widget_cache)
        self.root.after(1000, self.write_widget_cache)
        self.log_event("Panel initialized on display " + os.environ.get("DISPLAY", ":99"))

    def _build_ui(self) -> None:
        hdr = tk.Label(
            self.root,
            text="UserLevelAssistant (:99) Live GUI Target",
            font=("Monospace", 12, "bold"),
            fg="#58a6ff",
            bg="#0f1419",
            pady=6,
        )
        hdr.pack(fill=tk.X, padx=10)

        # Status badges
        badge_frame = tk.Frame(self.root, bg="#161b22", bd=1, relief=tk.SOLID)
        badge_frame.pack(fill=tk.X, padx=10, pady=4)

        self.badge_audio = tk.Label(badge_frame, text="Audio: PipeWire", fg="#e6edf3", bg="#1f6feb", padx=8, pady=3, font=("Monospace", 9))
        self.badge_fw = tk.Label(badge_frame, text="Firewall: nftables", fg="#e6edf3", bg="#1f6feb", padx=8, pady=3, font=("Monospace", 9))
        self.badge_cfg = tk.Label(badge_frame, text="Config: Staged", fg="#e6edf3", bg="#6e7681", padx=8, pady=3, font=("Monospace", 9))
        self.badge_audio.pack(side=tk.LEFT, padx=6, pady=6)
        self.badge_fw.pack(side=tk.LEFT, padx=6, pady=6)
        self.badge_cfg.pack(side=tk.LEFT, padx=6, pady=6)

        # Mouse Kinematics & Click Trace Canvas
        canvas_lbl = tk.Label(self.root, text="Mouse Kinematics & Click Trace Canvas", fg="#8b949e", bg="#0f1419", font=("Monospace", 9))
        canvas_lbl.pack(anchor=tk.W, padx=10)
        self.canvas = tk.Canvas(self.root, height=140, bg="#0d1117", highlightthickness=1, highlightbackground="#30363d")
        self.canvas.pack(fill=tk.X, padx=10, pady=4)
        self.canvas.bind("<Button-1>", self.on_canvas_click)

        # Controls card (#1..#5)
        ctrl = tk.Frame(self.root, bg="#161b22", bd=1, relief=tk.SOLID, padx=10, pady=10)
        ctrl.pack(fill=tk.X, padx=10, pady=6)

        tk.Label(ctrl, text="Wi-Fi Passphrase (#2 masked secret):", fg="#e6edf3", bg="#161b22", font=("Monospace", 9)).grid(row=0, column=0, sticky=tk.W, pady=(0, 4))
        self.w_pass = tk.Entry(ctrl, show="*", width=26, bg="#0d1117", fg="#e6edf3", insertbackground="#58a6ff", font=("Monospace", 10))
        self.w_pass.insert(0, "placeholder")
        self.w_pass.grid(row=0, column=1, sticky=tk.W, padx=6, pady=(0, 4))

        self.w_apply = tk.Button(ctrl, text="[#1] Apply", command=lambda: self.on_widget(1, "Apply"), bg="#238636", fg="#ffffff", activebackground="#2ea043", font=("Monospace", 9, "bold"), width=22, pady=5)
        self.w_apply.grid(row=1, column=0, padx=4, pady=5, sticky=tk.W)

        self.w_diag = tk.Button(ctrl, text="[#3] Run Diagnostics", command=lambda: self.on_widget(3, "Run Diagnostics"), bg="#1f6feb", fg="#ffffff", activebackground="#388bfd", font=("Monospace", 9, "bold"), width=22, pady=5)
        self.w_diag.grid(row=1, column=1, padx=4, pady=5, sticky=tk.W)

        self.w_audio = tk.Button(ctrl, text="[#4] Restart Audio PipeWire", command=lambda: self.on_widget(4, "Restart Audio PipeWire"), bg="#8957e5", fg="#ffffff", activebackground="#a371f7", font=("Monospace", 9, "bold"), width=22, pady=5)
        self.w_audio.grid(row=2, column=0, padx=4, pady=5, sticky=tk.W)

        self.w_fw = tk.Button(ctrl, text="[#5] Verify & Lock Firewall", command=lambda: self.on_widget(5, "Verify & Lock Firewall"), bg="#da3633", fg="#ffffff", activebackground="#f85149", font=("Monospace", 9, "bold"), width=22, pady=5)
        self.w_fw.grid(row=2, column=1, padx=4, pady=5, sticky=tk.W)

        # Live event log
        log_lbl = tk.Label(self.root, text="Live GUI Click & State Log", fg="#8b949e", bg="#0f1419", font=("Monospace", 9))
        log_lbl.pack(anchor=tk.W, padx=10, pady=(4, 0))
        self.event_box = tk.Listbox(self.root, bg="#0d1117", fg="#7ee787", selectbackground="#1f6feb", font=("Monospace", 9), height=11)
        self.event_box.pack(fill=tk.BOTH, expand=True, padx=10, pady=(2, 10))

    def on_global_motion(self, ev: tk.Event) -> None:
        # Map global pointer onto canvas width/height so pointer motion across any button leaves visible kinematics trail.
        cw = max(self.canvas.winfo_width(), 100)
        ch = max(self.canvas.winfo_height(), 60)
        rw = max(self.root.winfo_width(), 100)
        rh = max(self.root.winfo_height(), 100)
        rx = ev.x_root - self.root.winfo_rootx()
        ry = ev.y_root - self.root.winfo_rooty()
        cx = max(2, min(cw - 2, int((rx / rw) * cw)))
        cy = max(2, min(ch - 2, int((ry / rh) * ch)))

        self.trail_pts.append((cx, cy))
        if len(self.trail_pts) > 90:
            self.trail_pts.pop(0)

        self.canvas.delete("trail")
        if len(self.trail_pts) >= 2:
            flat = [coord for pt in self.trail_pts for coord in pt]
            self.canvas.create_line(*flat, fill="#38bdf8", width=2, smooth=True, tags="trail")
        self.canvas.create_oval(cx - 3, cy - 3, cx + 3, cy + 3, fill="#f0883e", outline="", tags="trail")

    def on_canvas_click(self, ev: tk.Event) -> None:
        self._draw_ripple(ev.x, ev.y)
        self.log_event(f"Canvas click pos=({ev.x_root},{ev.y_root})")

    def _draw_ripple(self, cx: int, cy: int) -> None:
        self.canvas.delete("ripple")
        for r in (6, 14, 22):
            self.canvas.create_oval(cx - r, cy - r, cx + r, cy + r, outline="#3fb950", width=2, tags="ripple")

    def on_widget(self, wid: int, label: str) -> None:
        cw = max(self.canvas.winfo_width(), 100)
        ch = max(self.canvas.winfo_height(), 60)
        px = self.root.winfo_pointerx() - self.root.winfo_rootx()
        py = self.root.winfo_pointery() - self.root.winfo_rooty()
        cx = max(24, min(cw - 24, int((px / max(self.root.winfo_width(), 100)) * cw)))
        cy = max(24, min(ch - 24, int((py / max(self.root.winfo_height(), 100)) * ch)))
        self._draw_ripple(cx, cy)

        if wid == 1:
            self.badge_cfg.config(text="Config: Applied (0600)", bg="#238636")
        elif wid == 4:
            self.badge_audio.config(text="Audio: Restarted (OK)", bg="#238636")
        elif wid == 5:
            self.badge_fw.config(text="Firewall: Locked (OK)", bg="#238636")

        msg = f"CLICK #{wid} {label} ptr=({self.root.winfo_pointerx()},{self.root.winfo_pointery()})"
        self.log_event(msg)
        try:
            os.makedirs(os.path.dirname(self.events_path), exist_ok=True)
            with open(self.events_path, "a", encoding="utf-8") as f:
                f.write(f"{time.strftime('%H:%M:%S')} {msg}\n")
        except OSError:
            pass

    def log_event(self, text: str) -> None:
        stamp = time.strftime("%H:%M:%S")
        self.event_box.insert(tk.END, f"[{stamp}] {text}")
        self.event_box.see(tk.END)

    def write_widget_cache(self) -> None:
        self.root.update_idletasks()
        widgets = [
            (1, "Button", "Apply", self.w_apply, 0),
            (2, "ATSPI_ROLE_PASSWORD_TEXT", "[MASKED_SECRET_FIELD]", self.w_pass, 1),
            (3, "Button", "Run Diagnostics", self.w_diag, 0),
            (4, "Button", "Restart Audio PipeWire", self.w_audio, 0),
            (5, "Button", "Verify & Lock Firewall", self.w_fw, 0),
        ]
        lines = []
        for wid, role, label, w, sens in widgets:
            x = max(0, int(w.winfo_rootx()))
            y = max(0, int(w.winfo_rooty()))
            ww = max(40, int(w.winfo_width()))
            wh = max(20, int(w.winfo_height()))
            lines.append(f'WIDGET {wid} {role} "{label}" {x} {y} {ww} {wh} {sens}\n')
        try:
            os.makedirs(os.path.dirname(self.cache_path), exist_ok=True)
            tmp = self.cache_path + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f:
                f.writelines(lines)
            os.replace(tmp, self.cache_path)
        except OSError:
            pass


def main() -> int:
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        sys.stderr.write(f"ula-x11-panel failed to open X11 display: {exc}\n")
        return 1
    WorkstationPanel(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
