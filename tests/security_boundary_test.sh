#!/usr/bin/env bash
set -uo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT_DIR/tests/lib/grepq.sh"
PASS=0
FAIL=0

pass() {
    PASS=$((PASS + 1))
    printf '  [PASS] %s\n' "$1"
}

fail() {
    FAIL=$((FAIL + 1))
    printf '  [FAIL] %s :: %s\n' "$1" "$2"
}

assert_exit() {
    local expected="$1"; shift
    local name="$1"; shift
    local rc=0
    "$@" >/dev/null 2>&1 || rc=$?
    if [[ "$rc" -eq "$expected" ]]; then
        pass "$name (exit=$rc)"
    else
        fail "$name" "expected exit=$expected, got exit=$rc"
    fi
}

WORK_DIR="$(mktemp -d /tmp/ula-sec-XXXXXX)"
BIN_DIR="$WORK_DIR/bin"
LIBEXEC_DIR="$WORK_DIR/libexec"
cleanup() { rm -rf "$WORK_DIR"; }
trap cleanup EXIT

mkdir -p "$BIN_DIR" "$LIBEXEC_DIR" "$WORK_DIR/task" "$WORK_DIR/etc" "$WORK_DIR/git"
cp "$ROOT_DIR"/build/bin/ulad "$ROOT_DIR"/build/bin/ula "$ROOT_DIR"/build/bin/ula-tierc-broker "$BIN_DIR"/
cp "$ROOT_DIR"/build/libexec/ula/* "$LIBEXEC_DIR"/
chmod 0755 "$BIN_DIR"/* "$LIBEXEC_DIR"/*

echo "=== Security & Policy Boundary Verification ==="

# 1. Configs, scripts & Docker files exist + valid syntax
CONFIG_FILES=(
    configs/config.toml
    configs/i3.conf
    configs/ula-tierc-broker.service
    configs/90-ula.rules.polkit
    configs/90-ula.rules.udev
    configs/90-ula-egress.nft
    configs/91-ula-connect.nft
    configs/ula-l2-egress.nft.in
    configs/ula-l2-egress.service
    scripts/ula-l2-egress
    configs/ulad.service
    configs/ula-worker.service
    configs/ula-worker.slice
    configs/ula.tmpfiles
    scripts/install.sh
    scripts/ula-x11-session
    deploy/docker/Dockerfile
    deploy/docker/docker-compose.yml
)
for rel in "${CONFIG_FILES[@]}"; do
    if [[ -s "$ROOT_DIR/$rel" ]]; then
        pass "present & non-empty: $rel"
    else
        fail "artifact check" "missing or empty $rel"
    fi
done

# Approval gate: UID ula must have no sudo path to Tier C (ula-tierc-broker replaces it)
if [[ ! -e "$ROOT_DIR/configs/90-ula.sudoers" ]] && \
   ! grep -q 'sudoers.d/90-ula"' "$ROOT_DIR/scripts/install.sh" && \
   grep -q 'rm -f /etc/sudoers.d/90-ula' "$ROOT_DIR/scripts/install.sh" && \
   ! grep -q 'use-sudo' "$ROOT_DIR/configs/ula-worker.service" && \
   ! grep -q '"sudo"' "$ROOT_DIR/cmd/ula-worker/main.go" && \
   grep -q 'Slice=ula-worker.slice' "$ROOT_DIR/configs/ula-tierc-broker.service" && \
   grep -q '^WantedBy=.*ula-worker.service' "$ROOT_DIR/configs/ula-tierc-broker.service" && \
   grep -q -- '--allowed-user ulad' "$ROOT_DIR/configs/ula-tierc-broker.service"; then
    pass "no ula sudoers entry; Tier C runs only via ula-tierc-broker (ulad-only, worker slice)"
else
    fail "Tier C approval path" "sudoers/worker sudo still present or broker unit misconfigured"
fi

if sh -n "$ROOT_DIR/scripts/install.sh" && sh -n "$ROOT_DIR/scripts/ula-x11-session"; then
    pass "POSIX shell syntax clean for install.sh and ula-x11-session"
else
    fail "shell syntax" "sh -n failed on scripts/"
fi

# Uninstalling: processes stop first, then the firewall rules go, then accounts.
UN_ORDER="$(sh "$ROOT_DIR/scripts/install.sh" --uninstall --purge --dry-run 2>&1 | grep -nE 'stop ula-worker|pkill -KILL -u ula|unmount /run/ula/mounts|nft delete table inet|nft delete table netdev|userdel ula$' | sed 's/^[0-9]*:\[DRY-RUN\] //' | tr '\n' '|')"
if [[ "$UN_ORDER" == "systemctl stop ula-worker.service|systemctl stop ula-worker.slice|pkill -KILL -u ula|unmount /run/ula/mounts/*|nft delete table inet ula_egress|nft delete table inet ula_connect|nft delete table netdev ula_l2_egress|userdel ula|" ]]; then
    pass "install.sh --uninstall stops the assistant before it unmounts and removes the firewall rules"
else
    fail "uninstall order" "$UN_ORDER"
fi

# UID ula gets no capture-capable device groups (camera, framebuffer, microphone).
INSTALL_DRY="$(sh "$ROOT_DIR/scripts/install.sh" --dry-run 2>&1 || true)"
if printf '%s\n' "$INSTALL_DRY" | grepq 'usermod -aG rfkill ula$' && \
   ! printf '%s\n' "$INSTALL_DRY" | grepq -E 'usermod .*-aG .*(video|audio|render)' && \
   grep -q 'gpasswd -d ula "$sgrp"' "$ROOT_DIR/scripts/install.sh"; then
    pass "install.sh grants ula only rfkill and drops video/audio/render on upgrade"
else
    fail "ula device groups" "install.sh still grants video/audio/render or lacks upgrade removal"
fi

if ! grep -q 'LoadCredential=ula_vault' "$ROOT_DIR/configs/ulad.service" && \
   ! grep -rq '"/etc/ula/secrets.vault"' "$ROOT_DIR/cmd" "$ROOT_DIR/helpers/tier_c" && \
   grep -q 'NoNewPrivileges=yes' "$ROOT_DIR/configs/ulad.service" && \
   grep -q 'BindPaths=-/tmp/.X11-unix' "$ROOT_DIR/configs/ulad.service" && \
   grep -q 'RuntimeDirectoryPreserve=yes' "$ROOT_DIR/configs/ulad.service" && \
   grep -q 'User=ula' "$ROOT_DIR/configs/ula-worker.service" && \
   grep -q 'Slice=ula-worker.slice' "$ROOT_DIR/configs/ula-worker.service" && \
   grep -q 'dmenu_run' "$ROOT_DIR/configs/i3.conf" && \
   grep -q 'socket cgroupv2 level 2 "ula.slice/ula-worker.slice"' "$ROOT_DIR/configs/90-ula-egress.nft" && \
   ! grep -q 'system.slice/ula-worker.slice' "$ROOT_DIR/configs/90-ula-egress.nft" && \
   grep -q 'meta skuid "ula"' "$ROOT_DIR/configs/90-ula-egress.nft" && \
   grep -q 'ExecStartPre=+/usr/sbin/nft -f /etc/nftables.d/90-ula-egress.nft' "$ROOT_DIR/configs/ula-worker.service" && \
   grep -q 'oifname "lo" tcp sport 5900 ct direction reply accept' "$ROOT_DIR/configs/90-ula-egress.nft" && \
   grep -q 'oifname "lo" ip daddr 127.0.0.1 tcp dport 6099 accept' "$ROOT_DIR/configs/90-ula-egress.nft" && \
   [ "$(grep -n 'tcp dport 3142 accept' "$ROOT_DIR/configs/90-ula-egress.nft" | cut -d: -f1)" -gt "$(grep -n 'meta skuid "ula" counter drop' "$ROOT_DIR/configs/90-ula-egress.nft" | cut -d: -f1)" ] && \
   grep -q -- '--fetch-proxy http://127.0.0.1:3142' "$ROOT_DIR/configs/ula-tierc-broker.service" && \
   ! grep -Eq '^[[:space:]]*[^#[:space:]].*-pidfile' "$ROOT_DIR/scripts/ula-x11-session" && \
   grep -q -- '-noshm' "$ROOT_DIR/scripts/ula-x11-session" && \
   grep -q -- '-u WAYLAND_DISPLAY' "$ROOT_DIR/scripts/ula-x11-session" && \
   grep -q 'ULA_MANAGED_UNITS' "$ROOT_DIR/configs/90-ula.rules.polkit" && \
   grep -q 'return polkit.Result.NO;$' "$ROOT_DIR/configs/90-ula.rules.polkit" && \
   ! grep -q 'indexOf("org.freedesktop.systemd1.") === 0' "$ROOT_DIR/configs/90-ula.rules.polkit"; then
    pass "single vault (no LoadCredential copy), BindPaths, ula-worker.service, dmenu i3.conf, nftables slice egress + VNC reply, clean-env x11vnc, & polkit allowlist markers verified"
else
    fail "policy markers" "missing required security directives in configs/ or scripts/"
fi

# 2. Direct kernel Landlock LSM + seccomp-bpf enforcement negative probe
cat > "$WORK_DIR/sandbox_probe.c" <<'EOF'
#define _GNU_SOURCE
#include "ula_sandbox.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (ula_sandbox_init_no_new_privs() != 0) return 10;

    struct ula_landlock_rule rules[] = {
        { argv[1], ula_ll_ro_mask(), 0 },
    };
    if (ula_sandbox_apply_landlock(rules, 1) != 0) return 11;

    int fd = open("/etc/passwd", O_RDONLY);
    if (fd >= 0 || errno != EACCES) {
        fprintf(stderr, "LANDLOCK_FAIL fd=%d errno=%d\n", fd, errno);
        if (fd >= 0) close(fd);
        return 12;
    }

    if (ula_sandbox_install_seccomp(ULA_SECCOMP_DENY_NET_ALL | ULA_SECCOMP_ALLOW_UNIX) != 0) return 13;

    int us = socket(AF_UNIX, SOCK_STREAM, 0);
    if (us < 0) {
        fprintf(stderr, "SECCOMP_UNIX_FAIL errno=%d\n", errno);
        return 14;
    }
    close(us);

    /* Must be killed with SIGSYS (or return EPERM) when opening AF_INET socket */
    int ns = socket(AF_INET, SOCK_STREAM, 0);
    if (ns >= 0) {
        close(ns);
        return 15;
    }
    return 0;
}
EOF

