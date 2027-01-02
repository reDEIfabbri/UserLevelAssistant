#!/bin/sh
# UserLevelAssistant (ula) Idempotent System Installer & Stager
# Supports Linux Debian/Ubuntu/Kali & Arch/Manjaro, --dry-run, --destdir <dir>,
# and --uninstall [--purge].

set -eu

# packaging/debian/build-deb.sh makes the four scripts of the Debian package
# from this file by setting PKG_SCRIPT (see package_script below), and
# packaging/arch/PKGBUILD the script that pacman's hooks and ula.install run.
PKG_SCRIPT=""

DRY_RUN=0
UNINSTALL=0
PURGE=0
DESTDIR=""
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC_DIR="$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)"

while [ -z "$PKG_SCRIPT" ] && [ "$#" -gt 0 ]; do
    case "$1" in
        --dry-run)
            DRY_RUN=1; shift ;;
        --destdir)
            [ "$#" -ge 2 ] || { echo "--destdir needs a directory" >&2; exit 2; }
            DESTDIR="$2"; shift 2 ;;
        --uninstall)
            UNINSTALL=1; shift ;;
        --purge)
            PURGE=1; shift ;;
        -h|--help)
            echo "Usage: install.sh [--dry-run] [--destdir <staging-dir>]"
            echo "       install.sh --uninstall [--purge] [--dry-run] [--destdir <staging-dir>]"
            echo "  --uninstall  remove the programs, services and rules; keep data, settings and accounts"
            echo "  --purge      also delete tasks, logs, secrets, undo data, settings and the accounts"
            exit 0 ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2 ;;
    esac
done

if [ "$PURGE" -eq 1 ] && [ "$UNINSTALL" -eq 0 ]; then
    echo "--purge works only together with --uninstall" >&2
    exit 2
fi

detect_distro() {
    if [ -r /etc/os-release ]; then
        . /etc/os-release
        echo "${ID:-unknown}"
    else
        uname -s | tr '[:upper:]' '[:lower:]'
    fi
}

DISTRO="$(detect_distro)"

run_cmd() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[DRY-RUN] %s\n' "$*"
    else
        "$@"
    fi
}

stage_tree() {
    ROOT="$1"
    run_cmd mkdir -p \
        "$ROOT/usr/local/sbin" \
        "$ROOT/usr/local/bin" \
        "$ROOT/usr/local/share/man/man1" \
        "$ROOT/usr/local/libexec/ula" \
        "$ROOT/etc/ula" \
        "$ROOT/etc/polkit-1/rules.d" \
        "$ROOT/etc/udev/rules.d" \
        "$ROOT/etc/nftables.d" \
        "$ROOT/etc/systemd/system" \
        "$ROOT/etc/tmpfiles.d" \
        "$ROOT/var/lib/ula/context" \
        "$ROOT/var/lib/ula/workspace" \
        "$ROOT/var/lib/ula-net" \
        "$ROOT/var/log/ula/tasks"

    if [ -f "$SRC_DIR/build/bin/ulad" ]; then
        run_cmd install -m 0755 "$SRC_DIR/build/bin/ulad" "$ROOT/usr/local/sbin/ulad"
    else
        printf '[WARN] build/bin/ulad not built yet; run make build-go first\n'
    fi

    if [ -f "$SRC_DIR/build/bin/ula-worker" ]; then
        run_cmd install -m 0755 "$SRC_DIR/build/bin/ula-worker" "$ROOT/usr/local/sbin/ula-worker"
    else
        printf '[WARN] build/bin/ula-worker not built yet; run make build-go first\n'
    fi

    if [ -f "$SRC_DIR/build/bin/ula-tierc-broker" ]; then
        run_cmd install -m 0755 "$SRC_DIR/build/bin/ula-tierc-broker" "$ROOT/usr/local/sbin/ula-tierc-broker"
    else
        printf '[WARN] build/bin/ula-tierc-broker not built yet; run make build-go first\n'
    fi

    if [ -f "$SRC_DIR/build/bin/ula" ]; then
        run_cmd install -m 0755 "$SRC_DIR/build/bin/ula" "$ROOT/usr/local/bin/ula"
    else
        printf '[WARN] build/bin/ula not built yet; run make build-go first\n'
    fi

    run_cmd install -m 0755 "$SRC_DIR/scripts/ula-rescue-profile" "$ROOT/usr/local/sbin/ula-rescue-profile"

    for page in "$SRC_DIR"/man/*.[0-9]; do
        sec="${page##*.}"
        run_cmd install -d -m 0755 "$ROOT/usr/local/share/man/man$sec"
        run_cmd install -m 0644 "$page" "$ROOT/usr/local/share/man/man$sec/${page##*/}"
    done

    run_cmd install -m 0755 "$SRC_DIR/scripts/ula-x11-session" "$ROOT/usr/local/libexec/ula/ula-x11-session"
    run_cmd install -m 0755 "$SRC_DIR/scripts/ula-l2-egress" "$ROOT/usr/local/libexec/ula/ula-l2-egress"
    run_cmd install -m 0755 "$SRC_DIR/scripts/ula-x11-panel.py" "$ROOT/usr/local/libexec/ula/ula-x11-panel.py"

    if [ -d "$SRC_DIR/build/libexec/ula" ]; then
        for helper in "$SRC_DIR"/build/libexec/ula/ula-*; do
            [ -f "$helper" ] || continue
            bname="$(basename "$helper")"
            run_cmd install -m 0750 "$helper" "$ROOT/usr/local/libexec/ula/$bname"
        done
    fi

    run_cmd install -m 0644 "$SRC_DIR/configs/config.toml" "$ROOT/etc/ula/config.toml"
    run_cmd install -m 0644 "$SRC_DIR/configs/i3.conf" "$ROOT/etc/ula/i3.conf"
    run_cmd install -m 0644 "$SRC_DIR/configs/90-ula.rules.polkit" "$ROOT/etc/polkit-1/rules.d/90-ula.rules"
    run_cmd install -m 0644 "$SRC_DIR/configs/90-ula.rules.udev" "$ROOT/etc/udev/rules.d/90-ula.rules"
    run_cmd install -m 0644 "$SRC_DIR/configs/90-ula-egress.nft" "$ROOT/etc/nftables.d/90-ula-egress.nft"
    run_cmd install -m 0644 "$SRC_DIR/configs/91-ula-connect.nft" "$ROOT/etc/nftables.d/91-ula-connect.nft"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-l2-egress.nft.in" "$ROOT/etc/ula/l2-egress.nft.in"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-l2-egress.service" "$ROOT/etc/systemd/system/ula-l2-egress.service"
    run_cmd rm -f "$ROOT/etc/nftables.d/91-ula-l2-egress.nft"  # earlier wildcard version (failed open on older kernels)
    run_cmd install -m 0644 "$SRC_DIR/configs/ulad.service" "$ROOT/etc/systemd/system/ulad.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-worker.service" "$ROOT/etc/systemd/system/ula-worker.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-tierc-broker.service" "$ROOT/etc/systemd/system/ula-tierc-broker.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-worker.slice" "$ROOT/etc/systemd/system/ula-worker.slice"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula.tmpfiles" "$ROOT/etc/tmpfiles.d/ula.conf"
}

