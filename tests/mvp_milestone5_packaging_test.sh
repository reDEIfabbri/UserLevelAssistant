#!/usr/bin/env bash
# Checks the contents and scripts of the Arch and Debian packages. Installing,
# upgrading and removing them needs a VM: docs/getting-started/test-vm.md.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR:?}"' EXIT
PASS=0
FAIL=0
pass() { echo "  [PASS] $1"; PASS=$((PASS + 1)); }
fail() { echo "  [FAIL] $1 -- $2"; FAIL=$((FAIL + 1)); }

echo "=== MVP Milestone 5: Arch package ==="
# Runs the functions of the PKGBUILD directly, so that it needs no makepkg.
ARCH="$ROOT_DIR/packaging/arch"
mkdir -p "$WORK_DIR/arch/src" "$WORK_DIR/arch/pkg"
ln -s "$ROOT_DIR" "$WORK_DIR/arch/src/ula"
pkgbuild() { # shellcheck disable=SC1091,SC2034 # makepkg sets these
    (set -e; srcdir="$WORK_DIR/arch/src"; pkgdir="$WORK_DIR/arch/pkg"; . "$ARCH/PKGBUILD"; "$@"); }

V="$(for v in v0.2.0-alpha-3-gabc1234 v0.2.0-alpha v0.2.0-1-gabc1234 v0.2.0 gabc1234; do pkgbuild _version "$v"; done | tr '\n' ' ')"
if [[ "$V" == "0.2.0alpha.r3.gabc1234 0.2.0alpha 0.2.0.r1.gabc1234 0.2.0 0.gabc1234 " ]]; then
    pass "the version comes from git, without characters that pacman refuses"
else
    fail "version" "$V"
fi

if pkgbuild package; then :; else fail "package()" "failed"; fi
P="$WORK_DIR/arch/pkg"
sh "$ROOT_DIR/scripts/install.sh" --destdir "$WORK_DIR/arch/staged" >/dev/null
if D="$(diff <(cd "$WORK_DIR/arch/staged" && find etc usr -type f | sed 's|local/share/man|local/man|' | sort) \
             <(cd "$P" && find . -type f ! -path './usr/share/*' | sed 's|^\./||' | sort))"; then
    pass "it holds the same files as install.sh, and no data folders"
else
    fail "package contents" "$D"
fi
BAD="$(find "$P" ! -type l -perm /6022; find "$P/usr/local/libexec/ula" -type f -name 'ula-*' ! -name 'ula-x11-*' ! -name 'ula-l2-*' -perm /007)"
if [[ -z "$BAD" ]]; then
    pass "nothing is setuid or writable by others, and no helper can be run before its privileges are set"
else
    fail "modes" "$BAD"
fi

BAD=""
CALLS="$(sed -n '/^#/d; s|.*/usr/share/ula/pacman-script ||p' "$ARCH/ula.install" "$P"/usr/share/libalpm/hooks/*.hook | sort | tr '\n' ' ')"
[[ "$CALLS" == "post_install post_upgrade pre_remove stop_remove stop_upgrade " ]] || BAD="calls: $CALLS"
for c in $CALLS; do grep -q "^        pacman:$c)" "$P/usr/share/ula/pacman-script" || BAD="$BAD $c"; done
[[ "$(grep -lx AbortOnFail "$P"/usr/share/libalpm/hooks/*.hook | wc -l)" == 2 ]] || BAD="$BAD AbortOnFail"
if ! bash -n "$ARCH/ula.install" || ! sh -n "$P/usr/share/ula/pacman-script" ||
   [[ -n "$(sh "$P/usr/share/ula/pacman-script" no-such-action 2>&1)" ]]; then BAD="$BAD syntax"; fi
if [[ -z "$BAD" ]]; then pass "the hooks can refuse an update or removal, and every script step exists"; else fail "package scripts" "$BAD"; fi

BAD=""
# shellcheck disable=SC2016 # expanded inside pkgbuild
HAVE=" $(pkgbuild eval 'echo "${depends[*]} ${optdepends[*]%%:*}"') "
for p in $(sed -n 's/.*pacman -Sy --needed --noconfirm //p' "$ROOT_DIR/scripts/install.sh"); do
    [[ "$HAVE" == *" $p "* ]] || BAD="$BAD $p"
done
if [[ -z "$BAD" ]]; then pass "it names every package that install.sh installs"; else fail "dependencies" "$BAD"; fi

