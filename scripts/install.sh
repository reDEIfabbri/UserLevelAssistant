#!/bin/sh
# UserLevelAssistant (ula) Idempotent System Installer & Stager
# Supports Linux Debian/Ubuntu/Kali & Arch/Manjaro, --dry-run, and --destdir <dir>.

set -eu

DRY_RUN=0
DESTDIR=""
SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC_DIR="$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --dry-run)
            DRY_RUN=1; shift ;;
        --destdir)
            DESTDIR="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: install.sh [--dry-run] [--destdir <staging-dir>]"
            exit 0 ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2 ;;
    esac
done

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
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-l2-egress.nft.in" "$ROOT/etc/ula/l2-egress.nft.in"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-l2-egress.service" "$ROOT/etc/systemd/system/ula-l2-egress.service"
    run_cmd rm -f "$ROOT/etc/nftables.d/91-ula-l2-egress.nft"  # earlier wildcard version (failed open on older kernels)
    run_cmd install -m 0644 "$SRC_DIR/configs/ulad.service" "$ROOT/etc/systemd/system/ulad.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-worker.service" "$ROOT/etc/systemd/system/ula-worker.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-tierc-broker.service" "$ROOT/etc/systemd/system/ula-tierc-broker.service"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula-worker.slice" "$ROOT/etc/systemd/system/ula-worker.slice"
    run_cmd install -m 0644 "$SRC_DIR/configs/ula.tmpfiles" "$ROOT/etc/tmpfiles.d/ula.conf"
}

echo "=== UserLevelAssistant Installer (distro=$DISTRO arch=$(uname -m) dry_run=$DRY_RUN destdir=${DESTDIR:-/}) ==="

if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: live installation requires root (use --dry-run or --destdir for unprivileged staging)" >&2
    exit 1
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

    for grp in ula ula-net ula-operator ula-uinput; do
        run_cmd groupadd -f "$grp"
    done
    if [ "$DRY_RUN" -eq 1 ] || ! id -u ulad >/dev/null 2>&1; then
        run_cmd useradd --system --no-create-home --shell /usr/sbin/nologin --gid ula-net ulad
    fi
    if [ "$DRY_RUN" -eq 1 ] || ! id -u ula >/dev/null 2>&1; then
        run_cmd useradd --system --create-home --home-dir /home/ula --shell /bin/bash --gid ula ula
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
fi

stage_tree "${DESTDIR:-}"

if [ -z "$DESTDIR" ]; then
    LIBEXEC="/usr/local/libexec/ula"
    run_cmd chown -R root:ula "$LIBEXEC"
    run_cmd chown root:root "$LIBEXEC/ula-x11-session" "$LIBEXEC/ula-x11-panel.py" "$LIBEXEC/ula-l2-egress"
    # Tier C helpers run only through ula-tierc-broker (root, ulad-only):
    # UID ula must not be able to execute them at all.
    for tierc in ula-etc-snapshot ula-etc-patch ula-pkg-install ula-pkg-local ula-fw-install ula-cert-op ula-fsck; do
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
        run_cmd chmod 2750 "$LIBEXEC/ula-journal" "$LIBEXEC/ula-uinput"
        run_cmd setfacl -m u:ula:rx "$LIBEXEC/ula-journal" "$LIBEXEC/ula-uinput"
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
        [ ! -x "$LIBEXEC/ula-uinput" ] || { chgrp ula-uinput "$LIBEXEC/ula-uinput"; chmod 2750 "$LIBEXEC/ula-uinput"; setfacl -m u:ula:rx "$LIBEXEC/ula-uinput" || true; }
        [ ! -x "$LIBEXEC/ula-journal" ] || { ! getent group systemd-journal >/dev/null 2>&1 || chgrp systemd-journal "$LIBEXEC/ula-journal"; chmod 2750 "$LIBEXEC/ula-journal"; setfacl -m u:ula:rx "$LIBEXEC/ula-journal" || true; }
    fi

    run_cmd chown -R ulad:ula-net /var/lib/ula /var/lib/ula-net
    run_cmd chmod 0755 /var/lib/ula
    run_cmd chmod 0700 /var/lib/ula-net
    run_cmd mkdir -p /var/lib/ula/config-history.git
    run_cmd chown root:root /var/lib/ula/config-history.git
    run_cmd chmod 0700 /var/lib/ula/config-history.git
    run_cmd chown -R ula:ula-net /var/lib/ula/workspace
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
