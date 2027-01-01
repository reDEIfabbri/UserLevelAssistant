# Binary Specification: `ula-pkg-local` (Inspected Install of Locally Built Packages)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-pkg-local` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Staging Directory** | `/var/cache/ula/pkg-local` (`0711 root:root`, created by `install.sh` and `ula.tmpfiles`) |
| **Network Egress Policy** | None needed. Proxy variables are dropped at start; the install runs in a new, empty network namespace |
| **Status** | Implemented (Milestone 2): `.deb` and Arch `.pkg.tar.{zst,xz,gz}` |

## 2. Purpose & Single Responsibility

Installs one package archive that `UID ula` built without privileges (a DKMS `.deb`, an AUR `.pkg.tar.zst`), after showing the operator what it contains. The AI builds as `ula` ([`ula-aur`](../01_tier_a/ula-aur.md) for the AUR, `dpkg-buildpackage -b -uc`, ...), installs any build or runtime dependencies from the repositories with `ula-pkg-install`, then calls `ula-pkg-local inspect` and `ula-pkg-local install`.

An earlier draft had a `PACMAN=` shim so that `makepkg -si` could install as `ula`. It is dropped: the shim would have been a second way into root package installs, and splitting "dependencies from repos" (`ula-pkg-install`) from "this one archive" (`ula-pkg-local`) keeps each approval about one thing.

## 3. Security Model

Installing a package runs its maintainer scripts (`preinst`/`postinst`, `.INSTALL`) as root, and its files can contain anything. **No static check can make an arbitrary package safe**; the boundary is the operator's approval, which `ulad` requires for every `ula-pkg-local install` under every `approval_policy`, including `auto`. The helper's job is to make that approval informed and binding:

- **Informed**: `inspect` prints the package metadata, a summary of its files and the full text of every install script (16 KiB shown per script). `ulad` runs `inspect` itself before asking and puts that report into the approval request, so the operator reads what `ulad` saw, not what the AI said.
- **Binding**: `install` takes the SHA-256 printed by `inspect`. The archive is copied into a root-owned staging directory, hashed there, and installed from that copy. If the hash differs from the approved one, it exits `3`. After approval the AI cannot swap the file.
- **Hard blocks (exit `3`, before and again at install)**:
  - Any setuid or setgid file. An AI-built setuid binary would give `ula` root long after the one approved install.
  - Any file under a protected path: `etc/sudoers*`, `etc/sudo.conf`, `etc/doas.conf`, `etc/polkit-1/`, `etc/pam.d/`, `etc/security/`, `etc/shadow`, `etc/gshadow`, `etc/passwd`, `etc/group`, `etc/ld.so.preload`, `etc/ula/`, `etc/nftables*`, `etc/udev/rules.d/90-ula*`, `ulad`/`ula-*` systemd units, `usr/local/libexec/ula/`, `usr/local/sbin/ula*`, `var/lib/ula/`, `var/log/ula/`, `root/`.
  - Any `..` path component.
  - Any symlink whose target (resolved against its directory) lies in a protected path, and any entry unpacked through a symlink from the same archive, because unpacking follows such links.