FAILED=0
# Removal goes on after an error, and the exit code reports it.
try() {
    run_cmd "$@" || { echo "[WARN] failed: $*" >&2; FAILED=1; }
}

# An account this installer made: a system account with the expected home. A
# person's account of the same name is left alone.
is_service_account() {
    awk -F: -v u="$1" -v h="$2" '$1 == u && $3 > 0 && $3 < 1000 && (h == "" || $6 == h) { found = 1 } END { exit !found }' /etc/passwd
}

# A repair or package installation must not be cut off half-way.
check_root_jobs() {
    [ "$DRY_RUN" -eq 0 ] || return 0
    for job in ula-fsck ula-recover ula-kmod ula-mount-ctl ula-pkg-install ula-pkg-local ula-fw-install ula-cert-op ula-etc-patch ula-etc-snapsho; do
        if pgrep -u 0 -x "$job" >/dev/null 2>&1; then
            echo "ERROR: a root job of ULA is still running ($job). Wait until it has finished, then try again. Nothing was changed.$1" >&2
            [ "$job" != ula-recover ] || echo "A disk copy can take hours. To stop it: /usr/local/libexec/ula/ula-recover status, then ... stop NAME. The copy can be continued later." >&2
            exit 1
        fi
    done
}

# Images and disks mounted by ula-mount-ctl. Its umount also gives the image
# file back. One that is still in use stops the installer: the workspace gets
# its owner back below, and the kernel must not read an image the AI can change.
unmount_all() {
    if [ "$DRY_RUN" -eq 1 ]; then
        run_cmd "unmount /run/ula/mounts/*"
        return 0
    fi
    for m in /run/ula/mounts/*; do
        grep -q " $m " /proc/self/mountinfo 2>/dev/null || continue
        /usr/local/libexec/ula/ula-mount-ctl umount "${m##*/}" >/dev/null 2>&1 || umount "$m" 2>/dev/null || true
        if grep -q " $m " /proc/self/mountinfo; then
            echo "ERROR: $m is still in use. Unmount it (umount $m), then try again. $1" >&2
            exit 1
        fi
    done
}

