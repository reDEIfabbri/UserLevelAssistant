# UserLevelAssistant (`ula`) — 10-Minute Presentation & 5-Minute Live Demo

Open, Linux-native presentation and live demonstration materials for `ula`:

| File | Purpose |
| :--- | :--- |
| [`slides.html`](slides.html) | Self-contained, zero-dependency offline HTML5 presentation (10 slides, ~10 min, large projector typography, dual-screen Presenter Console) |
| [`slides.md`](slides.md) | Plain-text Markdown companion deck (Pandoc / Marp / `presenterm` / GitHub compatible) |
| [`SPEAKER_NOTES.md`](SPEAKER_NOTES.md) | Printable / tablet speaker notes cheat sheet, pacing table, and anticipated Q&A |
| [`diagrams/`](diagrams) | 5 clean, standalone, large-font SVG architecture & security diagrams |
| [`DEMO_GUIDE.md`](DEMO_GUIDE.md) | 5-minute live demonstration runbook (pre-flight, 4 beats, talking points, fallbacks) |
| [`run-demo.sh`](run-demo.sh) | Interactive Bash demo driver (`--local` zero-root/zero-Docker or `--docker` `:99` + VLC) |

---

## Presenting the Slides (~10 Minutes)

Open `slides.html` in any Linux browser (100% offline, zero external scripts or fonts):

```bash
firefox plans/presentation/slides.html
```

### Dual-Screen Presenter Mode (Recommended on Stage)
1. Open `plans/presentation/slides.html` in Firefox.
2. Press **`P`** (or click **Presenter** in the bottom bar) to open the **Presenter Console** window (current notes, live `10:00` timer with Pause/Reset, `A-`/`A+` note sizing, and Next Slide preview).
3. Drag the **Presenter Console** onto your laptop screen, move the **Slides** window onto the projector, and press **`F`** for fullscreen. *(Two-way sync works in both windows via `←`/`→`/`Space`.)*

### Keyboard Controls
- `Right Arrow` / `Space` / `PageDown` / `l` — Next slide
- `Left Arrow` / `PageUp` / `h` — Previous slide
- `Home` / `End` — First / last slide
- `P` — Open dual-screen **Presenter Console** window
- `S` or `N` — Toggle inline speaker notes drawer (single-screen rehearsal)
- `O` — Open slide overview grid
- `T` — Toggle Dark / Light theme (helpful for bright projectors)
- `F` — Toggle fullscreen
- `R` — Reset built-in `10:00` presenter timer

### Exporting to PDF or Alternative Formats
- **PDF (recommended backup)**: Open `slides.html` in Firefox -> `Ctrl+P` -> **Save to PDF** (landscape, print CSS formats 1 slide per page automatically without notes/HUD).
- **Pandoc / Reveal.js / Beamer**:
  ```bash
  pandoc plans/presentation/slides.md -t revealjs -s -o /tmp/ula-slides.html
  # or: pandoc plans/presentation/slides.md -t beamer -o /tmp/ula-slides.pdf
  ```

---

## Running the 5-Minute Live Demo

- **Offline / Zero-Root / Zero-Docker Mode (Default)**:
  ```bash
  ./plans/presentation/run-demo.sh --local
  ```
- **Full Visual Docker `:99` + VLC Mode**:
  ```bash
  make docker-up
  vlc http://127.0.0.1:8420/stream.ts &
  ./plans/presentation/run-demo.sh --docker
  ```
- **Non-Interactive Rehearsal**:
  ```bash
  ./plans/presentation/run-demo.sh --local --auto
  ```

See [DEMO_GUIDE.md](DEMO_GUIDE.md) for the minute-by-minute walkthrough and [SPEAKER_NOTES.md](SPEAKER_NOTES.md) for talking points & Q&A.
