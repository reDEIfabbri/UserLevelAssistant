# Development

This site is for people who install and use ULA. Design documents, plans and specifications live in the source repository:

- [README](https://github.com/reDEIfabbri/UserLevelAssistant#readme): build and test commands
- [ARCHITECTURE.md](https://github.com/reDEIfabbri/UserLevelAssistant/blob/main/ARCHITECTURE.md): components, IPC and the virtual desktop
- [PRIVILEGE_TIERS.md](https://github.com/reDEIfabbri/UserLevelAssistant/blob/main/PRIVILEGE_TIERS.md): the helper programs and their sandboxing
- [plans/](https://github.com/reDEIfabbri/UserLevelAssistant/tree/main/plans): roadmap, user stories and per-program specifications

## The dashboard

The Web UI is a separate project, [ula-dashboard](https://github.com/reDEIfabbri/ula-dashboard) (SvelteKit). `ulad` embeds a build of a pinned commit from `internal/webui/dist/`, so installing ULA needs no Node.js:

```bash
make dashboard                                  # rebuild the pinned commit (DASHBOARD_REF in the Makefile)
make dashboard DASHBOARD_DIR=../ula-dashboard   # build a local checkout while developing it
```

To update it, change `DASHBOARD_REF`, run `make dashboard`, and commit the Makefile together with `internal/webui/dist/`; CI rebuilds the pinned commit and fails if the two differ.

## Nightly checks

`.github/workflows/nightly.yml` runs checks that depend on other services, so they never block a pull request. It compares the built-in models (`ProviderDefaults` and `ProviderModelBuckets` in `internal/brain/brain.go`) with OpenRouter's public list and fails when one is gone or has an end date. To run it yourself:

```bash
ULA_ONLINE_TESTS=1 go test ./internal/brain -run TestBuiltInModelsExist -count=1 -v
```

`.github/workflows/evaluation.yml` runs a few small tasks with free OpenRouter models. It turns red only when ULA breaks one of its own rules, for example when a secret reaches a model; how well the model worked is a score in the summary of the run. To test the harness itself, without a key or network:

```bash
python3 tests/eval/evaluation_test.py "$PWD/build/bin" "$PWD/build/libexec/ula"
```

## Editing this documentation

The site is built with [Zensical](https://zensical.org/) from the `docs/` folder; its settings are in `mkdocs.yml`. A new page also needs a line under `nav:` there. The manual pages are written in Markdown in `docs/man/` and converted to `man/*.1`, `*.5` and `*.8` with pandoc, so the website and `man` always show the same text.

```bash
python3 -m venv .venv && .venv/bin/pip install -r docs/requirements.txt
make man          # regenerate man/ from docs/man/ (needs pandoc)
make docs         # build the site into site/
make docs-serve   # preview at http://127.0.0.1:8000
```

Commit the regenerated `man/` files together with their sources; CI fails if they differ. Pushes to `main` publish the site to GitHub Pages.
