#!/usr/bin/env bash
# Builds the Debian package and checks its contents and scripts. Installing,
# upgrading and removing it needs a VM: docs/getting-started/test-vm.md.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR:?}"' EXIT
PASS=0
FAIL=0
pass() { echo "  [PASS] $1"; PASS=$((PASS + 1)); }
fail() { echo "  [FAIL] $1 -- $2"; FAIL=$((FAIL + 1)); }

echo "=== MVP Milestone 5: Debian package ==="
if ! command -v dpkg-deb >/dev/null || ! command -v objdump >/dev/null; then
    echo "  [SKIP] dpkg-deb or objdump is not installed"
    exit 0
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