# Everything that runs, before anything is removed: the firewall rules must
# outlive the last process of the assistant.
stop_everything() {
    check_root_jobs ""
    if [ "$DRY_RUN" -eq 1 ] || [ -d /run/systemd/system ]; then
        for unit in ulad.service ula-tierc-broker.service ula-worker.service ula-l2-egress.service ula-worker.slice; do
            [ "$DRY_RUN" -eq 1 ] || [ -e "/etc/systemd/system/$unit" ] || continue
            # The package keeps this setting until it is purged.
            [ -n "$PKG_SCRIPT" ] || case "$unit" in ulad.service|ula-tierc-broker.service|ula-worker.service) try systemctl disable "$unit" ;; esac
            try systemctl stop "$unit"
            # One may have started just before its only client, ulad, stopped.
            [ "$unit" != ulad.service ] || check_root_jobs " ulad is stopped; 'systemctl enable --now ulad' starts it again."
        done
    fi
    [ "$DRY_RUN" -eq 1 ] || is_service_account ula /home/ula || return 0
    # Jobs that would start as "ula" later, without the firewall.
    if [ "$DRY_RUN" -eq 1 ] || { command -v crontab >/dev/null 2>&1 && crontab -l -u ula >/dev/null 2>&1; }; then
        try crontab -r -u ula
    fi
    if [ "$DRY_RUN" -eq 0 ] && command -v atq >/dev/null 2>&1; then
        for id in $(atq 2>/dev/null | awk '$NF == "ula" { print $1 }'); do try atrm "$id"; done
    fi
    try rm -f /var/lib/systemd/linger/ula
    if [ "$DRY_RUN" -eq 1 ]; then
        run_cmd pkill -KILL -u ula
        return 0
    fi
    for user in ula ulad ula-app; do
        id -u "$user" >/dev/null 2>&1 || continue
        n=0
        while pgrep -u "$user" >/dev/null 2>&1; do
            [ "$n" -lt 20 ] || { echo "ERROR: processes of user $user do not stop. Nothing was removed." >&2; exit 1; }
            pkill -KILL -u "$user" 2>/dev/null || true
            n=$((n + 1))
            sleep 0.5
        done
    done
}

remove_files() {
    ROOT="$1"
    for f in usr/local/sbin/ulad usr/local/sbin/ula-worker usr/local/sbin/ula-tierc-broker usr/local/sbin/ula-rescue-profile usr/local/bin/ula \
             etc/polkit-1/rules.d/90-ula.rules etc/udev/rules.d/90-ula.rules \
             etc/nftables.d/90-ula-egress.nft etc/nftables.d/91-ula-connect.nft etc/nftables.d/91-ula-l2-egress.nft etc/sudoers.d/90-ula \
             etc/systemd/system/ulad.service etc/systemd/system/ula-worker.service etc/systemd/system/ula-tierc-broker.service \
             etc/systemd/system/ula-l2-egress.service etc/systemd/system/ula-worker.slice etc/tmpfiles.d/ula.conf \
             etc/ula/i3.conf etc/ula/l2-egress.nft.in; do
        { [ "$DRY_RUN" -eq 0 ] && [ ! -e "$ROOT/$f" ]; } || try rm -f "$ROOT/$f"
    done
    for page in "$ROOT"/usr/local/share/man/man[158]/ula.[158] "$ROOT"/usr/local/share/man/man[158]/ulad.[158] "$ROOT"/usr/local/share/man/man[158]/ula-*.[158]; do
        [ ! -e "$page" ] || try rm -f "$page"
    done
    { [ "$DRY_RUN" -eq 0 ] && [ ! -d "$ROOT/usr/local/libexec/ula" ]; } || try rm -rf "$ROOT/usr/local/libexec/ula"
    [ "$PURGE" -eq 1 ] || return 0
    for d in etc/ula var/lib/ula var/lib/ula-net var/lib/ula-app var/lib/ula-fsck var/log/ula var/cache/ula \
             etc/systemd/system/ulad.service.d etc/systemd/system/ula-worker.service.d etc/systemd/system/ula-tierc-broker.service.d; do
        # --one-file-system: never into something mounted below.
        { [ "$DRY_RUN" -eq 0 ] && [ ! -e "$ROOT/$d" ]; } || try rm -rf --one-file-system "$ROOT/$d"
    done
}

remove_accounts() {
    for user in ula ulad ula-app; do
        home=""
        [ "$user" != ula ] || home=/home/ula
        [ "$user" != ula-app ] || home=/var/lib/ula-app
        if [ "$DRY_RUN" -eq 0 ]; then
            id -u "$user" >/dev/null 2>&1 || continue
            if ! is_service_account "$user" "$home"; then
                echo "[WARN] account $user kept: it does not look like the one this installer creates" >&2
                continue
            fi
        fi
        [ "$user" != ula ] || try rm -rf --one-file-system /home/ula
        try userdel "$user"
    done
    for grp in ula ula-net ula-operator ula-uinput ula-app; do
        if [ "$DRY_RUN" -eq 1 ]; then
            run_cmd groupdel "$grp"
        elif getent group "$grp" >/dev/null 2>&1; then
            # Fails, and stays, while an account kept above still uses it.
            try groupdel "$grp"
        fi
    done
}

