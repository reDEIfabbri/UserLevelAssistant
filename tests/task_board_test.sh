#!/usr/bin/env bash
# scripts/task with two sessions that share only a remote.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@example.invalid GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@example.invalid
export GIT_CONFIG_GLOBAL=/dev/null
PASS=0; FAIL=0
ok()   { if "${@:2}" >"$W/out" 2>&1; then echo "[PASS] $1"; PASS=$((PASS + 1)); else echo "[FAIL] $1: $(cat "$W/out")"; FAIL=$((FAIL + 1)); fi; }
no()   { if "${@:2}" >"$W/out" 2>&1; then echo "[FAIL] $1: $(cat "$W/out")"; FAIL=$((FAIL + 1)); else echo "[PASS] $1"; PASS=$((PASS + 1)); fi; }
says() { if grep -q -- "$2" "$W/out"; then echo "[PASS] $1"; PASS=$((PASS + 1)); else echo "[FAIL] $1: $(cat "$W/out")"; FAIL=$((FAIL + 1)); fi; }

git init -q --bare -b main "$W/hub"
git init -q -b main "$W/seed"; cd "$W/seed"; mkdir scripts; cp "$ROOT/scripts/task" "$ROOT/scripts/project_sync.py" scripts/
cat > TODO.md <<'T'
# Board

| ID | State | Owner | Area | Needs | After | Task |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| T01 | open | - | helper | vm | - | one |
| T02 | open | - | helper | - | - | two |
| T03 | open | - | core | - | - | three |
| T04 | open | - | docs | - | T03 | four |
| T05 | open | - | docs | operator | - | five |
T
git add -A; git commit -qm seed; git push -q "$W/hub" main
for s in a b; do git clone -q "$W/hub" "$W/$s"; done
A() { cd "$W/a"; scripts/task "$@"; }
B() { cd "$W/b"; scripts/task "$@"; }

no "a session needs a name first" A next
A init desk --has vm >/dev/null; B init laptop >/dev/null
ok "next: first task that fits the machine" A next; says "  (T01)" '^T01'
ok "next: T01 needs a VM, the laptop gets T02" B next; says "  (T02)" '^T02'
no "claim: missing equipment" B claim T01
no "claim: a person must decide" A claim T05
no "claim: an earlier task is not done" B claim T04
echo local > "$W/a/work"; echo change >> "$W/a/TODO.md"
ok "claim" A claim T01
ok "claim leaves the working tree alone" bash -c "cd '$W/a' && [ \"\$(git status --short | sort | tr -d '\n')\" = ' M TODO.md?? work' ]"
no "claim: already taken" B claim T01
no "done: not yours" B release T01
ok "next: prefers an area nobody works in" B next; says "  (T03)" '^T03'
# Both at the same moment, many times: exactly one may win.
for i in $(seq 1 6); do
    (rc=0; A claim T02 >"$W/ra" 2>&1 || rc=$?; echo $rc >"$W/ca") & (rc=0; B claim T02 >"$W/rb" 2>&1 || rc=$?; echo $rc >"$W/cb") & wait
    ok "race $i: one winner" test "$(($(cat "$W/ca") + $(cat "$W/cb")))" -eq 1
    if [ "$(cat "$W/ca")" = 0 ]; then A release T02 >/dev/null; else B release T02 >/dev/null; fi
done
# Two different tasks at the same moment: both must get through.
(rc=0; A add docs "from | desk" >"$W/ra" 2>&1 || rc=$?; echo $rc >"$W/ca") & (rc=0; B claim T03 >"$W/rb" 2>&1 || rc=$?; echo $rc >"$W/cb") & wait
ok "different changes at once both get through" test "$(cat "$W/ca")$(cat "$W/cb")" = 00
ok "an added task gets the next ID" A list; says "  (T06)" '^T06 open.*from desk'
cd "$W/b"; echo x > code; git add code; git commit -qm code
no "done: the commit is not on main yet" B "done" T03 HEAD
git -C "$W/b" pull -q --rebase origin main; git -C "$W/b" push -q origin main
git -C "$W/b" fetch -q origin
no "done: a board commit is not the work" B "done" T03 "$(git -C "$W/b" log -1 --format=%H origin/main -- TODO.md)"; says "  (says why)" 'changes only the board'
ok "done after the merge" B "done" T03 HEAD
# Work in another repository: a stand-in for gh answers how its default branch compares to the commit.
mkdir "$W/ghcmp"; printf '#!/bin/sh\n[ "$2" = repos/me/other/compare/abc1234...HEAD ] && [ -n "$GH_SAYS" ] && echo "$GH_SAYS"\n' >"$W/ghcmp/gh"; chmod +x "$W/ghcmp/gh"
other() { PATH="$W/ghcmp:$PATH" GH_SAYS="$1" B "done" T06 "$2"; }
B claim T06 >/dev/null
no "done elsewhere: not merged there yet" other diverged me/other@abc1234
no "done elsewhere: GitHub does not know it" other "" me/other@abc1234
no "done elsewhere: not a commit" other ahead me/other@main
ok "done elsewhere: merged there" other ahead me/other@abc1234
ok "  (listed)" B list --all; says "  (repository and commit)" '^T06 done.*laptop other@abc1234'
ok "the next task becomes free" B claim T04
ok "block with a reason" B block T04 "no answer"; ok "  (shown)" bash -c "cd '$W/a' && scripts/task list | grep -q '^T04 blocked laptop.*no answer'"
printf '| ID | State | Owner | Area | Needs | After | Task |\n|-|-|-|-|-|-|-|\n| T01 | doing | - | x | - | - | y |\n' > "$W/bad"
no "check: a task in work needs an owner" "$ROOT/scripts/task" check "$W/bad"
# The GitHub Project is a copy: a stand-in for gh keeps one in a file.
mkdir "$W/bin"
cat > "$W/bin/gh" <<'G'
#!/usr/bin/env python3
import json, os, sys
db = os.environ["FAKE_PROJECT"]
if os.path.exists(db + ".down"):
    sys.exit("gh: no network")