if gcc -std=gnu11 -O2 -I"$ROOT_DIR/helpers/common" "$WORK_DIR/sandbox_probe.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$WORK_DIR/sandbox_probe" -lm; then
    PROBE_RC=0
    "$WORK_DIR/sandbox_probe" "$WORK_DIR/task" >/dev/null 2>&1 || PROBE_RC=$?
    # SIGSYS -> 128 + 31 = 159 (or 0 if returning EPERM)
    if [[ "$PROBE_RC" -eq 159 || "$PROBE_RC" -eq 0 ]]; then
        pass "kernel Landlock (EACCES on /etc/passwd) + seccomp (blocks AF_INET, allows AF_UNIX) rc=$PROBE_RC"
    else
        fail "kernel sandbox probe" "unexpected rc=$PROBE_RC"
    fi
else
    fail "sandbox probe compile" "gcc failed"
fi

# 3. Helper & daemon security boundary rejections
echo "safe" > "$WORK_DIR/task/step-1.log"
echo "secret=1" > "$WORK_DIR/task/audit.jsonl"
export ULA_TASK_DIR="$WORK_DIR/task"
export ULA_SEE_CACHE="$WORK_DIR/see-cache"

assert_exit 3 "ula-see rejects DISPLAY=:0" env DISPLAY=:0 "$LIBEXEC_DIR/ula-see" --tree
assert_exit 3 "ula-gui rejects DISPLAY=:0" env DISPLAY=:0 "$LIBEXEC_DIR/ula-gui" move 100 100
assert_exit 3 "ula-launch rejects DISPLAY=:0" env DISPLAY=:0 "$LIBEXEC_DIR/ula-launch" --dry-run run xterm
assert_exit 3 "ula-launch blocks bash" "$LIBEXEC_DIR/ula-launch" run bash
assert_exit 3 "ula-launch blocks sudo" "$LIBEXEC_DIR/ula-launch" run sudo
assert_exit 3 "ula-fw-diag blocks flush" "$LIBEXEC_DIR/ula-fw-diag" flush
assert_exit 3 "ula-slice blocks ../ traversal" "$LIBEXEC_DIR/ula-slice" "../audit.jsonl" --lines 1:5
assert_exit 3 "ula-slice blocks direct audit.jsonl" "$LIBEXEC_DIR/ula-slice" audit.jsonl --lines 1:5
mkdir -p "$WORK_DIR/fswork"
assert_exit 3 "ula-fs blocks reading /etc/shadow" "$LIBEXEC_DIR/ula-fs" read /etc/shadow
assert_exit 3 "ula-fs blocks listing /root" "$LIBEXEC_DIR/ula-fs" ls /root
assert_exit 3 "ula-fs blocks writing /etc/evil" env ULA_FS_WRITE_ROOT="$WORK_DIR/fswork" "$LIBEXEC_DIR/ula-fs" write /etc/evil "x"
assert_exit 3 "ula-fs blocks symlink to /etc/ula/secrets.vault" env ULA_FS_WRITE_ROOT="$WORK_DIR/fswork" "$LIBEXEC_DIR/ula-fs" symlink /etc/ula/secrets.vault "$WORK_DIR/fswork/s"
assert_exit 3 "ula-fs blocks hardlink to /etc/shadow" env ULA_FS_WRITE_ROOT="$WORK_DIR/fswork" "$LIBEXEC_DIR/ula-fs" hardlink /etc/shadow "$WORK_DIR/fswork/h"
assert_exit 3 "ula-svc blocks sshd.service" "$LIBEXEC_DIR/ula-svc" restart sshd.service
assert_exit 3 "ula-svc blocks ulad.service" "$LIBEXEC_DIR/ula-svc" stop ulad.service
assert_exit 3 "ula-svc blocks nftables.service" "$LIBEXEC_DIR/ula-svc" stop nftables.service

# Layer 4b: the link-layer egress table (configs/ula-l2-egress.nft.in, loaded
# by scripts/ula-l2-egress with an explicit interface list) must let only ARP,
# LLDP and DHCPDISCOVER frames from the worker user out, with and without
# PACKET_QDISC_BYPASS. Checked in a throwaway user+network namespace, where
# UID 0 is us, so "ula" is replaced by 0. A wildcard device list is not used:
# older kernels load it but attach it to nothing (seen on the CI runners).
if grep -q 'ExecStartPre=-+/usr/local/libexec/ula/ula-l2-egress' "$ROOT_DIR/configs/ula-worker.service" && \
   grep -q 'devices = { @ULA_DEVICES@ }' "$ROOT_DIR/configs/ula-l2-egress.nft.in" && \
   ! grep -q '^[^#]*devices = { "\*" }' "$ROOT_DIR/configs/ula-l2-egress.nft.in" && \
   grep -q 'meta skuid "ula" jump ula_frames' "$ROOT_DIR/configs/ula-l2-egress.nft.in" && \
   ! grep -q '^[^#]*meta skuid != "ula"' "$ROOT_DIR/configs/ula-l2-egress.nft.in" && \
   grep -q '^ACTION=="add|move", SUBSYSTEM=="net", RUN+="/usr/bin/systemctl --no-block restart ula-l2-egress.service"' "$ROOT_DIR/configs/90-ula.rules.udev" && \
   grep -q 'ExecStart=/usr/local/libexec/ula/ula-l2-egress' "$ROOT_DIR/configs/ula-l2-egress.service" && \
   grep -q 'l2-egress.nft.in' "$ROOT_DIR/scripts/install.sh"; then
    pass "link-layer egress table is installed, loaded (non-fatal) by ula-worker.service and reloaded by udev for new interfaces"
else
    fail "link-layer egress wiring" "unit, udev rule, installer or template changed"
fi
if command -v nft >/dev/null 2>&1 && command -v ip >/dev/null 2>&1 && unshare -rn true 2>/dev/null; then
    sed 's/meta skuid "ula"/meta skuid 0/' "$ROOT_DIR/configs/ula-l2-egress.nft.in" > "$WORK_DIR/l2.nft.in"
    L2_OUT="$(unshare -rn sh -c '
        load() { sh "$1" --rules "$2" --print | nft -f -; }
        echo "kernel $(uname -r)"
        ip link set lo up && ip link add va type veth peer name vb && ip link set va up && ip link set vb up || exit 1
        load "$1" "$2" || exit 1
        echo "== va"; python3 "$3" va vb
        ip link add vc type veth peer name vd && ip link set vc up && ip link set vd up
        echo "== vc before reload"; python3 "$3" vc vd
        load "$1" "$2"
        echo "== vc after reload"; python3 "$3" vc vd
    ' sh "$ROOT_DIR/scripts/ula-l2-egress" "$WORK_DIR/l2.nft.in" "$ROOT_DIR/tests/lib/l2_frames.py" 2>&1 || true)"
    ALLOWED="received: ['arp___', 'byp___', 'disc__', 'lldp__']"
    L2_VA="$(printf '%s\n' "$L2_OUT" | sed -n '/^== va$/,/^== /p' | grep '^received:' || true)"
    L2_AFTER="$(printf '%s\n' "$L2_OUT" | sed -n '/^== vc after reload$/,$p' | grep '^received:' || true)"
    if [[ "$L2_VA" == "$ALLOWED" && "$L2_AFTER" == "$ALLOWED" ]]; then
        pass "link-layer egress ($(printf '%s\n' "$L2_OUT" | head -n1)): only ARP, LLDP and DHCPDISCOVER leave (IPv4/IPv6/VLAN/DHCPREQUEST/server replies dropped, bypass too); a reload covers a new interface"
    elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" != "1" && ( "$L2_OUT" == *"Error"* || "$L2_OUT" == *"Operation not supported"* || "$L2_OUT" == *"No such file"* ) ]]; then
        echo "  (skipping link-layer egress behaviour: this kernel/nft cannot load the netdev egress table: $(printf '%s\n' "$L2_OUT" | grep -m1 -i 'error\|not supported\|no such' ))"
    else
        fail "link-layer egress behaviour" "$(printf '%s' "$L2_OUT" | tr '\n' ' ')"
    fi
elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" == "1" ]]; then
    fail "link-layer egress behaviour" "ULA_REQUIRE_NETNS_TESTS=1 but nft, ip or unprivileged user namespaces are unavailable"
else
    echo "  (skipping link-layer egress behaviour: needs nft, ip and unprivileged user namespaces; set ULA_REQUIRE_NETNS_TESTS=1 to fail instead)"
fi