echo "=== MVP Milestone 5: Debian package ==="
if ! command -v dpkg-deb >/dev/null || ! command -v objdump >/dev/null; then
    echo "  [SKIP] dpkg-deb or objdump is not installed"
    echo "=== Packaging Summary: PASS=$PASS FAIL=$FAIL ==="
    [[ "$FAIL" -eq 0 ]]
    exit
fi

build() { sh "$ROOT_DIR/packaging/debian/build-deb.sh" "$1" | sed -n 's/^DEB_OK //p'; }

DEB="$(build v9.1.0-alpha-12-gabcdef0)"
mv "$DEB" "$WORK_DIR/a.deb"
V="$(dpkg-deb -f "$WORK_DIR/a.deb" Version)"
if [[ "$DEB" == */ula_9.1.0~alpha+12.gabcdef0_*.deb && "$V" == "9.1.0~alpha+12.gabcdef0" ]] &&
   dpkg --compare-versions "$V" gt "9.1.0~alpha" && dpkg --compare-versions "$V" lt "9.1.0"; then
    pass "the version comes from git and sorts between the releases"
else
    fail "version" "$DEB $V"
fi
umask 077
mv "$(build v9.1.0-alpha-12-gabcdef0)" "$WORK_DIR/b.deb"
umask 022
if cmp -s "$WORK_DIR/a.deb" "$WORK_DIR/b.deb"; then
    pass "two builds give the same file, whatever the umask"
else
    fail "reproducible build" "the files differ"
fi

dpkg-deb -R "$WORK_DIR/a.deb" "$WORK_DIR/x"
sh "$ROOT_DIR/scripts/install.sh" --destdir "$WORK_DIR/staged" >/dev/null
if D="$(diff <(cd "$WORK_DIR/staged" && find etc usr -type f | sort) \
             <(cd "$WORK_DIR/x" && find etc usr -type f ! -path 'usr/share/doc/ula/*' | sort))"; then
    pass "it holds the same files as install.sh"
else
    fail "package contents" "$D"
fi
if [[ ! -e "$WORK_DIR/x/var" && "$(cat "$WORK_DIR/x/DEBIAN/conffiles")" == /etc/ula/config.toml ]]; then
    pass "it holds no data folders, and config.toml is the only settings file"
else
    fail "conffiles" "$(cat "$WORK_DIR/x/DEBIAN/conffiles")"
fi

L="$(dpkg-deb -c "$WORK_DIR/a.deb")"
BAD="$(awk '$2 != "root/root" || substr($1,6,1) == "w" || substr($1,9,1) == "w" || tolower($1) ~ /s/' <<<"$L")"
if [[ -z "$BAD" ]]; then pass "all files belong to root, none is setuid or writable by others"; else fail "owners and modes" "$BAD"; fi
BAD="$(awk '$6 ~ /libexec\/ula\/ula-/ && $6 !~ /ula-(x11|l2)-/ && substr($1,8,3) != "---"' <<<"$L")"
if [[ -z "$BAD" ]]; then pass "no helper can be run before its privileges are set"; else fail "helper modes" "$BAD"; fi
if (cd "$WORK_DIR/x" && md5sum --quiet -c DEBIAN/md5sums); then pass "the checksums match"; else fail "md5sums" "mismatch"; fi
BAD="$(grep -rlaF "$ROOT_DIR" "$WORK_DIR/x" || true)"
if [[ -z "$BAD" ]]; then pass "no path of the build machine is in the package"; else fail "build path" "$BAD"; fi

BAD=""
for s in preinst postinst prerm postrm; do
    if ! sh -n "$WORK_DIR/x/DEBIAN/$s" || ! grep -qx "PKG_SCRIPT=$s" "$WORK_DIR/x/DEBIAN/$s" ||
       [[ -n "$(sh "$WORK_DIR/x/DEBIAN/$s" no-such-action 2>&1)" ]]; then
        BAD="$BAD $s"
    fi
done
if [[ -z "$BAD" ]]; then pass "the package scripts are valid and ignore unknown requests"; else fail "package scripts" "$BAD"; fi

BAD=""
HAVE=" $(dpkg-deb -f "$WORK_DIR/a.deb" Depends) $(dpkg-deb -f "$WORK_DIR/a.deb" Recommends) "
for p in $(sed -n 's/.*--no-install-recommends //p' "$ROOT_DIR/scripts/install.sh"); do
    [[ "${HAVE//,/ }" == *" $p "* ]] || BAD="$BAD $p"
done
if [[ -z "$BAD" ]]; then pass "it names every package that install.sh installs"; else fail "dependencies" "$BAD"; fi

echo "=== Packaging Summary: PASS=$PASS FAIL=$FAIL ==="
[[ "$FAIL" -eq 0 ]]
