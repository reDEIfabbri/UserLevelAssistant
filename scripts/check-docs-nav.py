#!/usr/bin/env python3
"""Compare the navigation in mkdocs.yml with the pages in docs/.

`zensical build --strict` stops on broken links, but not when the navigation
names a page that does not exist, and it does not mention pages that are
missing from the navigation. Exit code 1 if either happens.
"""
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent)
_, found, nav = (root / "mkdocs.yml").read_text(encoding="utf-8").partition("\nnav:\n")
if not found:
    sys.exit("check-docs-nav: no nav section in mkdocs.yml")
nav = re.split(r"^\S", nav, maxsplit=1, flags=re.M)[0]
listed = re.findall(r"^ +- (?:.*: )?(\S+\.md) *$", nav, flags=re.M)
pages = {p.relative_to(root / "docs").as_posix() for p in (root / "docs").rglob("*.md")}

problems = [f"in the navigation, but not in docs/: {p}" for p in listed if p not in pages]
problems += [f"in docs/, but not in the navigation: {p}" for p in sorted(pages - set(listed))]
problems += [f"twice in the navigation: {p}" for p in sorted({p for p in listed if listed.count(p) > 1})]
for p in problems:
    print("check-docs-nav:", p, file=sys.stderr)
sys.exit(1 if problems else 0)