- **Tripwire, not a boundary**: install scripts that mention `secrets.vault`, `secrets.bind`, `config-history.git`, `/etc/sudoers`, `polkit-1`, `/etc/shadow`, `ulad.service`, `ula-tierc`, `ula-worker`, `/var/lib/ula` or `/dev/tcp/`/`/dev/udp/` are refused. This catches careless or copied scripts only; `base64 -d | sh` defeats it. The operator reading the script is the real check.
- **Offline**: the install runs with no proxy variables, in a new, empty network namespace (`unshare(CLONE_NEWNET)`, like `ula-pkg-install`'s install phase). If the namespace cannot be created, it exits `4`. Dependencies are never downloaded:
  - `apt-get install -s --no-download` simulates first; in the real install a dependency missing from apt's cache fails at the (impossible) download, before anything is unpacked. Unlike `dpkg -i`, this never leaves a half-configured package. The real install does not pass `--no-download`: with it, apt 3.0 never copies the local archive into its cache and fails with "Pathname to install is not absolute" (found in the Debian 13 VM run).
  - For `pacman -U`, a missing dependency fails at the (impossible) download, before the transaction starts.
- **Parsing as `nobody`**: `dpkg-deb` and `bsdtar` read the AI-supplied archive as UID 65534, not root. A parser bug then yields `nobody`, not root.
- **Snapshots**: `ulad` takes the pre-task `/etc` snapshot (`ula-etc-snapshot`) before the install, as for `ula-pkg-install`, so `ula rollback` covers config changes the package made.

## 4. CLI Synopsis & Argument Validation

```text
ula-pkg-local inspect <archive>
ula-pkg-local install --sha256 <64 hex> <archive>
```

- `<archive>` ends in `.deb`, `.pkg.tar.zst`, `.pkg.tar.xz`, `.pkg.tar.gz` or `.pkg.tar`. Its `realpath` must lie under `/home/ula`, `/tmp/ula-work` or `/var/lib/ula/workspace` (the AI's write roots). It is opened `O_PATH|O_NOFOLLOW` and must be:
  - a regular file
  - owned by `ula`
  - single-link
  - 1 byte to 1 GiB in size

  Only then is it read, through `/proc/self/fd`, so a FIFO or device is never opened as root.
- The staging directory must be a root-owned directory that others cannot write to; otherwise exit `4`.
- No other flags. There is no pass-through to `dpkg`, `apt-get` or `pacman`.

## 5. What Runs

| Step | `.deb` | Arch package |
| :--- | :--- | :--- |
| Metadata | `dpkg-deb -f` (as `nobody`) | `bsdtar -xOf <a> .PKGINFO` (as `nobody`) |
| File list | `dpkg-deb -c` | `bsdtar -tvf` |
| Scripts | `dpkg-deb -e` into a temp dir | `bsdtar -xOf <a> .INSTALL` |
| Simulate | `apt-get install -s -y --no-download <staged>`; refuses removal of essential packages (exit `3`) | — |
| Install (empty netns) | `apt-get install -y <staged>` | `pacman -U --noconfirm --needed <staged>` |

`DEBIAN_FRONTEND=noninteractive`, `APT_LISTCHANGES_FRONTEND=none` and `NEEDRESTART_MODE=a` are set for apt.

## 6. Output Micro-Grammar & Exit Codes

```text
PKG_LOCAL_INSPECT archive=<name> sha256=<hex> format=deb|pacman
PACKAGE name=<n> version=<v> arch=<a>
DEPENDS <comma list>|(none)
FILES count=<n> etc=<n> systemd_units=<n> kernel_modules_or_dkms=<n> udev_rules=<n> setuid=<n>
SCRIPTS count=<n> (they run as root during install; read them before approving)
BLOCK setuid|protected|traversal path=<p> ...            (only when blocked)
BLOCK script=<name> mentions="<marker>"                  (only when blocked)
SCRIPT name=<postinst|.INSTALL|...> bytes=<n> lines=<n>
---- begin <name> ----
| <script line, non-printable bytes shown as ?>
---- end <name> ----
PKG_LOCAL_INSPECT_OK archive=<name> sha256=<hex>          (inspect only)
PKG_LOCAL_OK archive=<name> sha256=<hex> name=<n> version=<v> status=installed scripts_network=none
```

On a block, stderr carries `SECURITY_DENY: <first reason>`.

| Exit | Meaning |
| :--- | :--- |
| `0` | Inspected / installed |
| `1` | Install failed (for example, missing dependencies: install them with `ula-pkg-install` first) |
| `2` | Bad arguments, path outside the build roots, not a regular single-link file owned by `ula`, unreadable archive |
| `3` | Blocked: setuid/setgid, protected path, `..`, script tripwire, essential package removal, or the archive changed since inspection |
| `4` | `dpkg-deb`/`bsdtar`/`apt-get`/`pacman`/`sha256sum` missing, staging directory unsafe, or no network namespace |

## 7. `ulad` Integration

- `inspect` needs no approval.
- For `install`, `ulad`:
  1. runs `inspect` through the broker;
  2. records a `pkg_local_inspect` audit entry;
  3. rewrites the command to `install --sha256 <hash from inspect> <archive>`. If the AI passed a different `--sha256`, the step fails with exit `3` and no approval is requested;
  4. appends the full inspect report to the approval request (`pending_command`);
  5. takes the pre-task `/etc` snapshot after approval.
- If `inspect` fails, `ulad` returns its output as the step result without asking.

## 8. Cross-Platform PAL Mapping

| OS | Equivalent Local Package Mechanism |
| :--- | :--- |
| **Linux** | `ula-pkg-local` via `ula-tierc-broker` |
| **FreeBSD / OpenBSD** | `pkg add` / `pkg_add` of an inspected local `.pkg`/`.tgz` via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, always approved). No `doas` rule |
| **macOS** | `launchd` broker verb `pkg-local`: `pkgutil --check-signature` / `--payload-files` report, then `installer -pkg` of the staged copy |
| **Windows** | `ulad-svc` verb `pkg-local` with the same inspect → pin → provenance → approval flow: `.msi` `CustomAction` (deferred actions run as SYSTEM, the scriptlet analogue), `ServiceInstall`, `File` and `Registry` tables read with a restricted token; the Authenticode result is reported, not trusted; then `msiexec /i <staged> /qn /norestart`. No offline-install equivalent yet (open decision in `plans/CROSS_PLATFORM_PLAN.md` §4.4) |

## 9. Verification (`tests/milestone1_helpers_test.sh`, `tests/milestone2_daemon_test.sh`)

Unprivileged test mode (`euid != 0`): `ULA_TEST_PKG_LOCAL_ROOT`, `ULA_TEST_PKG_LOCAL_STAGE` and `ULA_TEST_PKG_BIN_DIR` (fake `apt-get`/`pacman`). The broker drops every `ULA_TEST_*` variable, and the helper ignores them as root.

1. A `.deb` built with `dpkg-deb`: `inspect` reports the metadata, file count, full `postinst` and the SHA-256, and leaves the staging directory empty.
2. Exit `3` for:
   - a setuid file
   - `etc/sudoers.d/x`
   - a symlink to `/etc/sudoers.d`
   - a `postinst` mentioning `secrets.vault`
   - an `install` with the wrong `--sha256`
3. Exit `2` for:
   - a missing `--sha256`
   - a path outside the roots
   - a symlink
   - a FIFO (returns at once)
   - a hard link
4. In a user namespace keeping its capabilities (`unshare --user --map-user --keep-caps`):
   - `install` runs `apt-get -s --no-download`, then `apt-get install --no-download` of the staged copy, with no proxy and only `lo`
   - a simulated `Remv systemd` exits `3`
   - `pacman -U` of the staged copy runs the same way

   These checks are skipped where user namespaces are restricted.
5. A pacman `.pkg.tar.zst`: `.PKGINFO` fields, the dependency list and `.INSTALL` are reported.
6. `ulad` demo flow (`install local package <path>`): `inspect` runs without approval. The install waits for approval with `ulad`'s report and the pinned SHA-256 in `pending_command`, and the executed command carries that SHA-256.
