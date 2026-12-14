# Development

This site is for people who install and use ULA. Design documents, plans and specifications live in the source repository:

- [README](https://github.com/reDEIfabbri/UserLevelAssistant#readme): build and test commands
- [ARCHITECTURE.md](https://github.com/reDEIfabbri/UserLevelAssistant/blob/main/ARCHITECTURE.md): components, IPC and the virtual desktop
- [PRIVILEGE_TIERS.md](https://github.com/reDEIfabbri/UserLevelAssistant/blob/main/PRIVILEGE_TIERS.md): the helper programs and their sandboxing
- [plans/](https://github.com/reDEIfabbri/UserLevelAssistant/tree/main/plans): roadmap, user stories and per-program specifications

## Editing this documentation

The site is built with [MkDocs](https://www.mkdocs.org/) and the Material theme from the `docs/` folder. The manual pages are written in Markdown in `docs/man/` and converted to `man/*.1`, `*.5` and `*.8` with pandoc, so the website and `man` always show the same text.

```bash
python3 -m venv .venv && .venv/bin/pip install -r docs/requirements.txt
make man          # regenerate man/ from docs/man/ (needs pandoc)
make docs         # build the site into site/
make docs-serve   # preview at http://127.0.0.1:8000
```

Commit the regenerated `man/` files together with their sources; CI fails if they differ. Pushes to `main` publish the site to GitHub Pages.