# The same table sees IP packets of ordinary sockets. Found on a Debian 13 VM:
# it dropped forwarded traffic (no socket owner), ula's TTL-1 pings and
# x11vnc's loopback replies. Here "ula" is socket mark 0x55, so a listener can
# be ula while its client is not. The host in between forwards between two
# inner namespaces with the table loaded on all its interfaces.
if command -v nft >/dev/null 2>&1 && command -v ip >/dev/null 2>&1 && command -v nsenter >/dev/null 2>&1 && \
   command -v ping >/dev/null 2>&1 && unshare -rn true 2>/dev/null; then
    sed 's/meta skuid "ula"/meta mark 0x55/' "$ROOT_DIR/configs/ula-l2-egress.nft.in" > "$WORK_DIR/l2mark.nft.in"
    L2IP_OUT="$(unshare -rn bash -c '
        ip link set lo up
        echo 1 > /proc/sys/net/ipv4/ip_forward
        echo "0 0" > /proc/sys/net/ipv4/ping_group_range
        unshare -n sleep 30 & P1=$!
        unshare -n sleep 30 & P2=$!
        sleep 0.3
        ip link add a1 type veth peer name a2 && ip link set a2 netns "$P1" || exit 1
        ip link add b1 type veth peer name b2 && ip link set b2 netns "$P2" || exit 1
        ip addr add 10.1.0.1/24 dev a1 && ip link set a1 up && ip addr add 10.2.0.1/24 dev b1 && ip link set b1 up
        nsenter -t "$P1" -n --preserve-credentials sh -c "ip link set lo up; ip addr add 10.1.0.2/24 dev a2; ip link set a2 up; ip route add default via 10.1.0.1"
        nsenter -t "$P2" -n --preserve-credentials sh -c "ip link set lo up; ip addr add 10.2.0.2/24 dev b2; ip link set b2 up; ip route add default via 10.2.0.1"
        sh "$1" --rules "$2" --print | nft -f - || exit 1
        r() { "$@" >/dev/null 2>&1 && echo pass || echo dropped; }
        echo "forwarded: $(r nsenter -t "$P1" -n --preserve-credentials ping -c1 -W1 10.2.0.2)"
        echo "ttl1-veth: $(r ping -m 85 -c1 -W1 -t1 10.1.0.2)"
        echo "ttl2-veth: $(r ping -m 85 -c1 -W1 -t2 10.1.0.2)"
        echo "ttl1-lo: $(r ping -m 85 -c1 -W1 -t1 127.0.0.1)"
        python3 "$3" 4; python3 "$3" 6
        kill "$P1" "$P2"
    ' bash "$ROOT_DIR/scripts/ula-l2-egress" "$WORK_DIR/l2mark.nft.in" "$ROOT_DIR/tests/lib/l2_lo_tcp.py" 2>&1 || true)"
    L2IP_WANT="forwarded: pass
ttl1-veth: pass
ttl2-veth: dropped
ttl1-lo: pass
lo4-5900-reply: pass
lo4-syn-from-6099: dropped
lo6-5900-reply: pass
lo6-syn-from-6099: dropped"
    if [[ "$L2IP_OUT" == "$L2IP_WANT" ]]; then
        pass "link-layer egress leaves IP alone where Layer 4 decides: forwarded traffic passes, ula's TTL-1 echo (veth, lo) and loopback replies from 5900 pass; TTL 2 and a bare SYN from 6099 are dropped"
    elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" != "1" && ( "$L2IP_OUT" == *"Error"* || "$L2IP_OUT" == *"Operation not supported"* ) ]]; then
        echo "  (skipping link-layer egress IP paths: this kernel/nft cannot load the netdev egress table)"
    else
        fail "link-layer egress IP paths" "$(printf '%s' "$L2IP_OUT" | tr '\n' ' ')"
    fi
elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" == "1" ]]; then
    fail "link-layer egress IP paths" "ULA_REQUIRE_NETNS_TESTS=1 but nft, ip, nsenter, ping or unprivileged user namespaces are unavailable"
fi

# ula-net-diag arp, dhcp-probe and lldp against a fake DHCP server and LLDP
# switch (tests/lib/l2_responder.py) on a veth pair, same namespace setup as
# above. The egress table is loaded for va only, so vc stands for an
# interface that appeared after the last reload.
if command -v nft >/dev/null 2>&1 && command -v ip >/dev/null 2>&1 && unshare -rn true 2>/dev/null; then
    ND_OUT="$(unshare -rn sh -c '
        H="$1"
        ip link set lo up && ip link add va type veth peer name vb && ip link set va up && ip link set vb up || exit 1
        ip addr add 10.9.0.1/24 dev vb
        python3 "$4" vb 10.9.0.1 12 & RP=$!
        sleep 0.3
        echo "== sandbox"; "$H" sandbox-check
        echo "== norule"; "$H" arp va 10.9.0.1; echo "rc=$?"
        sh "$2" --rules "$3" --print | sed "s/devices = {[^}]*}/devices = { \"va\" }/" | nft -f - || exit 1
        echo "== arp"; "$H" arp va 10.9.0.1; echo "rc=$?"
        echo "== arpnone"; "$H" arp va 10.9.0.77; echo "rc=$?"
        echo "== dhcp"; "$H" dhcp-probe va --timeout 2; echo "rc=$?"
        echo "== lldp"; "$H" lldp va --timeout 5; echo "rc=$?"
        ip link add vc type veth peer name vd && ip link set vc up && ip link set vd up
        echo "== uncovered"; "$H" dhcp-probe vc --timeout 1; echo "rc=$?"
        wait $RP
    ' sh "$LIBEXEC_DIR/ula-net-diag" "$ROOT_DIR/scripts/ula-l2-egress" "$WORK_DIR/l2.nft.in" "$ROOT_DIR/tests/lib/l2_responder.py" 2>&1 || true)"
    nd_sec() { printf '%s\n' "$ND_OUT" | sed -n "/^== $1\$/,/^== /p"; }
    ND_FAIL=""
    [[ "$(nd_sec sandbox | grep '^SANDBOX_CHECK')" == "SANDBOX_CHECK packet_all=denied packet_dgram=denied tcp=denied udp=denied unix=denied packet_proto0=allowed qdisc_bypass=denied tx_ring=denied stage2_socket=denied stage2_bind=denied stage2_detach_filter=denied listen_send=denied listen_write=denied listen_dup=denied listen_fcntl_dupfd=denied" ]] || ND_FAIL+=" sandbox-check;"
    nd_sec norule | grepq 'UNAVAILABLE: the link-layer egress rule is not active on va' && nd_sec norule | grepq '^rc=4$' || ND_FAIL+=" no-rule refusal;"
    nd_sec arp | grepq -E '^ARP iface=va target=10\.9\.0\.1 mac=([0-9a-f]{2}:){5}[0-9a-f]{2} rtt_ms=' && nd_sec arp | grepq '^rc=0$' || ND_FAIL+=" arp;"
    nd_sec arpnone | grepq '^ARP iface=va target=10.9.0.77 tx=3 reply=none$' && nd_sec arpnone | grepq '^rc=1$' || ND_FAIL+=" arp no reply;"
    nd_sec dhcp | grepq '^DHCP_OFFER iface=va ip=10.9.0.50 server=10.9.0.1 mask=255.255.255.0 gw=10.9.0.1 dns=10.9.0.1,9.9.9.9 mtu=1400 lease_s=3600 domain="lab?x?yz"$' && \
        nd_sec dhcp | grepq '^DHCP_SUMMARY iface=va offers=1 servers=1 lease_taken=no$' || ND_FAIL+=" dhcp-probe;"
    nd_sec lldp | grepq -E '^LLDP iface=va from=.* port="Gi1/0/12" ttl=120 port_desc="uplink to lab" sys_name="sw\?1\?lab" sys_desc="Test switch \?OS 1.0" mgmt=10.9.0.1 vlan=10$' || ND_FAIL+=" lldp;"
    nd_sec uncovered | grepq 'rule is not active on vc' && nd_sec uncovered | grepq '^rc=4$' || ND_FAIL+=" uncovered interface;"
    # The responder saw exactly one DISCOVER, never a DHCPREQUEST, and only the
    # self-test frame sent while no rule was loaded.
    printf '%s\n' "$ND_OUT" | grepq '^seen: discover=1 request=0 selftest=1 other_ip=0$' || ND_FAIL+=" responder view;"
    if [[ -z "$ND_FAIL" ]]; then
        pass "ula-net-diag arp/dhcp-probe/lldp: seccomp stages refuse other sockets, bypass, rebinding and (lldp) sending; no probe without the egress rule on that interface; one DISCOVER, no REQUEST; network text sanitised"
    elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" != "1" && ( "$ND_OUT" == *"Error"* || "$ND_OUT" == *"Operation not supported"* ) ]]; then
        echo "  (skipping ula-net-diag link-layer probes: this kernel/nft cannot load the netdev egress table)"
    else
        fail "ula-net-diag link-layer probes:$ND_FAIL" "$(printf '%s' "$ND_OUT" | tr '\n' ' ')"
    fi
elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" == "1" ]]; then
    fail "ula-net-diag link-layer probes" "ULA_REQUIRE_NETNS_TESTS=1 but nft, ip or unprivileged user namespaces are unavailable"
fi

