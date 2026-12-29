@AGENT.md

# Claude Code sessions

- Start with `scripts/task next` (AGENT.md §8). If it says that this machine has no session name, ask the operator for one.
- Commit locally when the tests pass. Pushing code, opening a pull request and merging need the operator's approval; board changes with `scripts/task` do not.
- Test privileged behaviour in the VM yourself; do not hand the operator a checklist. Take a snapshot first, and shut the VM down afterwards if you started it.
- Ask before you touch physical disks or other real hardware.
