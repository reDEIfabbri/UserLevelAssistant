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
git init -q -b main "$W/seed"; cd "$W/seed"; mkdir scripts; cp "$ROOT/scripts/task" scripts/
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
    (rc=0; A claim T02 >"$W/ra" 2>\&1 || rc=$?; echo $rc >"$W/ca") & (rc=0; B claim T02 >"$W/rb" 2>\&1 || rc=$?; echo $rc >"$W/cb") & wait
    ok "race $i: one winner" test "$(($(cat "$W/ca") + $(cat "$W/cb")))" -eq 1
    if [ "$(cat "$W/ca")" = 0 ]; then A release T02 >/dev/null; else B release T02 >/dev/null; fi
done
# Two different tasks at the same moment: both must get through.
(rc=0; A add docs "from | desk" >"$W/ra" 2>\&1 || rc=$?; echo $rc >"$W/ca") & (rc=0; B claim T03 >"$W/rb" 2>\&1 || rc=$?; echo $rc >"$W/cb") & wait
ok "different changes at once both get through" test "$(cat "$W/ca")$(cat "$W/cb")" = 00
ok "an added task gets the next ID" A list; says "  (T06)" '^T06 open.*from desk'
cd "$W/b"; echo x > code; git add code; git commit -qm code
no "done: the commit is not on main yet" B done T03 HEAD
git -C "$W/b" pull -q --rebase origin main; git -C "$W/b" push -q origin main
ok "done after the merge" B done T03 HEAD
ok "the next task becomes free" B claim T04
ok "block with a reason" B block T04 "no answer"; ok "  (shown)" bash -c "cd '$W/a' && scripts/task list | grep -q '^T04 blocked laptop.*no answer'"
printf '| ID | State | Owner | Area | Needs | After | Task |\n|-|-|-|-|-|-|-|\n| T01 | doing | - | x | - | - | y |\n' > "$W/bad"
no "check: a task in work needs an owner" "$ROOT/scripts/task" check "$W/bad"
echo "=== Task Board Summary: PASS=$PASS FAIL=$FAIL ==="
[ "$FAIL" -eq 0 ]