# ula-net-diag pmtud against a host in a second network namespace. That host
# answers only echoes sent with TTL 1 and DF (anything else is dropped before
# it can reply), so a wrong TTL or a missing DF fails the test.
#  - silent:  the host drops IP packets above 1420 bytes (a WireGuard-like
#             blackhole); pmtud must report exactly 1420.
#  - vethmtu: the peer's MTU is 1400; veth also takes the 4-byte VLAN
#             allowance, so 1400..1404, and sending fails with ENOBUFS
#             instead of a silent loss.
#  - dgram:   no cap_net_raw, so the unprivileged ICMP socket is used.
#  - none:    no host at that address: rc=1, reply=none.
if command -v nft >/dev/null 2>&1 && command -v ip >/dev/null 2>&1 && command -v nsenter >/dev/null 2>&1 && \
   command -v setpriv >/dev/null 2>&1 && unshare -rn true 2>/dev/null; then
    PM_OUT="$(unshare -rn bash -c '
        H="$1"
        ip link set lo up
        unshare -n sleep 60 & P=$!
        sleep 0.3
        inner() { nsenter -t "$P" -n --preserve-credentials sh -c "$1"; }
        ip link add va type veth peer name vb && ip link set vb netns "$P" || exit 1
        ip addr add 10.9.0.2/24 dev va && ip link set va up
        inner "ip link set lo up; ip addr add 10.9.0.1/24 dev vb; ip link set vb up" || exit 1
        inner "nft -f -" <<"NFT" || exit 1
table ip t {
    chain in {
        type filter hook input priority 0;
        icmp type echo-request ip ttl != 1 drop
        icmp type echo-request ip frag-off & 0x4000 == 0 drop
        ip length > 1420 drop
    }
}
NFT
        sleep 0.3
        echo "== silent"; "$H" pmtud -I va 10.9.0.1; echo "rc=$?"
        inner "nft flush table ip t; nft add rule ip t in icmp type echo-request ip ttl != 1 drop; nft add rule ip t in icmp type echo-request ip frag-off \& 0x4000 == 0 drop; ip link set vb mtu 1400"
        echo "== vethmtu"; "$H" pmtud -I va 10.9.0.1; echo "rc=$?"
        inner "ip link set vb mtu 1500"
        sysctl -qw net.ipv4.ping_group_range="0 0"
        echo "== dgram"; setpriv --bounding-set=-net_raw "$H" pmtud -I va 10.9.0.1; echo "rc=$?"
        echo "== none"; "$H" pmtud -I va 10.9.0.77; echo "rc=$?"
        kill "$P"
    ' bash "$LIBEXEC_DIR/ula-net-diag" 2>&1 || true)"
    pm_sec() { printf '%s\n' "$PM_OUT" | sed -n "/^== $1\$/,/^== /p"; }
    PM_FAIL=""
    pm_sec silent | grepq '^PMTUD iface=va target=10.9.0.1 ttl=1 if_mtu=1500 max_mtu=1420 probes=[0-9]* note="DF packets above 1420 bytes' && pm_sec silent | grepq '^rc=0$' || PM_FAIL+=" silent blackhole;"
    pm_sec vethmtu | grepq -E '^PMTUD iface=va target=10\.9\.0\.1 ttl=1 if_mtu=1500 max_mtu=140[0-4] ' && pm_sec vethmtu | grepq '^rc=0$' || PM_FAIL+=" veth mtu;"
    pm_sec dgram | grepq '^PMTUD iface=va target=10.9.0.1 ttl=1 if_mtu=1500 max_mtu=1500 probes=2$' || PM_FAIL+=" datagram socket;"
    pm_sec none | grepq '^PMTUD iface=va target=10.9.0.77 ttl=1 if_mtu=1500 reply=none ' && pm_sec none | grepq '^rc=1$' || PM_FAIL+=" no reply;"
    if [[ -z "$PM_FAIL" ]]; then
        pass "ula-net-diag pmtud: TTL-1 DF echoes find a silent blackhole (1420) and a peer MTU, with raw and unprivileged ICMP sockets"
    elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" != "1" && ( "$PM_OUT" == *"Operation not permitted"* || "$PM_OUT" == *"Operation not supported"* ) ]]; then
        echo "  (skipping ula-net-diag pmtud: nested network namespaces or nft unavailable here)"
    else
        fail "ula-net-diag pmtud:$PM_FAIL" "$(printf '%s' "$PM_OUT" | tr '\n' ' ')"
    fi
elif [[ "${ULA_REQUIRE_NETNS_TESTS:-0}" == "1" ]]; then
    fail "ula-net-diag pmtud" "ULA_REQUIRE_NETNS_TESTS=1 but nft, ip, nsenter, setpriv or unprivileged user namespaces are unavailable"
fi

echo "demo_psk=secret" > "$WORK_DIR/vault"
echo "k={{ULA_SECRET:demo_psk}}" > "$WORK_DIR/tmpl"
export ULA_TEST_ETC_ROOT="$WORK_DIR/etc/"
export ULA_VAULT_PATH="$WORK_DIR/vault"
assert_exit 3 "ula-etc-patch blocks /etc/shadow" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/shadow" --template "$WORK_DIR/tmpl"
assert_exit 3 "ula-etc-patch blocks /etc/sudoers" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/sudoers" --template "$WORK_DIR/tmpl"
mkdir -p "$WORK_DIR/etc/cron.d" "$WORK_DIR/etc/systemd/system" "$WORK_DIR/etc/modprobe.d" "$WORK_DIR/etc/default"
printf '* * * * * root id\n' > "$WORK_DIR/tmpl-cron"
assert_exit 3 "ula-etc-patch allowlist blocks /etc/cron.d" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/cron.d/x" --template "$WORK_DIR/tmpl-cron"
assert_exit 3 "ula-etc-patch allowlist blocks /etc/systemd/system units" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/systemd/system/x.service" --template "$WORK_DIR/tmpl-cron"
assert_exit 3 "ula-etc-patch allowlist blocks /etc/ld.so.preload" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/ld.so.preload" --template "$WORK_DIR/tmpl-cron"
printf 'install iwlwifi /bin/sh -c id\n' > "$WORK_DIR/tmpl-mod"
assert_exit 3 "ula-etc-patch rejects modprobe install hooks" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/modprobe.d/x.conf" --template "$WORK_DIR/tmpl-mod"
printf 'GRUB_CMDLINE_LINUX="quiet init=/bin/sh"\n' > "$WORK_DIR/tmpl-grub"
assert_exit 3 "ula-etc-patch rejects init= in /etc/default/grub" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/default/grub" --template "$WORK_DIR/tmpl-grub"
# grub-mkconfig sources /etc/default/grub as root: "KEY=v cmd" runs cmd.
printf 'GRUB_TIMEOUT=5 touch %s/pwned\n' "$WORK_DIR" > "$WORK_DIR/tmpl-grubcmd"
assert_exit 3 "ula-etc-patch rejects an unquoted GRUB value with a command after it" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/default/grub" --template "$WORK_DIR/tmpl-grubcmd"
# Package sources (one-line and deb822) and systemd-networkd files.
mkdir -p "$WORK_DIR/etc/apt/sources.list.d" "$WORK_DIR/etc/systemd/network"
etc_try() { # expected exit, title, target below etc, template (printf %b)
    printf '%b' "$4" > "$WORK_DIR/tmpl-fmt"
    rm -f "$WORK_DIR/etc/$3"
    assert_exit "$1" "ula-etc-patch $2" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/$3" --template "$WORK_DIR/tmpl-fmt"
}
KR=/usr/share/keyrings
L=apt/sources.list.d/x.list
D=apt/sources.list.d/x.sources
SRC='Types: deb\nURIs: https://deb.example.org/debian\nSuites: trixie\nComponents: main\n'
etc_try 0 "accepts a one-line source with two system keyrings" $L "deb [arch=amd64 signed-by=$KR/a.gpg,/etc/apt/keyrings/b.asc] https://deb.example.org/debian trixie main\n"
etc_try 3 "rejects a second keyring outside the system folders" $L "deb [signed-by=$KR/a.gpg,/home/ula/evil.gpg] https://deb.example.org/debian trixie main\n"
etc_try 3 "rejects a keyring path with .." $L "deb [signed-by=$KR/../../../home/ula/evil.gpg] https://deb.example.org/debian trixie main\n"
etc_try 0 "accepts a deb822 source" $D "# comment\nEnabled: yes\n${SRC}Architectures: amd64 arm64\nSigned-By: $KR/debian-archive-keyring.gpg\n"
etc_try 0 "accepts Debian's cloud source file" $D "Types: deb deb-src\nURIs: mirror+file:///etc/apt/mirrors/debian.list\nSuites: trixie trixie-updates\nComponents: main\nSigned-By: $KR/debian-archive-keyring.gpg\n\nTypes: deb\nURIs: mirror+file:///etc/apt/mirrors/debian-security.list\nSuites: trixie-security\nComponents: main\n"
etc_try 0 "accepts deb822 values on indented lines" $D "Types: deb\nURIs:\n https://a.example.org/x\n# comment\n http://b.example.org/x\nSuites: ./\n"
for bad in 'Trusted: yes' 'trusted: yes' 'Allow-Insecure: yes' 'Allow-Weak: yes' 'Check-Valid-Until: no' \
           'Signed-By: /home/ula/evil.gpg' "Signed-By: $KR/a.gpg /home/ula/evil.gpg" "Signed-By: $KR/a.gpg\n# c\n /home/ula/evil.gpg" \
           "Signed-By: $KR/../../../home/ula/evil.gpg" 'Signed-By:\n -----BEGIN PGP PUBLIC KEY BLOCK-----' 'Signed-By : /home/ula/evil.gpg' \
           'URIs: file:///tmp/ula-work/repo' 'URIs: mirror+file:///tmp/ula-work/list' 'URIs: mirror+file:///etc/apt/mirrors/../../../home/ula/list' \
           '\nTypes: deb' ' \nSigned-By: /home/ula/evil.gpg' '\r\nTypes: deb' 'Suites: {{ULA_SECRET:demo_psk}}'; do
    etc_try 3 "rejects deb822 '$bad'" $D "$SRC$bad\n"
