#!/usr/bin/env python3
"""Copies the task board (TODO.md on origin/main) to a GitHub Project.

One way: TODO.md is the board, the project is a picture of it. What is changed
on a card is overwritten; cards that are not tasks of the board are left alone.

  python3 scripts/project_sync.py --setup   create the fields and columns, then sync
  python3 scripts/project_sync.py           sync now

scripts/task runs it after every change if this machine names the project:
  gh auth refresh -h github.com -s project
  git config ula.project <owner>/<number>
"""
import importlib.machinery
import importlib.util
import json
import os
import re
import subprocess
import sys

sys.dont_write_bytecode = True
_loader = importlib.machinery.SourceFileLoader("task", os.path.join(os.path.dirname(os.path.abspath(__file__)), "task"))
task = importlib.util.module_from_spec(importlib.util.spec_from_loader("task", _loader))
_loader.exec_module(task)

COLUMNS = {"open": ("Open", "GRAY"), "doing": ("Doing", "YELLOW"), "review": ("Review", "BLUE"),
           "blocked": ("Blocked", "RED"), "done": ("Done", "GREEN")}
FIELDS = {"ID": "TEXT", "Area": "TEXT", "Owner": "TEXT", "Needs": "TEXT", "After": "TEXT", "Priority": "NUMBER"}
NOTE = "_Copied from TODO.md on the main branch. Changes made here are overwritten: use `scripts/task`._"
BATCH = 20

QUERY = """query($login: String!, $number: Int!, $after: String) {
  repositoryOwner(login: $login) { ... on ProjectV2Owner { projectV2(number: $number) {
    id
    fields(first: 50) { nodes {
      ... on ProjectV2Field { id name }
      ... on ProjectV2SingleSelectField { id name options { id name } } } }
    items(first: 100, after: $after) {
      pageInfo { hasNextPage endCursor }
      nodes {
        id
        content { __typename ... on DraftIssue { id title body } ... on Issue { title } ... on PullRequest { title } }
        fieldValues(first: 50) { nodes {
          ... on ProjectV2ItemFieldTextValue { text field { ... on ProjectV2FieldCommon { name } } }
          ... on ProjectV2ItemFieldNumberValue { number field { ... on ProjectV2FieldCommon { name } } }
          ... on ProjectV2ItemFieldSingleSelectValue { name field { ... on ProjectV2FieldCommon { name } } } } } } } } } } }"""


