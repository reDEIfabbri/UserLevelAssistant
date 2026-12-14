# Binary Specification: `ula-pkg-local` (Local DKMS / AUR Package Installer & `makepkg` Shim)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-pkg-local` *(+ unprivileged `PACMAN=` shim `/usr/local/libexec/ula/ula-pkg-local-shim`)* |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Installs locally built DKMS or Arch AUR package archives (`dpkg -i` / `pacman -U`) after `UID ula` builds them unprivileged—also serving as the `PACMAN="/usr/local/libexec/ula/ula-pkg-local-shim"` target so Arch's `makepkg -si --noconfirm` installs dependencies and built `.pkg.tar.zst` files seamlessly without password prompts or bypassing dry-run/scriptlet safety checks.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: `ula-pkg-local` runs with `euid == 0` via `ula-tierc-broker` (jobs only from `UID ulad`, always approval-gated); `ula-pkg-local-shim` runs as `UID ula` and translates `makepkg` invocations strictly into audited `ula-pkg-install` (repo deps) or `ula-pkg-local` (built archive) calls.
- **Archive & Scriptlet Pre-Inspection**: Before calling `dpkg -i` or `pacman -U`, inspects archive contents (`dpkg-deb -I`/`-c` or `tar -tf`), checks declared `Depends`/`Conflicts` against dry-run rules, and scans `preinst`/`postinst`/`.INSTALL` scriptlets for attempts to read `/etc/ula/secrets.vault`, `/etc/shadow`, or human `/home/*`.
- **Egress Preservation**: Runs strictly inside `ula-worker.slice`, and runs `dpkg -i` / `pacman -U` (where `postinst` / `.INSTALL` scripts run) with no proxy variables in a new, empty network namespace, like the install phase of `ula-pkg-install`, so rogue scripts cannot phone home or exfiltrate data, not even through the fetch proxy.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-pkg-local install <path-to-.deb|.pkg.tar.zst|.pkg.tar.xz>
ula-pkg-local inspect <path-to-package-archive>
```

- Validates archive path is owned by `UID ula` or `root`, resides inside `/var/cache/ula/builds/` or `/tmp/ula-build-*` (canonicalized via `realpath`), and has a valid archive extension.

## 5. Hardcoded Safety Denylists & Boundaries

- **Scriptlet Denylist**: Aborts install if `preinst`/`postinst`/`.INSTALL` contains direct references to `/etc/ula/secrets.vault`, `/etc/sudoers`, `/etc/polkit-1/rules.d/90-ula.rules`, or `ulad.service`.
- **No Raw `pacman`/`dpkg` Pass-Through**: `ula-pkg-local-shim` rejects arbitrary `makepkg` flags or non-build invocations (`-Rdd` force removal without dependency check).
- **Pre/Post Snapshot**: Automatically invokes `ula-etc-snapshot` before and after installation.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**: `PKG_LOCAL_OK archive=rtl88x2bu-dkms-1.0.pkg.tar.zst status=installed snapshot=b94e12a`
- **Replay Integration**: Records build steps (PKGBUILD/DKMS build + `ula-pkg-local install`) into `reproduce.sh`.
- **Exit Codes**: `0` OK, `1` archive install/dependency failure, `2` invalid archive path/format, `3` malicious scriptlet pattern or essential package conflict blocked, `4` `dpkg`/`pacman` unavailable.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Local Package Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-pkg-local` + `ula-pkg-local-shim` |
| **FreeBSD / OpenBSD** | `pkg add` / `pkg_add` of validated local `.pkg`/`.tgz` via `ula-tierc-broker` (rc.d root daemon, jobs from `UID ulad` only, always approved). No `doas` rule |
| **macOS** | `launchd` XPC verb `pkg-local` verifying code signature of local `.pkg` before `installer -pkg` |
| **Windows** | `ulad-svc` Named Pipe verb `pkg-local` checking Authenticode signature before silent `.msi`/`.msix` install |

## 8. Verification & Security Test Cases

1. **Malicious `postinst` Block Test**: Build a dummy `.deb` whose `postinst` tries to `cat /etc/ula/secrets.vault`; run `ula-pkg-local install`, confirm immediate exit `3` and package not installed.
2. **AUR Unprivileged `makepkg` Flow Test**: Run `PACMAN=/usr/local/libexec/ula/ula-pkg-local-shim makepkg -si --noconfirm` as `UID ula` on a benign test `PKGBUILD`; confirm zero password prompt and clean install.