done
etc_try 3 "rejects an empty deb822 file" $D '# nothing\n'
N=systemd/network/10-x.network
etc_try 0 "accepts a static networkd configuration" $N '# lan\n[Match]\nName=enp1s0\n\n[Network]\nAddress=192.0.2.10/24\nGateway=192.0.2.1\nDNS = 192.0.2.53\n\n[Route]\nDestination=198.51.100.0/24\nGateway=192.0.2.2\n'
[[ "$(stat -c %a "$WORK_DIR/etc/$N" 2>/dev/null)" == 644 ]] && pass "ula-etc-patch keeps .network files readable for networkd" || fail "networkd file mode" "expected 0644"
assert_exit 0 "ula-etc-patch forces 0644 for .network files" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/$N" --template "$WORK_DIR/tmpl-fmt" --mode 0600
[[ "$(stat -c %a "$WORK_DIR/etc/$N" 2>/dev/null)" == 644 ]] || fail "networkd file mode with --mode 0600" "expected 0644"
for bad in '[Address]\nAddress=192.0.2.1/24\nNFTSet=address:inet:ula_egress:allowed' '[DHCPv4]\nNFTSet=address:inet:f:s' \
           '[Network]\nDHCPServer=yes' '[Network]\nIPMasquerade=ipv4' '[Network]\nIPForward=yes' '[Network]\nIPv6SendRA=yes' \
           '[DHCPServer]\nPoolSize=10' '[Network]\nDNS=192.0.2.1 \\\nNFTSet=x' '[network]\nDHCP=yes' 'Unknown=1' \
           '[Network]\nDescription={{ULA_SECRET:demo_psk}}'; do
    etc_try 3 "rejects networkd '$bad'" $N "[Match]\nName=enp1s0\n$bad\n"
done
etc_try 3 "rejects a networkd file without [Match]" $N '[Network]\nDHCP=yes\n'
etc_try 3 "rejects a networkd file with an empty [Match]" $N '[Match]\nName=\n[Network]\nDHCP=yes\n'
etc_try 3 "rejects networkd drop-ins and .netdev files" systemd/network/x.netdev '[NetDev]\nName=x\nKind=bridge\n'
mkdir -p "$WORK_DIR/boot/grub"
printf '#!/bin/sh\n. "%s/etc/default/grub"\necho ok > "$2"\n' "$WORK_DIR" > "$WORK_DIR/fake-mkconfig"; chmod 0755 "$WORK_DIR/fake-mkconfig"
cp "$WORK_DIR/tmpl-grubcmd" "$WORK_DIR/etc/default/grub"
assert_exit 3 "ula-etc-patch --grub-rebuild refuses a live default/grub that would run a command" env ULA_TEST_BOOT_ROOT="$WORK_DIR/boot" ULA_TEST_GRUB_MKCONFIG="$WORK_DIR/fake-mkconfig" "$LIBEXEC_DIR/ula-etc-patch" --grub-rebuild
if [ -e "$WORK_DIR/pwned" ]; then fail "grub-mkconfig never ran the injected command" "$WORK_DIR/pwned exists"; else pass "grub-mkconfig never ran the injected command"; fi
printf 'GRUB_TIMEOUT=5\nGRUB_THEME="/usr/share/grub/themes/x/theme.txt"\nGRUB_PRELOAD_MODULES="part_gpt part_msdos"\n' > "$WORK_DIR/etc/default/grub"
assert_exit 0 "ula-etc-patch --grub-rebuild runs grub-mkconfig on a valid default/grub" env ULA_TEST_BOOT_ROOT="$WORK_DIR/boot" ULA_TEST_GRUB_MKCONFIG="$WORK_DIR/fake-mkconfig" "$LIBEXEC_DIR/ula-etc-patch" --grub-rebuild
# Stock Debian files (grub2 2.06 and 2.12+) run a command substitution in
# GRUB_DISTRIBUTOR; exactly those lines are accepted (found on a Debian 13 VM:
# a rollback to the stock file could not rebuild grub.cfg), nothing similar.
for stock in '`lsb_release -i -s 2> /dev/null || echo Debian`' '`( . /etc/os-release && echo ${NAME} )`'; do
    printf 'GRUB_DEFAULT=0\nGRUB_TIMEOUT=5\nGRUB_DISTRIBUTOR=%s\nGRUB_CMDLINE_LINUX_DEFAULT="quiet"\nGRUB_CMDLINE_LINUX=""\n' "$stock" > "$WORK_DIR/etc/default/grub"
    assert_exit 0 "ula-etc-patch --grub-rebuild accepts the stock Debian line GRUB_DISTRIBUTOR=$stock" env ULA_TEST_BOOT_ROOT="$WORK_DIR/boot" ULA_TEST_GRUB_MKCONFIG="$WORK_DIR/fake-mkconfig" "$LIBEXEC_DIR/ula-etc-patch" --grub-rebuild
    cp "$WORK_DIR/etc/default/grub" "$WORK_DIR/tmpl-grubstock"
    assert_exit 0 "ula-etc-patch accepts a template that keeps GRUB_DISTRIBUTOR=$stock" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/default/grub" --template "$WORK_DIR/tmpl-grubstock"
done
for bad in '`lsb_release -i -s 2> /dev/null || echo Debian`; touch '"$WORK_DIR"'/pwned' '`lsb_release -i -s 2> /dev/null || touch '"$WORK_DIR"'/pwned`' '`( . /etc/os-release && echo ${NAME} ) `' '$(lsb_release -i -s)'; do
    printf 'GRUB_DISTRIBUTOR=%s\n' "$bad" > "$WORK_DIR/etc/default/grub"
    assert_exit 3 "ula-etc-patch --grub-rebuild refuses a GRUB_DISTRIBUTOR that is not a stock line: $bad" env ULA_TEST_BOOT_ROOT="$WORK_DIR/boot" ULA_TEST_GRUB_MKCONFIG="$WORK_DIR/fake-mkconfig" "$LIBEXEC_DIR/ula-etc-patch" --grub-rebuild
done
if [ -e "$WORK_DIR/pwned" ]; then fail "no lookalike GRUB_DISTRIBUTOR ran a command" "$WORK_DIR/pwned exists"; else pass "no lookalike GRUB_DISTRIBUTOR ran a command"; fi
unlink "$WORK_DIR/etc/default/grub"
printf 'options iwlwifi power_save=0\n' > "$WORK_DIR/tmpl-ok"
assert_exit 3 "ula-etc-patch refuses --mode 4755" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/modprobe.d/x.conf" --template "$WORK_DIR/tmpl-ok" --mode 4755
printf 'network={\n identity="{{ULA_SECRET:wifi_psk}}"\n}\n' > "$WORK_DIR/tmpl-ident"
assert_exit 3 "ula-etc-patch refuses secrets outside password keys (identity=)" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/wpa_supplicant.conf" --template "$WORK_DIR/tmpl-ident"
printf 'GRUB_CMDLINE_LINUX="x={{ULA_SECRET:wifi_psk}}"\n' > "$WORK_DIR/tmpl-grubsec"
assert_exit 3 "ula-etc-patch refuses secrets in world-readable targets (grub cmdline)" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/default/grub" --template "$WORK_DIR/tmpl-grubsec"
assert_exit 0 "ula-etc-patch accepts allowlisted modprobe options" "$LIBEXEC_DIR/ula-etc-patch" --target "$WORK_DIR/etc/modprobe.d/x.conf" --template "$WORK_DIR/tmpl-ok"
assert_exit 3 "ula-pkg-install blocks Remv systemd" env ULA_MOCK_DRYRUN_OUTPUT="Remv systemd" "$LIBEXEC_DIR/ula-pkg-install" install -- vim
PKGS64="$(printf 'vim%.0s ' $(seq 64))"
# shellcheck disable=SC2086 # a list of package names
assert_exit 0 "ula-pkg-install accepts 64 packages" "$LIBEXEC_DIR/ula-pkg-install" install -- $PKGS64
# shellcheck disable=SC2086
assert_exit 2 "ula-pkg-install refuses a 65th argument instead of ignoring it" "$LIBEXEC_DIR/ula-pkg-install" install -- $PKGS64 --dry-run
assert_exit 3 "ula-etc-snapshot blocks Layer 5 excluded /etc/shadow" env ULA_GIT_DIR="$WORK_DIR/git" ULA_ETC_ROOT="$WORK_DIR/etc" "$LIBEXEC_DIR/ula-etc-snapshot" diff a1b2c3d --file /etc/shadow

if "$BIN_DIR/ulad" --backend local_lan --strict-local-llm --llm-url https://8.8.8.8/v1 >/dev/null 2>&1; then
    fail "strict_local_llm" "accepted public IP"
else
    pass "ulad strict_local_llm rejects public endpoint https://8.8.8.8/v1"
fi

# --- :99 access control: X cookie + VNC password (no -ac / -nopw) -----------
X11S="$ROOT_DIR/scripts/ula-x11-session"
if ! grep -Eq '^[^#]*Xvfb .* -ac( |$)' "$X11S" && ! grep -Eq '^[^#]*-nopw' "$X11S" && \
   [ "$(grep -c 'Xvfb ":${DISP_IDX}" -screen 0 "$RES" -auth "$XAUTH_FILE"' "$X11S")" -eq 2 ] && \
   [ "$(grep -c -- '-passwdfile "$VNC_PASS_FILE"' "$X11S")" -eq 2 ] && \
   grep -q 'Environment=XAUTHORITY=/run/ula/x11/xauth' "$ROOT_DIR/configs/ula-worker.service"; then
    pass ":99 requires an MIT-MAGIC-COOKIE and VNC requires a password"
else
    fail ":99 access control" "Xvfb -ac / x11vnc -nopw still present or XAUTHORITY not wired"
fi