def graphql(query, variables):
    r = subprocess.run(["gh", "api", "graphql", "--input", "-"], input=json.dumps({"query": query, "variables": variables}),
                       capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        raise task.Refused("GitHub: " + (r.stderr.strip() or r.stdout.strip())[:500])
    return json.loads(r.stdout)["data"]


def mutate(ops):
    """Runs (mutation, input, result fields) operations, several per request."""
    out = []
    for n in range(0, len(ops), BATCH):
        part = ops[n:n + BATCH]
        params = ", ".join("$i%d: %s!" % (i, name[0].upper() + name[1:] + "Input") for i, (name, _, _) in enumerate(part))
        calls = " ".join("m%d: %s(input: $i%d) { %s }" % (i, name, i, want) for i, (name, _, want) in enumerate(part))
        data = graphql("mutation(%s) { %s }" % (params, calls), {"i%d" % i: inp for i, (_, inp, _) in enumerate(part)})
        out += [data["m%d" % i] for i in range(len(part))]
    return out


def read_project(login, number):
    items, after = [], None
    while True:
        p = (graphql(QUERY, {"login": login, "number": number, "after": after})["repositoryOwner"] or {}).get("projectV2")
        if not p:
            raise task.Refused("no project %s/%d, or no access: gh auth refresh -h github.com -s project" % (login, number))
        items += p["items"]["nodes"]
        after = p["items"]["pageInfo"]["endCursor"]
        if not p["items"]["pageInfo"]["hasNextPage"]:
            return p["id"], {f["name"]: f for f in p["fields"]["nodes"] if f}, [read_item(i) for i in items]


def read_item(i):
    values = {}
    for v in i["fieldValues"]["nodes"]:
        if v:
            values[v["field"]["name"]] = v.get("text", v.get("number", v.get("name")))
    c = i["content"] or {}
    draft = c.get("__typename") == "DraftIssue"
    return {"item": i["id"], "draft": c["id"] if draft else None, "title": c.get("title", ""), "body": c.get("body", ""), "values": values}


def card(t, priority):
    text = lambda cell: "" if cell == "-" else cell
    title = "%s: %s" % (t["id"], t["text"].replace("`", "").replace("**", ""))
    if len(title) > 120:
        title = title[:117].rstrip() + "..."
    return {"title": title, "body": t["text"] + "\n\n" + NOTE,
            "values": {"ID": t["id"], "Status": COLUMNS[t["state"]][0], "Area": t["area"], "Owner": text(t["owner"]),
                       "Needs": text(t["needs"]), "After": text(t["after"]), "Priority": priority}}


def match(items):
    """Task ID -> its card. The title counts too: a card gets its fields only
    after it was made, and a sync may have been cut off in between."""
    found = {}
    for i in items:
        m = re.match(r"(T\d{2,}): ", i["title"])
        key = i["values"].get("ID") or (m and m.group(1))
        if key:
            found.setdefault(key, i)
    return found


def updates(project, fields, item, want):
    """The operations that turn a card into what the board says."""
    ops = []
    if item["draft"] and (item["title"], item["body"].strip()) != (want["title"], want["body"].strip()):
        ops.append(("updateProjectV2DraftIssue", {"draftIssueId": item["draft"], "title": want["title"], "body": want["body"]}, "draftIssue { id }"))
    for name, value in want["values"].items():
        if (item["values"].get(name) or "") == value:
            continue
        f = fields[name]
        at = {"projectId": project, "itemId": item["item"], "fieldId": f["id"]}
        if value == "":
            ops.append(("clearProjectV2ItemFieldValue", at, "projectV2Item { id }"))
            continue
        if "options" in f:
            at["value"] = {"singleSelectOptionId": next(o["id"] for o in f["options"] if o["name"] == value)}
        else:
            at["value"] = {"number" if FIELDS[name] == "NUMBER" else "text": value}
        ops.append(("updateProjectV2ItemFieldValue", at, "projectV2Item { id }"))
    return ops


def missing(fields):
    gone = [n for n in FIELDS if n not in fields]
    if {o["name"] for o in fields.get("Status", {}).get("options", [])} != {c for c, _ in COLUMNS.values()}:
        gone.append("Status")
    return gone


def setup(login, number):
    project, fields, _ = read_project(login, number)
    ops = []
    for name in missing(fields):
        if name == "Status":
            columns = [{"name": n, "color": c, "description": ""} for n, c in COLUMNS.values()]
            ops.append(("updateProjectV2Field", {"fieldId": fields["Status"]["id"], "singleSelectOptions": columns}, "clientMutationId"))
        else:
            ops.append(("createProjectV2Field", {"projectId": project, "name": name, "dataType": FIELDS[name]}, "clientMutationId"))
    mutate(ops)


def sync(login, number):
    created = changed = 0
    done = None
    for _ in range(5):
        base, board = task.load()
        if base == done:  # nobody changed the board while the cards were written
            break
        project, fields, items = read_project(login, number)
        if missing(fields):
            raise task.Refused("the project lacks %s: python3 scripts/project_sync.py --setup" % ", ".join(missing(fields)))
        cards = {t["id"]: card(t, n) for n, t in enumerate(board.tasks.values(), 1)}
        found = match(items)
        new = [i for i in cards if i not in found]
        made = mutate([("addProjectV2DraftIssue", {"projectId": project, "title": cards[i]["title"], "body": cards[i]["body"]},
                        "projectItem { id }") for i in new])
        for i, m in zip(new, made):
            found[i] = {"item": m["projectItem"]["id"], "draft": None, "title": cards[i]["title"], "body": cards[i]["body"], "values": {}}
        ops = [updates(project, fields, found[i], cards[i]) for i in cards]
        mutate([op for o in ops for op in o])
        created += len(new)
        changed += sum(1 for i, o in zip(cards, ops) if o and i not in new)
        done = base
    print("project %s/%d: %d cards added, %d changed" % (login, number, created, changed))


def main(a):
    if a not in ([], ["--setup"]):
        sys.exit(__doc__)
    m = re.fullmatch(r"([\w-]+)/(\d+)", task.config("ula.project"))
    if not m:
        raise task.Refused("name the project first: git config ula.project <owner>/<number>")
    login, number = m.group(1), int(m.group(2))
    if a:
        setup(login, number)
    sync(login, number)


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except (task.Refused, OSError, subprocess.TimeoutExpired) as e:
        sys.exit("project: %s" % e)