p = json.load(open(db)) if os.path.exists(db) else {"fields": {"Status": {"id": "f0", "name": "Status", "options": [{"id": "Todo", "name": "Todo"}]}}, "items": [
    {"id": "own", "content": {"__typename": "DraftIssue", "id": "own", "title": "my own card", "body": ""}, "values": {}}]}
r = json.load(sys.stdin); v = r["variables"]; out = {}
if r["query"].startswith("query"):
    nodes = [{"id": i["id"], "content": i["content"], "fieldValues": {"nodes": [dict(x, field={"name": n}) for n, x in i["values"].items()]}} for i in p["items"]]
    n = int(v["after"] or 0)  # pages of 4
    out = {"repositoryOwner": {"projectV2": {"id": "P", "fields": {"nodes": list(p["fields"].values())}, "items": {
        "pageInfo": {"hasNextPage": n + 4 < len(nodes), "endCursor": str(n + 4)}, "nodes": nodes[n:n + 4]}}}}
else:
    calls = r["query"].split("{ m", 1)[1].split(" m")
    for k, c in enumerate(calls):
        name, i = c.split(": ", 1)[1].split("(")[0], v["i%d" % k]
        item = next((x for x in p["items"] if x["id"] == i.get("itemId") or x["content"]["id"] == i.get("draftIssueId")), None)
        field = next((f for f in p["fields"].values() if f["id"] == i.get("fieldId")), None)
        if name == "createProjectV2Field":
            p["fields"][i["name"]] = {"id": "f" + i["name"], "name": i["name"]}
        elif name == "updateProjectV2Field":
            field["options"] = [{"id": "o" + o["name"], "name": o["name"]} for o in i["singleSelectOptions"]]
        elif name == "addProjectV2DraftIssue":
            new = "i%d" % len(p["items"])
            p["items"].append({"id": new, "content": {"__typename": "DraftIssue", "id": "d" + new, "title": i["title"], "body": i["body"]}, "values": {}})
            out["m%d" % k] = {"projectItem": {"id": new}}
        elif name == "updateProjectV2DraftIssue":
            item["content"].update(title=i["title"], body=i["body"])
        elif name == "clearProjectV2ItemFieldValue":
            del item["values"][field["name"]]
        elif name == "updateProjectV2ItemFieldValue":
            x = i["value"]
            item["values"][field["name"]] = {"name": x["singleSelectOptionId"][1:]} if "singleSelectOptionId" in x else x
        else:
            sys.exit("unknown mutation " + name)
        out.setdefault("m%d" % k, {})
json.dump(p, open(db, "w"))
print(json.dumps({"data": out}))
G
chmod +x "$W/bin/gh"; export PATH="$W/bin:$PATH" FAKE_PROJECT="$W/project"
sync() { cd "$W/a"; python3 scripts/project_sync.py "$@"; }
cards() { python3 -c 'import json, sys
for i in json.load(open(sys.argv[1]))["items"]:
    print(i["content"]["title"], "|", " ".join("%s=%s" % (n, *x.values()) for n, x in sorted(i["values"].items())))' "$W/project"; }
A claim T02 >/dev/null; A release T02 >/dev/null
no "project: not used unless this machine names one" test -e "$W/project"
no "project: sync without a name" sync
git -C "$W/a" config ula.project someone/2
no "project: the columns must exist" sync; says "  (says how)" 'project_sync.py --setup'
ok "project: setup and first sync" sync --setup; says "  (6 cards)" '6 cards added, 0 changed'
ok "project: a second sync changes nothing" sync; says "  (0 changed)" '0 cards added, 0 changed'
ok "project: a claim moves the card" A claim T02
ok "  (cards)" cards; says "  (column and owner)" '^T02: two | .*Owner=desk .*Status=Doing'; says "  (blocked)" '^T04: .*Status=Blocked'
says "  (other cards stay)" '^my own card | $'
A release T02 >/dev/null; ok "project: a release clears the owner" cards; says "  (no owner)" '^T02: two | Area=helper ID=T02 Priority=2 Status=Open$'
sed -i 's/"T02: two"/"T02: changed by hand"/' "$W/project"; ok "project: a hand-made change is overwritten" sync; ok "  (cards)" cards; says "  (title)" '^T02: two |'
touch "$W/project.down"
ok "project: unreachable, the claim still counts" A claim T02; says "  (warning)" 'warning: the GitHub Project was not updated: .*no network'
ok "  (claimed)" A list; says "  (T02)" '^T02 doing.*desk'
rm "$W/project.down"; ok "project: the next sync catches up" sync; says "  (1 changed)" ' 1 changed'
echo "=== Task Board Summary: PASS=$PASS FAIL=$FAIL ==="
[ "$FAIL" -eq 0 ]