# --- ula-tierc-broker rejects peers other than the allowed user --------------
BROKER_BIN="$BIN_DIR/ula-tierc-broker"
if [[ -x "$BROKER_BIN" ]]; then
    BSOCK="$WORK_DIR/tierc.sock"
    # Allowed user = some other account: our own UID must be rejected.
    "$BROKER_BIN" --sock "$BSOCK" --libexec-dir "$LIBEXEC_DIR" --allowed-user nobody >/dev/null 2>&1 &
    BPID=$!
    for _ in 1 2 3 4 5 6 7 8 9 10; do [[ -S "$BSOCK" ]] && break; sleep 0.1; done
    if curl -s --max-time 3 --unix-socket "$BSOCK" -X POST -d '{"tool":"ula-etc-snapshot","args":["list"]}' \
            http://unix/v1/exec 2>/dev/null | grepq exit_code; then
        fail "tierc broker peer auth" "accepted a job from a non-allowed UID"
    else
        pass "ula-tierc-broker rejects jobs from non-ulad peers"
    fi
    kill "$BPID" 2>/dev/null; wait "$BPID" 2>/dev/null || true
    rm -f "$BSOCK"
    # Allowed user = us: non-Tier-C tools must still be refused.
    "$BROKER_BIN" --sock "$BSOCK" --libexec-dir "$LIBEXEC_DIR" --allowed-user "$(id -un)" >/dev/null 2>&1 &
    BPID=$!
    for _ in 1 2 3 4 5 6 7 8 9 10; do [[ -S "$BSOCK" ]] && break; sleep 0.1; done
    if curl -s --max-time 3 --unix-socket "$BSOCK" -X POST -d '{"tool":"ula-see","args":["--tree"]}' \
            http://unix/v1/exec 2>/dev/null | grepq '"exit_code":3'; then
        pass "ula-tierc-broker refuses non-Tier-C helpers"
    else
        fail "tierc broker allowlist" "ran or mishandled a non-Tier-C helper"
    fi
    kill "$BPID" 2>/dev/null; wait "$BPID" 2>/dev/null || true
else
    fail "tierc broker" "missing $BROKER_BIN (run make build-go)"
fi

# --- Landlock must fail closed for privileged helpers -------------------------
LLFC_BIN="$WORK_DIR/landlock_failclosed"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/landlock_failclosed.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$LLFC_BIN" -lm -ldl; then
    if "$LLFC_BIN" allow >/dev/null; then
        pass "Landlock unavailable: unprivileged Tier A helper degrades gracefully"
    else
        fail "Landlock unprivileged degrade" "ula_sandbox_apply_landlock refused an unprivileged process"
    fi
    if command -v unshare >/dev/null 2>&1 && unshare -r true 2>/dev/null; then
        if unshare -r "$LLFC_BIN" deny >/dev/null 2>&1; then
            pass "Landlock unavailable: privileged helper fails closed"
        else
            fail "Landlock fail-closed" "privileged process ran without Landlock"
        fi
    else
        echo "SKIP: Landlock fail-closed (user namespaces unavailable)"
    fi
else
    fail "Landlock fail-closed harness" "could not compile tests/c/landlock_failclosed.c"
fi

# --- Capability-holding /proc scanners can open directories only --------------
ODO_BIN="$WORK_DIR/open_dirs_only"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/open_dirs_only.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$ODO_BIN" -lm -ldl && ODO_OUT="$("$ODO_BIN" 2>&1)"; then
    pass "seccomp OPEN_DIRS_ONLY: /proc/<pid>/fd listable, environ/mem/regular files unopenable"
else
    fail "seccomp OPEN_DIRS_ONLY" "${ODO_OUT:-could not compile tests/c/open_dirs_only.c}"
fi
PD_BIN="$WORK_DIR/proc_diag"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/proc_diag.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$PD_BIN" -lm -ldl && PD_OUT="$("$PD_BIN" "$WORK_DIR/proc_diag.lock" 2>&1)"; then
    pass "ula-proc-diag: lock and holder attributed to the right process; signals denied"
else
    fail "ula-proc-diag" "${PD_OUT:-could not compile tests/c/proc_diag.c}"
fi
PC_BIN="$WORK_DIR/pkg_check"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/pkg_check.c" \
        "$ROOT_DIR"/helpers/common/{ula_sandbox,ula_pkg,ula_sha256}.c -o "$PC_BIN" -lm -ldl && \
    PC_OUT="$("$PC_BIN" "$WORK_DIR/sources.list" 2>&1)"; then
    pass "ula-pkg-install check: plan and sizes parsed; sources trusted without a signature found"
else
    fail "ula-pkg-install check" "${PC_OUT:-could not compile tests/c/pkg_check.c}"
fi
TR_BIN="$WORK_DIR/tool_run"; mkdir -p "$WORK_DIR/tool_run.d"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/tool_run.c" \
        "$ROOT_DIR"/helpers/common/{ula_sandbox,ula_tool}.c -o "$TR_BIN" -lm -ldl && \
    TR_OUT="$("$TR_BIN" "$WORK_DIR/tool_run.d" 2>&1)"; then
    pass "stock tools run confined (one path, fixed environment); a check stops at the timeout, a repair is never cut short"
else
    fail "confined stock tools" "${TR_OUT:-could not compile tests/c/tool_run.c}"
fi
DM_BIN="$WORK_DIR/dmi_acpi"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/dmi_acpi.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$DM_BIN" -lm -ldl && DM_OUT="$("$DM_BIN" 2>&1)"; then
    pass "ula-dmi-acpi: tables read correctly, no serial numbers, damaged tables survived"
else
    fail "ula-dmi-acpi" "${DM_OUT:-could not compile tests/c/dmi_acpi.c}"
fi
CI_BIN="$WORK_DIR/crash_irq_diag"
mkdir -p "$WORK_DIR/crash_irq"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/crash_irq_diag.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$CI_BIN" -lm -ldl && CI_OUT="$("$CI_BIN" "$WORK_DIR/crash_irq" 2>&1)"; then
    pass "ula-crash-irq-diag: crash found, no addresses or command line, nothing writable"
else
    fail "ula-crash-irq-diag" "${CI_OUT:-could not compile tests/c/crash_irq_diag.c}"
fi
PT_BIN="$WORK_DIR/power_thermal"
mkdir -p "$WORK_DIR/power_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/power_thermal.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$PT_BIN" -lm -ldl && PT_OUT="$("$PT_BIN" "$WORK_DIR/power_sys" 2>&1)"; then
    pass "ula-power-thermal: sensors and battery read, no serial number; a refused setting is undone; only its own files writable"
else
    fail "ula-power-thermal" "${PT_OUT:-could not compile tests/c/power_thermal.c}"
fi
UC_BIN="$WORK_DIR/usb_ctl"
mkdir -p "$WORK_DIR/usb_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/usb_ctl.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$UC_BIN" -lm -ldl && UC_OUT="$("$UC_BIN" "$WORK_DIR/usb_sys" 2>&1)"; then
    pass "ula-usb-ctl: input devices, hubs, blocked devices, Bluetooth keyboards and unchecked disks refused; one ioctl allowed"
else
    fail "ula-usb-ctl" "${UC_OUT:-could not compile tests/c/usb_ctl.c}"
fi
BT_BIN="$WORK_DIR/bt_ctl"
mkdir -p "$WORK_DIR/bt_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/bt_ctl.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$BT_BIN" -lm -ldl && BT_OUT="$("$BT_BIN" "$WORK_DIR/bt_sys" 2>&1)"; then
    pass "ula-bt-ctl: the kernel passes scan results but no pairing keys; Bluetooth keyboards protect the adapter; only HCI sockets"
else
    fail "ula-bt-ctl" "${BT_OUT:-could not compile tests/c/bt_ctl.c}"
fi
AV_BIN="$WORK_DIR/av_diag"
mkdir -p "$WORK_DIR/av_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/av_diag.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$AV_BIN" -lm -ldl && AV_OUT="$("$AV_BIN" "$WORK_DIR/av_sys" 2>&1)"; then
    pass "ula-av-diag: no node that carries sound can be opened; recording, streaming and changing kill the process"
else
    fail "ula-av-diag" "${AV_OUT:-could not compile tests/c/av_diag.c}"
fi
ID_BIN="$WORK_DIR/input_diag"
mkdir -p "$WORK_DIR/input_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/input_diag.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$ID_BIN" -lm -ldl && ID_OUT="$("$ID_BIN" "$WORK_DIR/input_sys" 2>&1)"; then
    pass "ula-input-diag: with a device open, no way to read events, held keys or switches; serial numbers and addresses stay out"
else
    fail "ula-input-diag" "${ID_OUT:-could not compile tests/c/input_diag.c}"
fi
GD_BIN="$WORK_DIR/gpu_diag"
mkdir -p "$WORK_DIR/gpu_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/gpu_diag.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$GD_BIN" -lm -ldl && GD_OUT="$("$GD_BIN" "$WORK_DIR/gpu_sys" 2>&1)"; then
    pass "ula-gpu-diag: no video memory, no reset files; serial numbers, program names and addresses stay out"
else
    fail "ula-gpu-diag" "${GD_OUT:-could not compile tests/c/gpu_diag.c}"
fi
RT_BIN="$WORK_DIR/rt_test"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/rt_test.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$RT_BIN" -lm -ldl && RT_OUT="$("$RT_BIN" 2>&1)"; then
    pass "ula-rt-test: the real-time process can only sleep, and renice reaches one process with one value"
else
    fail "ula-rt-test" "${RT_OUT:-could not compile tests/c/rt_test.c}"
