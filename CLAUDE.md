@AGENT.md

# Claude Code sessions

- Start with `scripts/task next` (AGENT.md §8). If it says that this machine has no session name, ask the operator for one.
- The operator has approved (2026-12-29) that sessions work on their own: claim a task, push its branch, open a pull request, and merge it when CI is green. Say what you did in the reply; do not ask at each step. AGENT.md §8 lists what still needs the operator's word: then leave the pull request open, say why, and take the next task.
- Test privileged behaviour in the VM yourself; do not hand the operator a checklist. Take a snapshot first, and shut the VM down afterwards if you started it.
- Ask before you touch physical disks or other real hardware.
