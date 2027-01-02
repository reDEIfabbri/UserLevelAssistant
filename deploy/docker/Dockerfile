FROM golang:1.22-bookworm AS builder

WORKDIR /src
COPY go.mod Makefile ./
COPY cmd ./cmd
COPY internal ./internal
COPY helpers ./helpers

RUN make build-helpers build-go

FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive \
    DISPLAY=:99 \
    ULA_RUN_DIR=/run/ula \
    ULA_STATE_DIR=/var/lib/ula \
    ULA_LOG_DIR=/var/log/ula \
    ULA_WEB_ADDR=127.0.0.1:8420 \
    ULA_ENABLE_VNC=1 \
    ULA_LAUNCH_DEMO_TERM=1

RUN apt-get update && apt-get install -y --no-install-recommends \
    xvfb i3-wm suckless-tools tmux xterm x11-xserver-utils xauth x11vnc ffmpeg \
    git libcap2-bin sudo acl ca-certificates python3 python3-tk man-db libarchive-tools openssl openssh-client \
    && rm -rf /var/lib/apt/lists/*

RUN groupadd -f ula && groupadd -f ula-net && groupadd -f ula-operator && groupadd -f ula-uinput && groupadd -f -r input \
    && useradd --system --no-create-home --shell /usr/sbin/nologin --gid ula-net ulad \
    && useradd --system --create-home --home-dir /home/ula --shell /bin/bash --gid ula ula \
    && usermod -aG video,audio ula \
    && mkdir -p /usr/local/libexec/ula /usr/local/share/man/man1 /usr/local/share/man/man5 /usr/local/share/man/man8 /etc/ula /etc/polkit-1/rules.d \
                /etc/udev/rules.d /etc/nftables.d /etc/systemd/system /etc/tmpfiles.d \
                /var/lib/ula/context /var/lib/ula/workspace /var/lib/ula/config-history.git \
                /var/log/ula/tasks /run/ula /tmp/.X11-unix /var/cache/ula/pkg-local /var/cache/ula/fw-stage \
    && chmod 1777 /tmp/.X11-unix

COPY --from=builder /src/build/bin/ulad /usr/local/sbin/ulad
COPY --from=builder /src/build/bin/ula-worker /usr/local/sbin/ula-worker
COPY --from=builder /src/build/bin/ula-tierc-broker /usr/local/sbin/ula-tierc-broker
COPY --from=builder /src/build/bin/ula /usr/local/bin/ula
COPY --from=builder /src/build/libexec/ula/ /usr/local/libexec/ula/
COPY man/ula.1 /usr/local/share/man/man1/ula.1
COPY man/ula-config.5 /usr/local/share/man/man5/ula-config.5
COPY man/ulad.8 man/ula-worker.8 man/ula-tierc-broker.8 /usr/local/share/man/man8/
COPY scripts/ula-x11-session /usr/local/libexec/ula/ula-x11-session
COPY scripts/ula-x11-panel.py /usr/local/libexec/ula/ula-x11-panel.py
COPY configs/config.toml /etc/ula/config.toml
COPY configs/i3.conf /etc/ula/i3.conf
COPY configs/90-ula.rules.polkit /etc/polkit-1/rules.d/90-ula.rules
COPY configs/90-ula.rules.udev /etc/udev/rules.d/90-ula.rules
COPY configs/90-ula-egress.nft /etc/nftables.d/90-ula-egress.nft
COPY configs/ulad.service /etc/systemd/system/ulad.service
COPY configs/ula-worker.service /etc/systemd/system/ula-worker.service
COPY configs/ula-tierc-broker.service /etc/systemd/system/ula-tierc-broker.service
COPY configs/ula-worker.slice /etc/systemd/system/ula-worker.slice
COPY configs/ula.tmpfiles /etc/tmpfiles.d/ula.conf

RUN chmod 0755 /usr/local/sbin/ulad /usr/local/sbin/ula-worker /usr/local/sbin/ula-tierc-broker /usr/local/bin/ula /usr/local/libexec/ula/ula-x11-session \
    && chmod 0644 /usr/local/share/man/man1/ula.1 /usr/local/share/man/man5/ula-config.5 /usr/local/share/man/man8/ulad.8 /usr/local/share/man/man8/ula-worker.8 /usr/local/share/man/man8/ula-tierc-broker.8 \
    && chown -R root:ula /usr/local/libexec/ula \
    && chmod 0750 /usr/local/libexec/ula/ula-* \
    && chown root:root /usr/local/libexec/ula/ula-etc-snapshot /usr/local/libexec/ula/ula-etc-patch /usr/local/libexec/ula/ula-pkg-install /usr/local/libexec/ula/ula-pkg-local /usr/local/libexec/ula/ula-fw-install /usr/local/libexec/ula/ula-cert-op /usr/local/libexec/ula/ula-fsck /usr/local/libexec/ula/ula-kmod /usr/local/libexec/ula/ula-mount-ctl /usr/local/libexec/ula/ula-recover \
    && chmod 0700 /usr/local/libexec/ula/ula-etc-snapshot /usr/local/libexec/ula/ula-etc-patch /usr/local/libexec/ula/ula-pkg-install /usr/local/libexec/ula/ula-pkg-local /usr/local/libexec/ula/ula-fw-install /usr/local/libexec/ula/ula-cert-op /usr/local/libexec/ula/ula-fsck /usr/local/libexec/ula/ula-kmod /usr/local/libexec/ula/ula-mount-ctl /usr/local/libexec/ula/ula-recover \
    && chmod 0755 /usr/local/libexec/ula/ula-x11-session /usr/local/libexec/ula/ula-x11-panel.py \
    && chgrp ula-uinput /usr/local/libexec/ula/ula-uinput \
    && chgrp input /usr/local/libexec/ula/ula-input-diag \
    && chmod 2750 /usr/local/libexec/ula/ula-uinput /usr/local/libexec/ula/ula-journal /usr/local/libexec/ula/ula-input-diag \
    && { setfacl -m u:ula:rx /usr/local/libexec/ula/ula-uinput /usr/local/libexec/ula/ula-journal /usr/local/libexec/ula/ula-input-diag || true; } \
    && { setcap cap_syslog=ep /usr/local/libexec/ula/ula-dmesg || true; } \
    && { setcap cap_sys_admin=ep /usr/local/libexec/ula/ula-pci-diag || true; } \
    && { setcap cap_net_raw,cap_net_bind_service=ep /usr/local/libexec/ula/ula-net-diag || true; } \
    && { setcap cap_net_admin=ep /usr/local/libexec/ula/ula-net-ctl || true; } \
    && { setcap cap_sys_ptrace,cap_dac_read_search=ep /usr/local/libexec/ula/ula-sock-diag || true; } \
    && { setcap cap_net_admin=ep /usr/local/libexec/ula/ula-fw-diag || true; } \
    && { setcap cap_dac_read_search,cap_sys_rawio,cap_sys_admin=ep /usr/local/libexec/ula/ula-smart-diag || true; } \
    && { setcap cap_dac_read_search=ep /usr/local/libexec/ula/ula-fs-diag || true; } \
    && { setcap cap_sys_ptrace,cap_dac_read_search=p /usr/local/libexec/ula/ula-proc-diag || true; } \
    && { setcap cap_dac_read_search=p /usr/local/libexec/ula/ula-dmi-acpi || true; } \
    && { setcap cap_dac_read_search=p /usr/local/libexec/ula/ula-crash-irq-diag || true; } \
    && { setcap cap_dac_read_search=p /usr/local/libexec/ula/ula-gpu-diag || true; } \
    && { setcap cap_sys_nice=p /usr/local/libexec/ula/ula-rt-test || true; } \
    && { setcap cap_sys_time=p /usr/local/libexec/ula/ula-time-ctl || true; } \
    && { setcap cap_dac_override=p /usr/local/libexec/ula/ula-power-thermal || true; } \
    && { setcap cap_dac_override=p /usr/local/libexec/ula/ula-usb-ctl || true; } \
    && { setcap cap_net_admin=p /usr/local/libexec/ula/ula-bt-ctl || true; } \
    && { setcap cap_dac_read_search=p /usr/local/libexec/ula/ula-av-diag || true; } \
    && chown -R ulad:ula-net /var/lib/ula /var/log/ula /run/ula \
    && chown root:root /var/lib/ula/config-history.git && chmod 0700 /var/lib/ula/config-history.git \
    && chown root:root /var/cache/ula/pkg-local /var/cache/ula/fw-stage && chmod 0711 /var/cache/ula/pkg-local /var/cache/ula/fw-stage \
    && chown ula:ula-net /var/lib/ula/workspace && chmod 0770 /var/lib/ula/workspace \
    && install -m 0600 -o ulad -g ula-net /dev/null /var/lib/ula/secrets.vault

EXPOSE 8420 5900

ENTRYPOINT ["/bin/sh", "-c", "/usr/local/libexec/ula/ula-x11-session start && exec /usr/local/sbin/ulad --config /etc/ula/config.toml"]
