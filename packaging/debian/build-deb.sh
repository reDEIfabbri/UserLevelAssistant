#!/bin/sh
# Builds build/ula_<version>_<arch>.deb from the files that install.sh stages.
# Needs dpkg-deb and objdump, no root. Usage: build-deb.sh [git-describe version]
set -eu
umask 022

SRC="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$SRC/build"
ROOT="$OUT/deb"

if ! command -v dpkg-deb >/dev/null || ! command -v objdump >/dev/null; then
    echo "ERROR: needs dpkg-deb and objdump (packages dpkg, binutils)" >&2
    exit 4
fi
for f in ulad ula ula-worker ula-tierc-broker; do
    [ -f "$OUT/bin/$f" ] || { echo "ERROR: build/bin/$f is missing; run make first" >&2; exit 1; }
done

# v0.2.0-alpha-3-gabc1234-dirty -> 0.2.0~alpha+3.gabc1234.dirty
# ("~" sorts before the release, "+" after it).
version="$(printf '%s\n' "${1:-dev}" | sed -E 's/^v//; s/-dirty$/.dirty/; s/-([0-9]+)-g([0-9a-f]+)/+\1.g\2/; s/-/~/g')"
case "$version" in [0-9]*.*) ;; *) version="0~$version" ;; esac

case "$(uname -m)" in
    x86_64) arch=amd64 ;;
    aarch64) arch=arm64 ;;
    *) arch="$(dpkg --print-architecture)" ;;
esac

rm -rf "${ROOT:?}"
sh "$SRC/scripts/install.sh" --destdir "$ROOT" >/dev/null
# /var is created by postinst, with the right owners.
rm -rf "${ROOT:?}/var"
doc="$ROOT/usr/share/doc/ula"
mkdir -p "$ROOT/DEBIAN" "$doc"
{
    echo "UserLevelAssistant (ula), https://github.com/reDEIfabbri/UserLevelAssistant"
    echo
    cat "$SRC/LICENSE"
} > "$doc/copyright"
chmod -R u+w,go-w "$ROOT"

libc="$(objdump -T "$ROOT"/usr/local/libexec/ula/ula-* 2>/dev/null | grep -oE 'GLIBC_[0-9.]+' | sort -uV | tail -n 1)"
[ -n "$libc" ] || { echo "ERROR: no C library version found in the helpers" >&2; exit 1; }
# Not the disk blocks: their number can change until the files are written out.
size="$(du -sk --apparent-size --exclude=DEBIAN "$ROOT" | cut -f1)"
sed -e "s/@VERSION@/$version/; s/@ARCH@/$arch/; s/@SIZE@/$size/; s/@LIBC@/${libc#GLIBC_}/" \
    "$SRC/packaging/debian/control.in" > "$ROOT/DEBIAN/control"
echo /etc/ula/config.toml > "$ROOT/DEBIAN/conffiles"
(cd "$ROOT" && find etc usr -type f ! -path etc/ula/config.toml -print0 | LC_ALL=C sort -z | xargs -0 md5sum) > "$ROOT/DEBIAN/md5sums"
for script in preinst postinst prerm postrm; do
    sed "s/^PKG_SCRIPT=\"\"\$/PKG_SCRIPT=$script/" "$SRC/scripts/install.sh" > "$ROOT/DEBIAN/$script"
    grep -qx "PKG_SCRIPT=$script" "$ROOT/DEBIAN/$script"
    chmod 0755 "$ROOT/DEBIAN/$script"
done
chmod 0644 "$ROOT/DEBIAN/control" "$ROOT/DEBIAN/conffiles" "$ROOT/DEBIAN/md5sums"

# The same source gives the same package.
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$SRC" log -1 --format=%ct 2>/dev/null || date +%s)}"
export SOURCE_DATE_EPOCH
find "$ROOT" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
deb="$OUT/ula_${version}_$arch.deb"
dpkg-deb --root-owner-group -Zxz --build "$ROOT" "$deb" >/dev/null
rm -rf "${ROOT:?}"
echo "DEB_OK $deb"