delete_firewall() {
    for table in "inet ula_egress" "inet ula_connect" "netdev ula_l2_egress"; do
        # shellcheck disable=SC2086 # two words on purpose
        if [ "$DRY_RUN" -eq 1 ] || nft list table $table >/dev/null 2>&1; then try nft delete table $table; fi
    done
}

remove_runtime() {
    try rm -rf --one-file-system /run/ula
    if [ "$DRY_RUN" -eq 1 ] || ! pgrep -x Xvfb >/dev/null 2>&1; then
        try rm -f /tmp/.X99-lock /tmp/.X11-unix/X99
    fi
    if [ "$DRY_RUN" -eq 1 ] || [ -d /run/systemd/system ]; then
        try systemctl daemon-reload
        [ "$DRY_RUN" -eq 1 ] || systemctl reset-failed 'ula*' 2>/dev/null || true
        ! command -v udevadm >/dev/null 2>&1 || try udevadm control --reload
    fi
}

service_uids() {
    for user in ula ulad ula-app; do
        uid="$(id -u "$user" 2>/dev/null)" && printf '%s ' "$user:$uid"
    done
    return 0
}

# A new account could get the same number, and with it these files.
note_leftovers() {
    for entry in $1; do
        left="$(find / /tmp /var /home /dev/shm -xdev -uid "${entry#*:}" -print 2>/dev/null | sort -u | head -n 20)" || true
        [ -z "$left" ] || printf 'NOTE files of the former user %s are left:\n%s\n' "${entry%%:*}" "$left"
    done
}

# Never deleted, also not by --purge: it can be the only copy of a broken disk.
note_kept_copies() {
    [ ! -d /var/lib/ula-recover ] || echo "Kept: /var/lib/ula-recover (copies of disks and recovered files). Look through it and delete it yourself."
}

uninstall() {
    echo "=== UserLevelAssistant Uninstaller (dry_run=$DRY_RUN purge=$PURGE destdir=${DESTDIR:-/}) ==="
    if [ -n "$DESTDIR" ]; then
        remove_files "$DESTDIR"
    else
        if [ "$DRY_RUN" -eq 0 ] && [ "$(id -u)" -ne 0 ]; then
            echo "ERROR: uninstalling requires root (use --dry-run to see what would be removed)" >&2
            exit 1
        fi
        stop_everything
        unmount_all "Nothing was removed; 'systemctl enable --now ula-worker ulad' starts ULA again."
        delete_firewall
        ids="$(service_uids)"
        remove_files ""
        remove_runtime
        [ "$PURGE" -eq 0 ] || remove_accounts
        if [ "$PURGE" -eq 1 ] && [ "$DRY_RUN" -eq 0 ]; then note_leftovers "$ids"; fi
        if [ "$PURGE" -eq 0 ]; then
            echo "Kept: /etc/ula/config.toml, /var/lib/ula (tasks and SECRETS), /var/lib/ula-net, /var/lib/ula-fsck, /var/log/ula, /var/cache/ula, /var/lib/ula-app (logins of AI apps), and the accounts ula, ulad and ula-app."
            echo "Installing again replaces config.toml; the rest is used again. '--uninstall --purge' deletes all of it."
        fi
        note_kept_copies
        echo "Not undone: packages installed with ULA, and changes the assistant made to the system."
    fi
    [ "$FAILED" -eq 0 ] || { echo "UNINSTALL_INCOMPLETE see the warnings above" >&2; exit 1; }
    echo "UNINSTALL_OK dry_run=$DRY_RUN purge=$PURGE destdir=${DESTDIR:-/}"
}

create_accounts() {
    for grp in ula ula-net ula-operator ula-uinput ula-app; do
        run_cmd groupadd -f "$grp"
    done
    if [ "$DRY_RUN" -eq 1 ] || ! id -u ulad >/dev/null 2>&1; then
        run_cmd useradd --system --no-create-home --shell /usr/sbin/nologin --gid ula-net ulad
    fi
    if [ "$DRY_RUN" -eq 1 ] || ! id -u ula >/dev/null 2>&1; then
        run_cmd useradd --system --create-home --home-dir /home/ula --shell /bin/bash --gid ula ula
    fi
    # For the AI apps of `ula connect`. In no other group: it must not reach
    # operator.sock, the helpers or the workspace.
    if [ "$DRY_RUN" -eq 1 ] || ! id -u ula-app >/dev/null 2>&1; then
        run_cmd useradd --system --no-create-home --home-dir /var/lib/ula-app --shell /usr/sbin/nologin --gid ula-app ula-app
    fi
    # Manjaro's /etc/skel/.bashrc (copied to the new home) runs "xhost
    # +local:root", which opens :99 to every local user.
    for rc in .bashrc .bash_profile .profile .xprofile; do
        if [ "$DRY_RUN" -eq 0 ] && [ -f "/home/ula/$rc" ] && [ ! -L "/home/ula/$rc" ] && grep -Eq '^[[:space:]]*xhost[[:space:]]+\+' "/home/ula/$rc"; then
            sed -i -E 's/^[[:space:]]*xhost[[:space:]]+\+/# removed by ULA: &/' "/home/ula/$rc"
            echo "Disabled 'xhost +' in /home/ula/$rc"
        fi
    done
    # Only rfkill. video/audio/render would let UID ula open camera
    # (/dev/video*), framebuffer (/dev/fb*) and microphone (/dev/snd/pcm*)
    # devices; sound/camera metadata comes from the ula-av-diag helper instead.
    if [ "$DRY_RUN" -eq 1 ]; then
        run_cmd usermod -aG rfkill ula
    else
        if getent group rfkill >/dev/null 2>&1; then
            usermod -aG rfkill ula || true
        fi
        # Upgrades: earlier installs added these groups.
        for sgrp in video audio render; do
            if id -nG ula 2>/dev/null | tr ' ' '\n' | grep -qx "$sgrp"; then
                gpasswd -d ula "$sgrp" >/dev/null || true
            fi
        done
    fi
}

set_permissions() {
    LIBEXEC="/usr/local/libexec/ula"
    run_cmd chown -R root:ula "$LIBEXEC"
    run_cmd chown root:root "$LIBEXEC/ula-x11-session" "$LIBEXEC/ula-x11-panel.py" "$LIBEXEC/ula-l2-egress"
    # Tier C helpers run only through ula-tierc-broker (root, ulad-only):
    # UID ula must not be able to execute them at all.
    for tierc in ula-etc-snapshot ula-etc-patch ula-pkg-install ula-pkg-local ula-fw-install ula-cert-op ula-fsck ula-kmod ula-mount-ctl ula-recover; do
        if [ "$DRY_RUN" -eq 1 ] || [ -e "$LIBEXEC/$tierc" ]; then
            run_cmd chown root:root "$LIBEXEC/$tierc"
            run_cmd chmod 0700 "$LIBEXEC/$tierc"
        fi
    done

    if [ "$DRY_RUN" -eq 1 ]; then
        run_cmd setcap cap_syslog=ep "$LIBEXEC/ula-dmesg"
        run_cmd setcap cap_sys_admin=ep "$LIBEXEC/ula-pci-diag"
        run_cmd setcap cap_net_raw,cap_net_bind_service=ep "$LIBEXEC/ula-net-diag"
        run_cmd setcap cap_net_admin=ep "$LIBEXEC/ula-net-ctl"
        run_cmd setcap cap_sys_ptrace,cap_dac_read_search=ep "$LIBEXEC/ula-sock-diag"
        run_cmd setcap cap_net_admin=ep "$LIBEXEC/ula-fw-diag"
        run_cmd setcap cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep "$LIBEXEC/ula-smart-diag"
        run_cmd setcap cap_dac_read_search=ep "$LIBEXEC/ula-fs-diag"
        run_cmd setcap cap_sys_ptrace,cap_dac_read_search=p "$LIBEXEC/ula-proc-diag"
        run_cmd setcap cap_dac_read_search=p "$LIBEXEC/ula-dmi-acpi"
        run_cmd setcap cap_dac_read_search=p "$LIBEXEC/ula-crash-irq-diag"
        run_cmd setcap cap_dac_read_search=p "$LIBEXEC/ula-gpu-diag"
        run_cmd setcap cap_sys_nice=p "$LIBEXEC/ula-rt-test"
        run_cmd setcap cap_sys_time=p "$LIBEXEC/ula-time-ctl"
        run_cmd setcap cap_dac_override=p "$LIBEXEC/ula-power-thermal"
        run_cmd setcap cap_dac_override=p "$LIBEXEC/ula-usb-ctl"
        run_cmd setcap cap_net_admin=p "$LIBEXEC/ula-bt-ctl"
        run_cmd setcap cap_dac_read_search=p "$LIBEXEC/ula-av-diag"
        run_cmd chgrp input "$LIBEXEC/ula-input-diag"
        run_cmd chmod 2750 "$LIBEXEC/ula-journal" "$LIBEXEC/ula-uinput" "$LIBEXEC/ula-input-diag"
        run_cmd setfacl -m u:ula:rx "$LIBEXEC/ula-journal" "$LIBEXEC/ula-uinput" "$LIBEXEC/ula-input-diag"
    else
        [ ! -x "$LIBEXEC/ula-dmesg" ] || setcap cap_syslog=ep "$LIBEXEC/ula-dmesg" || true
        [ ! -x "$LIBEXEC/ula-pci-diag" ] || setcap cap_sys_admin=ep "$LIBEXEC/ula-pci-diag" || true
        [ ! -x "$LIBEXEC/ula-net-diag" ] || setcap cap_net_raw,cap_net_bind_service=ep "$LIBEXEC/ula-net-diag" || true
        [ ! -x "$LIBEXEC/ula-net-ctl" ] || setcap cap_net_admin=ep "$LIBEXEC/ula-net-ctl" || true
        [ ! -x "$LIBEXEC/ula-sock-diag" ] || setcap cap_sys_ptrace,cap_dac_read_search=ep "$LIBEXEC/ula-sock-diag" || true
        [ ! -x "$LIBEXEC/ula-fw-diag" ] || setcap cap_net_admin=ep "$LIBEXEC/ula-fw-diag" || true
        [ ! -x "$LIBEXEC/ula-smart-diag" ] || setcap cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep "$LIBEXEC/ula-smart-diag" || true
        [ ! -x "$LIBEXEC/ula-fs-diag" ] || setcap cap_dac_read_search=ep "$LIBEXEC/ula-fs-diag" || true
        [ ! -x "$LIBEXEC/ula-proc-diag" ] || setcap cap_sys_ptrace,cap_dac_read_search=p "$LIBEXEC/ula-proc-diag" || true
        [ ! -x "$LIBEXEC/ula-dmi-acpi" ] || setcap cap_dac_read_search=p "$LIBEXEC/ula-dmi-acpi" || true
        [ ! -x "$LIBEXEC/ula-crash-irq-diag" ] || setcap cap_dac_read_search=p "$LIBEXEC/ula-crash-irq-diag" || true
        [ ! -x "$LIBEXEC/ula-gpu-diag" ] || setcap cap_dac_read_search=p "$LIBEXEC/ula-gpu-diag" || true
        [ ! -x "$LIBEXEC/ula-rt-test" ] || setcap cap_sys_nice=p "$LIBEXEC/ula-rt-test" || true
        [ ! -x "$LIBEXEC/ula-time-ctl" ] || setcap cap_sys_time=p "$LIBEXEC/ula-time-ctl" || true
        [ ! -x "$LIBEXEC/ula-power-thermal" ] || setcap cap_dac_override=p "$LIBEXEC/ula-power-thermal" || true
        [ ! -x "$LIBEXEC/ula-usb-ctl" ] || setcap cap_dac_override=p "$LIBEXEC/ula-usb-ctl" || true
        [ ! -x "$LIBEXEC/ula-bt-ctl" ] || setcap cap_net_admin=p "$LIBEXEC/ula-bt-ctl" || true
        [ ! -x "$LIBEXEC/ula-av-diag" ] || setcap cap_dac_read_search=p "$LIBEXEC/ula-av-diag" || true
        [ ! -x "$LIBEXEC/ula-uinput" ] || { chgrp ula-uinput "$LIBEXEC/ula-uinput"; chmod 2750 "$LIBEXEC/ula-uinput"; setfacl -m u:ula:rx "$LIBEXEC/ula-uinput" || true; }
        [ ! -x "$LIBEXEC/ula-input-diag" ] || { ! getent group input >/dev/null 2>&1 || chgrp input "$LIBEXEC/ula-input-diag"; chmod 2750 "$LIBEXEC/ula-input-diag"; setfacl -m u:ula:rx "$LIBEXEC/ula-input-diag" || true; }
        [ ! -x "$LIBEXEC/ula-journal" ] || { ! getent group systemd-journal >/dev/null 2>&1 || chgrp systemd-journal "$LIBEXEC/ula-journal"; chmod 2750 "$LIBEXEC/ula-journal"; setfacl -m u:ula:rx "$LIBEXEC/ula-journal" || true; }
    fi

    # Not the files in the workspace: their owner tells what ulad downloaded and
    # what the AI wrote. ula-fetch can only save to a folder that ulad owns; the
    # AI may have put a link there instead.
    run_cmd find /var/lib/ula -path /var/lib/ula/workspace -prune -o -execdir chown -h ulad:ula-net '{}' +
    run_cmd chown -R ulad:ula-net /var/lib/ula-net
    run_cmd chmod 0755 /var/lib/ula
    run_cmd chmod 0700 /var/lib/ula-net
    run_cmd mkdir -p /var/lib/ula/config-history.git
    run_cmd chown root:root /var/lib/ula/config-history.git
    run_cmd chmod 0700 /var/lib/ula/config-history.git
    run_cmd chown -h ula:ula-net /var/lib/ula/workspace
    if [ -d /var/lib/ula/workspace/downloads ] && [ ! -L /var/lib/ula/workspace/downloads ]; then
        run_cmd chown -h ulad:ula-net /var/lib/ula/workspace/downloads
    fi
    # ula-pkg-local / ula-fw-install copy a file here (root-owned) before
    # hashing and installing it, so the AI cannot swap it after approval.
    run_cmd mkdir -p /var/cache/ula/pkg-local /var/cache/ula/fw-stage
    run_cmd chown root:root /var/cache/ula/pkg-local /var/cache/ula/fw-stage
    run_cmd chmod 0711 /var/cache/ula/pkg-local /var/cache/ula/fw-stage
    run_cmd chmod 0770 /var/lib/ula/workspace
    run_cmd chown -R ulad:ula /var/log/ula
    run_cmd chmod 2750 /var/log/ula /var/log/ula/tasks
    # One vault only: /var/lib/ula/secrets.vault (0600 ulad; plaintext, protected
    # by mode + UID separation). Older installs also kept /etc/ula/secrets.vault
    # (root-only, loaded via LoadCredential): merge its entries once, then remove
    # it so no second plaintext copy is left behind.
    if [ "$DRY_RUN" -eq 0 ]; then
        ( umask 077; touch /var/lib/ula/secrets.vault )
        if [ -s /etc/ula/secrets.vault ]; then
            awk -F'[=:]' '
                NR == FNR { if ($0 !~ /^[[:space:]]*(#|$)/) have[$1] = 1; next }
                $0 ~ /^[[:space:]]*(#|$)/ { next }
                !($1 in have) { print; have[$1] = 1 }
            ' /var/lib/ula/secrets.vault /etc/ula/secrets.vault >> /var/lib/ula/secrets.vault
            echo "Migrated /etc/ula/secrets.vault into /var/lib/ula/secrets.vault (existing names kept)"
        fi
        rm -f /etc/ula/secrets.vault
    else
        run_cmd "merge /etc/ula/secrets.vault into /var/lib/ula/secrets.vault, then rm -f /etc/ula/secrets.vault"
    fi
    run_cmd chown ulad:ula-net /var/lib/ula/secrets.vault
    run_cmd chmod 0600 /var/lib/ula/secrets.vault
    # Older installs granted UID ula NOPASSWD sudo for Tier C helpers, which let
    # the AI bypass ulad's approval gate. The broker replaces it: remove it.
    run_cmd rm -f /etc/sudoers.d/90-ula

    if [ "$DRY_RUN" -eq 0 ]; then
        if ! pgrep -x Xvfb >/dev/null 2>&1; then
            rm -f /tmp/.X99-lock /tmp/.X11-unix/X99
        fi
    fi
}

# The packages run the same steps as this installer, at the points where dpkg or
# pacman calls them. These place and remove the files themselves, and keep a
# changed /etc/ula/config.toml.
stop_for_upgrade() {
    check_root_jobs ""
    if [ -d /run/systemd/system ]; then
        for unit in ulad.service ula-tierc-broker.service ula-worker.service; do
            [ -e "/etc/systemd/system/$unit" ] || continue
            systemctl stop "$unit"
            [ "$unit" != ulad.service ] || check_root_jobs ""
        done
    fi
    unmount_all "Nothing was changed."
}

# $1: "restart", or "start" to leave running services, and a repair that the
# broker still runs, alone.
start_enabled() {
    [ -d /run/systemd/system ] || return 0
    systemd-tmpfiles --create /etc/tmpfiles.d/ula.conf || true
    systemctl daemon-reload
    for unit in $UNITS; do
        ! systemctl is-enabled --quiet "$unit" || systemctl "$1" "$unit"
    done
}

configure_package() {
    create_accounts
    mkdir -p /var/lib/ula/context /var/lib/ula/workspace /var/lib/ula-net /var/log/ula/tasks
    rm -f /etc/nftables.d/91-ula-l2-egress.nft
    set_permissions
}

# A hook that fails makes pacman change nothing: run again what was running.
start_after_failure() {
    rc=$?
    [ "$rc" -eq 0 ] || start_enabled start
    exit "$rc"
}

package_script() {
    UNITS="ula-worker.service ula-tierc-broker.service ulad.service"
    case "$PKG_SCRIPT:${1:-}" in
        preinst:install|preinst:upgrade|prerm:upgrade|prerm:failed-upgrade|prerm:deconfigure)
            stop_for_upgrade ;;
        prerm:remove)
            stop_everything
            unmount_all "Nothing was removed."
            delete_firewall ;;
        postinst:configure)
            check_root_jobs "" # only possible with dpkg-reconfigure
            configure_package
            # Only the first time: a service the operator turned off stays off.
            # shellcheck disable=SC2086 # a list
            if [ -z "${2:-}" ] && command -v systemctl >/dev/null 2>&1; then systemctl enable $UNITS; fi
            start_enabled restart ;;
        postinst:abort-*)
            start_enabled start ;;
        postrm:remove)
            remove_runtime
            # Folders of the system that dpkg removes when they are empty.
            mkdir -p /usr/local/bin /usr/local/sbin /usr/local/share/man
            echo "Kept: tasks, SECRETS, logs, settings and the accounts ula and ulad. 'apt purge ula' deletes them." ;;
        postrm:purge)
            PURGE=1
            stop_everything
            ids="$(service_uids)"
            remove_files ""
            for unit in $UNITS; do rm -f /etc/systemd/system/*.wants/"$unit"; done
            rmdir /etc/systemd/system/ula-worker.service.wants 2>/dev/null || true
            remove_accounts
            note_leftovers "$ids"
            note_kept_copies ;;
        pacman:stop_upgrade)
            trap start_after_failure EXIT
            stop_for_upgrade ;;
        pacman:stop_remove)
            trap start_after_failure EXIT
            stop_everything
            unmount_all "Nothing was removed." ;;
        pacman:post_install)
            configure_package
            start_enabled restart
            echo "Start ULA:           sudo systemctl enable --now $UNITS"
            echo "Give yourself access: sudo usermod -aG ula-operator YOUR-NAME" ;;
        pacman:post_upgrade)
            configure_package
            start_enabled restart ;;
        pacman:pre_remove)
            delete_firewall
            if [ -d /run/systemd/system ]; then
                # shellcheck disable=SC2086 # a list
                try systemctl disable $UNITS
            fi
            remove_runtime ;;
    esac
    [ "$FAILED" -eq 0 ] || exit 1
}

if [ -n "$PKG_SCRIPT" ]; then
    package_script "$@"
    exit 0
fi

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && command -v dpkg-query >/dev/null 2>&1; then
    # shellcheck disable=SC2016 # a dpkg-query format
    case "$(dpkg-query -W -f '${db:Status-Abbrev}' ula 2>/dev/null || true)" in
        ?n*|?c*|"") ;;
        *)  echo "ERROR: ULA is installed as the Debian package 'ula'. Use apt to update or remove it (apt remove ula, apt purge ula)." >&2
            exit 1 ;;
    esac
fi

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && command -v pacman >/dev/null 2>&1 && pacman -Qq ula >/dev/null 2>&1; then
    echo "ERROR: ULA is installed as the pacman package 'ula'. Use pacman to update or remove it (pacman -U, pacman -R ula)." >&2
    exit 1
fi

if [ "$UNINSTALL" -eq 1 ]; then
    uninstall
    exit 0
fi

echo "=== UserLevelAssistant Installer (distro=$DISTRO arch=$(uname -m) dry_run=$DRY_RUN destdir=${DESTDIR:-/}) ==="

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: live installation requires root (use --dry-run or --destdir for unprivileged staging)" >&2
    exit 1
fi

if [ -z "$DESTDIR" ]; then
    check_root_jobs "" # restarting the broker below would kill it
    unmount_all "Nothing was changed."
fi

if [ "$DRY_RUN" -eq 1 ] || [ -z "$DESTDIR" ]; then
    case "$DISTRO" in
        debian|ubuntu|kali)
            run_cmd apt-get update
            run_cmd apt-get install -y --no-install-recommends xvfb i3-wm suckless-tools tmux xterm x11-xserver-utils xauth x11vnc ffmpeg git acl libcap2-bin sudo nftables python3-tk
            ;;
        arch|manjaro|artix)
            run_cmd pacman -Sy --needed --noconfirm xorg-server-xvfb i3-wm dmenu tmux xterm xorg-xsetroot xorg-xauth x11vnc ffmpeg git acl libcap sudo nftables tk
            ;;
        *)
            printf '[INFO] Generic/container target (%s): skipping package manager auto-install\n' "$DISTRO"
            ;;
    esac

    create_accounts
fi

stage_tree "${DESTDIR:-}"

if [ -z "$DESTDIR" ]; then
    set_permissions

    if [ "$DRY_RUN" -eq 1 ] || [ -d /run/systemd/system ]; then
        if [ "$DRY_RUN" -eq 1 ]; then
            run_cmd systemd-tmpfiles --create /etc/tmpfiles.d/ula.conf
            run_cmd systemctl daemon-reload
            run_cmd systemctl enable --now ula-worker.service ula-tierc-broker.service ulad.service
        else
            systemd-tmpfiles --create /etc/tmpfiles.d/ula.conf || true
            systemctl daemon-reload
            systemctl enable ula-worker.service ula-tierc-broker.service ulad.service
            systemctl restart ula-worker.service ula-tierc-broker.service ulad.service
        fi
    fi
fi

echo "INSTALL_OK dry_run=$DRY_RUN destdir=${DESTDIR:-/}"
