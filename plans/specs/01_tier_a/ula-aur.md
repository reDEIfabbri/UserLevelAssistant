# Binary Specification: `ula-aur` (Build an AUR Package)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-aur` |
| **Privilege Tier** | **Tier A — Unprivileged** *(Zero `UID 0`, Zero `setcap`; refuses to run as root)* |
| **Owner : Group / Mode** | `root:ula` `0750` |
| **Cgroup Slice** | `ula-worker.slice` (`CPUQuota=75%`, `MemoryHigh=512M`) |
| **Network Egress Policy** | None (socket creation denied) |
| **Tools** | `makepkg`, `pacman`, `bsdtar`: Arch Linux and relatives only, otherwise exit `4` |
| **Status** | Implemented (2027-01-01) |

## 2. Purpose & Single Responsibility

Turns files that `ulad` downloaded into a package archive. It neither downloads nor installs: `ula-fetch` does the first under the operator's `[fetch]` policy, [`ula-pkg-local`](../03_tier_c/ula-pkg-local.md) the second, and that always asks the operator.

The AUR is not checked by the distribution. Anyone can upload a `PKGBUILD`, and building runs its code. The AI uses this helper only if the operator's goal names an AUR package or asks for the AUR. It is no way around the missing-tool rule.

## 3. CLI

```bash
ula-aur plan <package>
ula-aur build <package>
```

- `plan` reads the snapshot `downloads/<package>.tar.gz` and says what is missing. It runs no code of the package: it reads `.SRCINFO`, not the `PKGBUILD`.
- `build` makes the same plan and, if nothing is missing, runs `makepkg`. Each call starts from the downloaded snapshot again, so changes in the build folder do not count.
- No option reaches `makepkg`. Neither command asks for approval.
- Exit codes: `0` plan made, or package built; `1` something is missing, blocked, or the build failed; `2` usage; `3` illegal name, or started as root; `4` no `makepkg`, or a kernel that cannot confine the build.

## 4. Output

```text
FETCH ula-fetch https://ftp.gnu.org/gnu/hello/hello-2.12.3.tar.gz --out hello-2.12.3.tar.gz
DEPENDS missing: fzf
AUR_PLAN package=hello sources=1 to_fetch=1 missing_dependencies=1 ready=no
AUR_OK archive=/var/lib/ula/workspace/aur/hello/out/hello-2.12.3-1-x86_64.pkg.tar.zst
```

- `FETCH` is the exact command to run. Each download is checked against the `[fetch]` policy, so the operator must allow `aur.archlinux.org` and the hosts of the sources.
- `DEPENDS` are packages that `pacman -T` does not find. They come from the repositories with `ula-pkg-install`, or are AUR packages themselves.
- `AUR_BLOCKED` is final: another plan is needed. `AUR_FAILED` comes with the first and last lines of the build.

## 5. Security Model

- **Files**: the snapshot and the sources must be regular files owned by `ulad`. The AI can move such a file but cannot write one.
- **Confinement** by `helpers/common/ula_tool.c`: no capabilities, no sockets, fixed environment. The build can write only to `workspace/aur/<package>`, and read system files, `/etc` and the downloads. It cannot read home folders, the vault, `/run/ula` or the environment of other processes.
- **Signals**: `ula-worker` and the virtual desktop run as the same user. A Landlock scope (Linux 6.12) keeps the build from sending them signals. Without it the helper does not build.
- **Leftovers**: when `makepkg` has ended, every process it left is ended too, also one in its own session. The same happens after 570 s and when the helper is killed.
- **Sources**: files in the snapshot, and single files over `https` or `http`. Git and other version control sources, `ftp` and `file://` are refused.
- **Checksums** are checked by `makepkg`. They come from the same author as the `PKGBUILD`, so they find damaged downloads, not malicious packages. `plan` counts sources without one.
- **PGP signatures** are not checked (`--skippgpcheck`): the keys would have to come from a key server.
- **The package's own tests** are not run (`--nocheck`): they take long and often need the network.
- Files are limited to 2 GiB each.

What remains: a malicious package can build a malicious archive. Only the operator can decide that, when `ula-pkg-local` shows the contents and the install scripts.

## 6. Measured (Arch Linux VM, 2027-01-01)

| Test | Result |
| :--- | :--- |
| `hello`, compiled from source, in a copy of `ula-worker.service` | 16 s, 66 MB memory |
| `yay-bin`, a repackaged program | 3 s |
| `downgrade` with missing dependencies; `ttf-ms-win10-auto` with `file://` sources | Named; blocked |
| A package that tries the network, `worker.sock`, the workspace, the downloads, home folders, `/tmp`, `/run/ula/x11`, `/etc/shadow`, the worker's environment, a signal to the worker, and `sudo` | All denied |
| The same package leaves processes in their own sessions | Ended; the build is reported at once |
| The helper killed during a build | No process left |
| A snapshot written by `ula` | Not accepted |
| A complete task with a scripted model: fetch, plan, fetch the source, read the `PKGBUILD`, build, approval, install | `hello` installed after the approval |

Not checked: large builds. Compiling something like a browser exceeds the time and memory limits.

## 7. Tests

- `tests/c/aur.c` (run by `tests/security_boundary_test.sh`): `.SRCINFO`, which sources are accepted, no process left behind.
- `tests/milestone1_helpers_test.sh`: usage, illegal names, and on Arch Linux a real build.
