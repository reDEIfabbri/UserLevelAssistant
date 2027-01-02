#!/bin/sh
# Builds a bootable rescue image (BIOS and UEFI) with ULA from Debian 13.
# Needs root, Debian, live-build, about 6 GB of disk space and the internet.
# It writes only to OUT-DIR, never to a disk or USB stick, and deletes nothing:
# remove OUT-DIR/build-* yourself when nothing is mounted in it any more.
# PROFILE puts settings into the image: a folder, which is then encrypted with a
# passphrase that age asks for (--unencrypted leaves that out), or a file made
# with "ula-rescue-profile export".
# Usage: build.sh ULA.deb OUT-DIR [PROFILE [--unencrypted]]
set -eu
umask 022

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
CHECK="$HERE/../../../scripts/ula-rescue-profile"
usage() { echo "Usage: build.sh ULA.deb OUT-DIR [PROFILE [--unencrypted]]" >&2; exit 2; }
[ "$#" -ge 2 ] && [ "$#" -le 4 ] || usage
[ "$#" -lt 4 ] || [ "$4" = --unencrypted ] || usage
PROFILE=""
if [ "$#" -ge 3 ]; then
    [ ! -f "$3" ] || [ "$#" -eq 3 ] || { echo "ERROR: $3 is encrypted already; --unencrypted needs a folder" >&2; exit 2; }
    [ -f "$3" ] || sh "$CHECK" check "$3"
    PROFILE="$(realpath "$3")"
fi
DEB="$(realpath "$1")"
if ! command -v lb >/dev/null || ! command -v dpkg-deb >/dev/null; then
    echo "ERROR: needs Debian with the package live-build" >&2
    exit 4
fi
[ "$(dpkg-deb -f "$DEB" Package)" = ula ] || { echo "ERROR: $DEB is not the ULA package" >&2; exit 2; }
[ "$(dpkg-deb -f "$DEB" Architecture)" = amd64 ] || { echo "ERROR: only amd64 images can be built" >&2; exit 2; }
[ "$(id -u)" -eq 0 ] || { echo "ERROR: live-build needs root" >&2; exit 1; }
version="$(dpkg-deb -f "$DEB" Version)"
if [ -n "$PROFILE" ] && [ "$#" -eq 3 ] && ! command -v age >/dev/null; then
    echo "ERROR: needs the package age to encrypt the profile" >&2
    exit 4
fi

mkdir -p "$2"
OUT="$(realpath "$2")"
WORK="$(mktemp -d "$OUT/build-XXXXXX")"
chmod 0755 "$WORK"
cd "$WORK"

# First, because it asks for the passphrase.
if [ -n "$PROFILE" ]; then
    mkdir -m 0700 profile
    if [ -f "$PROFILE" ]; then
        echo "Enter the passphrase of $PROFILE to check what is in it."
        sh "$CHECK" check "$PROFILE"
        (umask 077; cp "$PROFILE" profile/profile.age)
    elif [ "$#" -eq 3 ]; then
        tar -c -C "$PROFILE" --owner=0 --group=0 . | age --passphrase --output profile/profile.age
    else
        echo "WARNING: the profile is not encrypted. Everyone who gets hold of the image can read the logins in it." >&2
        (umask 077; tar -c -C "$PROFILE" --owner=0 --group=0 . > profile/profile.tar)
    fi
fi

# Keep the computer's own disks untouched: no swap, no partitions mounted by
# type. The rest is in config/.
args="boot=live components=hostname,locales,tzdata,keyboard-configuration,util-linux username=rescue hostname=ula-rescue systemd.swap=0 systemd.gpt_auto=0 raid=noautodetect noresume"
lb config noauto \
    --distribution trixie \
    --architectures amd64 \
    --archive-areas "main contrib non-free-firmware" \
    --security true --updates true \
    --apt-recommends false \
    --apt-indices false \
    --firmware-chroot false \
    --debian-installer none \
    --binary-images iso-hybrid \
    --bootloaders "grub-pc grub-efi" \
    --uefi-secure-boot enable \
    --memtest memtest86+ \
    --chroot-squashfs-compression-type zstd \
    --iso-volume ULA_RESCUE \
    --iso-application "ULA rescue $version" \
    --iso-publisher "UserLevelAssistant" \
    --bootappend-live "$args quiet" \
    --bootappend-live-failsafe "$args nomodeset noapic noapm nodma nomce nosmp vga=normal"
cp -R "$HERE/config/." config/
# The checkout can be on a file system without permissions.
find config/includes.chroot_after_packages -type d -exec chmod 0755 {} +
find config/includes.chroot_after_packages -type f -exec chmod 0644 {} +
chmod 0755 config/includes.chroot_after_packages/usr/bin/ula-rescue-dashboard
if [ -n "$PROFILE" ]; then
    mkdir -p config/includes.chroot_after_packages/usr/lib/ula-rescue
    (umask 077; cp profile/profile.* config/includes.chroot_after_packages/usr/lib/ula-rescue/)
fi
chmod 0755 config/hooks/normal/9100-ula-rescue.hook.chroot
mkdir -p config/packages.chroot
cp "$DEB" config/packages.chroot/

lb build
iso="$OUT/ula-rescue_${version}_amd64.iso"
if [ -n "$PROFILE" ]; then
    iso="${iso%.iso}_private.iso"
    chmod 0600 live-image-amd64.hybrid.iso
fi
mv live-image-amd64.hybrid.iso "$iso"
cp chroot.packages.live "$iso.packages"
(cd "$OUT" && sha256sum "${iso##*/}" > "${iso##*/}.sha256")
# Whoever used sudo may write the image to a stick.
if [ -n "${SUDO_UID:-}" ]; then chown "$SUDO_UID:${SUDO_GID:-0}" "$iso" "$iso.packages" "$iso.sha256"; fi
echo "ISO_OK $iso"