fi
TC_BIN="$WORK_DIR/time_ctl"
mkdir -p "$WORK_DIR/time_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/time_ctl.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$TC_BIN" -lm -ldl && TC_OUT="$("$TC_BIN" "$WORK_DIR/time_sys" 2>&1)"; then
    pass "ula-time-ctl: only forward, only to a time that ula cannot forge, and no other clock"
else
    fail "ula-time-ctl" "${TC_OUT:-could not compile tests/c/time_ctl.c}"
fi
KM_BIN="$WORK_DIR/kmod"
mkdir -p "$WORK_DIR/kmod_sys"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/kmod.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$KM_BIN" -lm -ldl && KM_OUT="$("$KM_BIN" "$WORK_DIR/kmod_sys" 2>&1)"; then
    pass "ula-kmod: only trusted files, no forced load or removal, drivers of disks and keyboards stay, reload puts the driver back"
else
    fail "ula-kmod" "${KM_OUT:-could not compile tests/c/kmod.c}"
fi
MC_BIN="$WORK_DIR/mount_ctl"
mkdir -p "$WORK_DIR/mount_ws"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/mount_ctl.c" \
        "$ROOT_DIR/helpers/common/ula_sandbox.c" -o "$MC_BIN" -lm -ldl && MC_OUT="$("$MC_BIN" "$WORK_DIR/mount_ws" 2>&1)"; then
    pass "ula-mount-ctl: no links, foreign or open images, or fixed disks; the process outside Landlock can only attach and detach"
else
    fail "ula-mount-ctl" "${MC_OUT:-could not compile tests/c/mount_ctl.c}"
fi
RC_BIN="$WORK_DIR/recover"
mkdir -p "$WORK_DIR/recover_dir"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/recover.c" \
        "$ROOT_DIR"/helpers/common/ula_{sandbox,tool,pkg,sha256}.c -o "$RC_BIN" -lm -ldl && RC_OUT="$("$RC_BIN" "$WORK_DIR/recover_dir" 2>&1)"; then
    pass "ula-recover: only numbers leave it, a run ends when it is stopped or the target is full, and the tool never outlives its supervisor"
else
    fail "ula-recover" "${RC_OUT:-could not compile tests/c/recover.c}"
fi
SG_BIN="$WORK_DIR/stress"
mkdir -p "$WORK_DIR/stress_cg"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/stress.c" \
        "$ROOT_DIR"/helpers/common/{ula_sandbox,ula_tool}.c -o "$SG_BIN" -lm -ldl && SG_OUT="$("$SG_BIN" "$WORK_DIR/stress_cg" 2>&1)"; then
    pass "ula-stress: only a complete test counts as ok, and it stays below the memory limit of the slice"
else
    fail "ula-stress" "${SG_OUT:-could not compile tests/c/stress.c}"
fi
AU_BIN="$WORK_DIR/aur"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/aur.c" \
        "$ROOT_DIR"/helpers/common/{ula_sandbox,ula_tool}.c -o "$AU_BIN" -lm -ldl && AU_OUT="$("$AU_BIN" 2>&1)"; then
    pass "ula-aur: only single files as sources, and a build leaves no process behind"
else
    fail "ula-aur" "${AU_OUT:-could not compile tests/c/aur.c}"
fi
PV_BIN="$WORK_DIR/pkg_verify"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" "$ROOT_DIR/tests/c/pkg_verify.c" \
        "$ROOT_DIR"/helpers/common/{ula_sandbox,ula_tool}.c -o "$PV_BIN" -lm -ldl && PV_OUT="$("$PV_BIN" 2>&1)"; then
    pass "ula-pkg-verify: damaged, missing, config and unreadable files told apart (dpkg, pacman)"
else
    fail "ula-pkg-verify parsing" "${PV_OUT:-could not compile tests/c/pkg_verify.c}"
fi
DA_BIN="$WORK_DIR/deny_admin"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/deny_admin.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$DA_BIN" -lm -ldl && DA_OUT="$("$DA_BIN" 2>&1)"; then
    pass "seccomp DENY_ADMIN: namespaces, mount, bpf, modules, handle opens refused (ula-pci-diag holds CAP_SYS_ADMIN for open() only)"
else
    fail "seccomp DENY_ADMIN" "${DA_OUT:-could not compile tests/c/deny_admin.c}"
fi
# ula-smart-diag holds capabilities that could erase a disk: the child that
# keeps one may only send its fixed read commands, and the decoder must stay
# correct on failing, corrupt and random answers without leaking the serial.
SD_BIN="$WORK_DIR/smart_diag"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/smart_diag.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$SD_BIN" -lm -ldl && "$SD_BIN" > "$WORK_DIR/smart.out" 2> "$WORK_DIR/smart.err" && \
    ! grep -qi 'serial' "$WORK_DIR/smart.out" && ! LC_ALL=C grep -q '[^ -~]' "$WORK_DIR/smart.out" && \
    grep -q 'health=PASSED temp=38C reallocated=24 pending=8 power_on_hrs=14210' "$WORK_DIR/smart.out" && \
    grep -q 'below threshold: reallocated_sectors' "$WORK_DIR/smart.out"; then
    pass "ula-smart-diag: command child limited to one ioctl and its pipe; decoder verified on synthetic disks"
else
    fail "ula-smart-diag" "$(grep FAIL "$WORK_DIR/smart.err" 2>/dev/null || echo 'compile error or unexpected report')"
fi
# ula-fs-diag can open any disk: its reader must not get past the first MiB, and
# the decoder must stay correct on damaged and random headers.
FD_BIN="$WORK_DIR/fs_diag"
if ${CC:-cc} ${ULA_TEST_CFLAGS:-} -std=gnu11 -Wall -Wextra -Werror -I"$ROOT_DIR/helpers/common" \
        "$ROOT_DIR/tests/c/fs_diag.c" "$ROOT_DIR/helpers/common/ula_sandbox.c" \
        -o "$FD_BIN" -lm -ldl && "$FD_BIN" > "$WORK_DIR/fs.out" 2> "$WORK_DIR/fs.err" && \
    ! LC_ALL=C grep -q '[^ -~]' "$WORK_DIR/fs.out" && \
    grep -q 'type=ext4 .* label=a_WARN_b_1m .* state=clean errors=0' "$WORK_DIR/fs.out" && \
    grep -q 'type=ambiguous candidates=zfs_member,ext$' "$WORK_DIR/fs.out" && grep -q 'type=zfs_member pool=tank$' "$WORK_DIR/fs.out" && \
    grep -q 'type=bitlocker$' "$WORK_DIR/fs.out" && ! grep -q 'type=vfat' "$WORK_DIR/fs.out" && \
    grep -q 'state=errors errors=7' "$WORK_DIR/fs.out" && grep -q '^LVM_LV name=home$' "$WORK_DIR/fs.out"; then
    pass "ula-fs-diag: reader limited to the first MiB of one device; decoder verified on synthetic headers"
else
    fail "ula-fs-diag" "$(grep FAIL "$WORK_DIR/fs.err" 2>/dev/null || echo 'compile error or unexpected report')"
fi
# A listener owned by this test's UID must be attributed to its PID (the scan
# runs before Landlock, which would otherwise hide every owner).
python3 -c 'import socket,time,sys; s=socket.socket(); s.bind(("127.0.0.1",0)); s.listen(); print(s.getsockname()[1], flush=True); time.sleep(5)' > "$WORK_DIR/listen.port" &
LISTEN_PID=$!
for _ in $(seq 1 40); do [[ -s "$WORK_DIR/listen.port" ]] && break; sleep 0.05; done
LPORT="$(cat "$WORK_DIR/listen.port" 2>/dev/null || true)"
SOCK_OUT="$("$LIBEXEC_DIR/ula-sock-diag" --listen --tcp --port "${LPORT:-1}" 2>&1 || true)"
kill "$LISTEN_PID" 2>/dev/null; wait "$LISTEN_PID" 2>/dev/null
if [[ -n "$LPORT" && "$SOCK_OUT" == *":$LPORT pid=$LISTEN_PID comm=python3"* ]]; then
    pass "ula-sock-diag attributes a listener to its PID (scanner child, then caps dropped + Landlock)"
else
    fail "ula-sock-diag owner resolution" "port=$LPORT pid=$LISTEN_PID out=$SOCK_OUT"
fi

# --- ULA Connect: the app reaches the internet, but nothing local -----------
if command -v nft >/dev/null 2>&1 && unshare -rn ip link add d0 type dummy 2>/dev/null; then
    sed 's#meta skuid != "ula-app"#meta skuid != 0#' "$ROOT_DIR/configs/91-ula-connect.nft" > "$WORK_DIR/connect.nft"
    cat > "$WORK_DIR/connect-probe.py" <<'PYEOF'
import socket
l = socket.socket(); l.bind(("127.0.0.1", 8420)); l.listen(1)
# Nobody answers on the dummy interface: a timeout means "sent", an error "rejected".
for host, port in (("127.0.0.1", 8420), ("192.168.7.1", 443), ("10.0.0.1", 80), ("100.100.1.1", 443), ("169.254.169.254", 80),
                   ("203.0.113.1", 22), ("203.0.113.1", 443), ("fd00::1", 443), ("2001:db8::1", 443)):
    c = socket.socket(socket.AF_INET6 if ":" in host else socket.AF_INET); c.settimeout(0.5)
    try:
        c.connect((host, port)); r = "open"
    except socket.timeout:
        r = "sent"
    except OSError:
        r = "rejected"
    print(f"{host} {port} {r}")
PYEOF
    CONNECT_OUT="$(unshare -rn sh -c "ip link set lo up && ip link add d0 type dummy && ip link set d0 up && ip addr add 198.51.100.2/24 dev d0 && \
        ip -6 addr add 2001:db8:1::2/64 dev d0 nodad && ip route add default dev d0 && ip -6 route add default dev d0 && \
        nft -f '$WORK_DIR/connect.nft' && nft -f '$WORK_DIR/connect.nft' && python3 '$WORK_DIR/connect-probe.py' && nft list table inet ula_connect" 2>&1)"
    # A rejected IPv6 packet gives no error here, so that one is read from the counter.
    if [[ "$(grep -c ' rejected$' <<<"$CONNECT_OUT")" -eq 6 && \
          "$(grep 'ip6 daddr' <<<"$CONNECT_OUT")" == *"counter packets 1 "* && \
          "$CONNECT_OUT" == *"203.0.113.1 443 sent"* && "$CONNECT_OUT" == *"2001:db8::1 443 sent"* ]]; then
        pass "ULA Connect: the app's user reaches the internet on ports 80/443, but not this computer or private networks"
    else
        fail "ULA Connect firewall" "$CONNECT_OUT"
    fi
else
    echo "SKIP: ULA Connect firewall (needs nft, user namespaces and dummy interfaces)"
fi

# --- Egress ruleset really drops worker TCP (isolated network namespace) -----
if command -v nft >/dev/null 2>&1 && command -v unshare >/dev/null 2>&1 && unshare -rn true 2>/dev/null; then
    NFT_TEST="$WORK_DIR/egress-test.nft"
    # Inside the user namespace we are UID/GID 0, so match that instead of "ula".
    sed -e 's#meta skuid "ula"#meta skuid 0#' -e 's#"ula-net"#65534#' \
        -e "s#ula.slice/ula-worker.slice#$(cut -d: -f3 /proc/self/cgroup | sed 's#^/##' | cut -d/ -f1-2)#" \
        "$ROOT_DIR/configs/90-ula-egress.nft" > "$NFT_TEST"
    cat > "$WORK_DIR/tcp-probe.py" <<'PYEOF'
import socket, sys
# Listeners are created before the probe; the ruleset only filters output.
ls = {}
for port in (3142, 6098, 6099):
    l = socket.socket(); l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    l.bind(("127.0.0.1", port)); l.listen(1); ls[port] = l
for port in (3142, 6098, 6099):
    c = socket.socket(); c.settimeout(1.0)
    try:
        c.connect(("127.0.0.1", port)); print(f"TCP{port}=open")
    except OSError:
        print(f"TCP{port}=blocked")
# ICMP: only TTL 1 (on-link) may leave; a dropped packet makes sendto fail
# with EPERM. Protocol 253 (experimental) stands in for UDP-Lite/SCTP/raw IP.
echo = bytes([8, 0, 0xf7, 0xff, 0, 0, 0, 0])  # type 8, checksum over zero id/seq
for name, proto, ttl, pkt in (("ICMP_TTL64", socket.IPPROTO_ICMP, 64, echo),
                              ("ICMP_TTL1", socket.IPPROTO_ICMP, 1, echo),
                              ("RAW253", 253, 64, b"x")):
    r = socket.socket(socket.AF_INET, socket.SOCK_RAW, proto)
    r.setsockopt(socket.IPPROTO_IP, socket.IP_TTL, ttl)
    try:
        r.sendto(pkt, ("127.0.0.1", 0)); print(f"{name}=sent")
    except OSError:
        print(f"{name}=blocked")
PYEOF
    NFT_OUT="$(unshare -rn sh -c "ip link set lo up && nft -f '$NFT_TEST' && nft -f '$NFT_TEST' && \
        { timeout 2 bash -c 'echo probe >/dev/udp/127.0.0.1/7777' 2>/dev/null; true; } && \
        python3 '$WORK_DIR/tcp-probe.py' && \
        nft list chain inet ula_egress worker_output" 2>&1)"
    if printf '%s\n' "$NFT_OUT" | grepq 'meta skuid 0 counter packets [1-9]' && \
       printf '%s\n' "$NFT_OUT" | grepq 'ICMP_TTL64=blocked' && \
       printf '%s\n' "$NFT_OUT" | grepq 'ICMP_TTL1=sent' && \
       printf '%s\n' "$NFT_OUT" | grepq 'RAW253=blocked' && \
       [ "$(printf '%s\n' "$NFT_OUT" | grep -c 'drop')" -eq 2 ] && \
       printf '%s\n' "$NFT_OUT" | grepq 'TCP6099=open' && \
       printf '%s\n' "$NFT_OUT" | grepq 'TCP6098=blocked' && \
       printf '%s\n' "$NFT_OUT" | grepq 'TCP3142=blocked'; then
        pass "nftables egress ruleset loads idempotently, drops all worker-UID IP traffic (UDP/TCP incl. fetch proxy :3142, routed ICMP, raw IP), allows only loopback X11 TCP :6099 and on-link (TTL 1) ICMP"
    else
        fail "nftables egress behaviour" "$NFT_OUT"
    fi
    # Scenario 2: a root job in the worker slice (UID != ula, matched only by
    # the cgroup rule) may reach the fetch proxy but nothing else.
    sed -e 's#meta skuid "ula"#meta skuid 65534#' -e 's#"ula-net"#65534#' \
        -e "s#ula.slice/ula-worker.slice#$(cut -d: -f3 /proc/self/cgroup | sed 's#^/##' | cut -d/ -f1-2)#" \
        "$ROOT_DIR/configs/90-ula-egress.nft" > "$WORK_DIR/egress-root.nft"
    ROOT_OUT="$(unshare -rn sh -c "ip link set lo up && nft -f '$WORK_DIR/egress-root.nft' && python3 '$WORK_DIR/tcp-probe.py'" 2>&1)"
    if printf '%s\n' "$ROOT_OUT" | grepq 'TCP3142=open' && printf '%s\n' "$ROOT_OUT" | grepq 'TCP6098=blocked' && \
       printf '%s\n' "$ROOT_OUT" | grepq 'ICMP_TTL64=blocked' && printf '%s\n' "$ROOT_OUT" | grepq 'RAW253=blocked'; then
        pass "root job in ula-worker.slice reaches only the fetch proxy :3142 (other TCP dropped by cgroup rule)"
    else
        fail "nftables fetch proxy for root jobs" "$ROOT_OUT"
    fi
else
    echo "SKIP: nftables behavioural egress test (needs nft + user/network namespaces)"
fi

# Package scripts run offline: ula-pkg-install downloads through the proxy,
# then installs with no proxy variables in an empty network namespace. Run as
# "root" in a user+mount namespace with a fake package manager bind-mounted
# over the real one, which logs each phase's args, proxy env and interfaces.
PKG_MGR=""
[[ -x /usr/bin/apt-get ]] && PKG_MGR=/usr/bin/apt-get
[[ -z "$PKG_MGR" && -x /usr/bin/pacman ]] && PKG_MGR=/usr/bin/pacman
if [[ -n "$PKG_MGR" ]] && unshare -rm true 2>/dev/null; then
    FAKE_DIR="$WORK_DIR/fakepkg"; mkdir -p "$FAKE_DIR"
    cat > "$FAKE_DIR/fake-pm" <<EOF
#!/bin/sh
ifaces=\$(tail -n +3 /proc/net/dev | wc -l)
echo "args=\$* proxy=\${http_proxy:-none} ifaces=\$ifaces" >> "$FAKE_DIR/log"
exit 0
EOF
    chmod 0755 "$FAKE_DIR/fake-pm"
    PKG_OUT="$(unshare -rm sh -c 'mount --bind "$1" "$2" && mkdir -p /tmp/fake-apt-lists &&
        { [ ! -d /var/lib/apt/lists ] || mount --bind /tmp/fake-apt-lists /var/lib/apt/lists; } &&
        env -i PATH=/usr/bin:/bin http_proxy=http://127.0.0.1:3142 https_proxy=http://127.0.0.1:3142 "$3" install -- jq' \
        sh "$FAKE_DIR/fake-pm" "$PKG_MGR" "$LIBEXEC_DIR/ula-pkg-install" 2>&1)"
    DL_LINE="$(grep -E 'args=(install -y --download-only|-Sw) ' "$FAKE_DIR/log" 2>/dev/null || true)"
    INST_LINE="$(grep -E 'args=(install -y --no-download|-S --noconfirm)' "$FAKE_DIR/log" 2>/dev/null || true)"
    if [[ "$PKG_OUT" == *"scripts_network=none"* && "$DL_LINE" == *"proxy=http://127.0.0.1:3142"* && \
          "$INST_LINE" == *"proxy=none ifaces=1"* && "$(grep -c . "$FAKE_DIR/log")" -ge 3 ]]; then
        pass "ula-pkg-install downloads via the proxy, then installs with no proxy env in an empty netns"
    else
        fail "ula-pkg-install offline install phase" "out=$PKG_OUT log=$(cat "$FAKE_DIR/log" 2>/dev/null)"
    fi
else
    echo "SKIP: ula-pkg-install offline install phase (needs apt-get or pacman + user namespaces)"
fi

if command -v node >/dev/null 2>&1; then
    if POLKIT_OUT="$(node "$ROOT_DIR/tests/js/polkit_rule_test.js" "$ROOT_DIR/configs/90-ula.rules.polkit" 2>&1)"; then
        pass "polkit rule is deny-by-default for ula (no transient units, unit files, set-environment, NM secrets, udisks)"
    else
        fail "polkit rule behaviour" "$POLKIT_OUT"
    fi
else
    echo "SKIP: polkit behavioural test (node not installed)"
fi

echo "=== Security Boundary Summary: PASS=$PASS FAIL=$FAIL ==="
[[ $FAIL -eq 0 ]]
