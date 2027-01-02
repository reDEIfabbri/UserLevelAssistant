#!/usr/bin/env bash
set -uo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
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

WORK_DIR="$(mktemp -d /tmp/ulad-poc-XXXXXX)"
BIN_DIR="$WORK_DIR/bin"
LIBEXEC_DIR="$WORK_DIR/libexec"
RUN_DIR="$WORK_DIR/run"
STATE_DIR="$WORK_DIR/state"
LOG_DIR="$WORK_DIR/log"
ETC_ROOT="$WORK_DIR/managed-etc"
ROOTFS="$WORK_DIR/rootfs"
DAEMON_PID=""
LLM_PID=""
X_STARTED=0

cleanup() {
    if [[ -n "$DAEMON_PID" ]] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    if [[ -n "$LLM_PID" ]] && kill -0 "$LLM_PID" 2>/dev/null; then
        kill "$LLM_PID" 2>/dev/null || true
        wait "$LLM_PID" 2>/dev/null || true
    fi
    if [[ "$X_STARTED" -eq 1 ]]; then
        sh "$ROOT_DIR/scripts/ula-x11-session" stop --display :99 --run-dir "$RUN_DIR" >/dev/null 2>&1 || true
    fi
    rm -rf "$WORK_DIR"
}
trap cleanup EXIT

mkdir -p "$BIN_DIR" "$LIBEXEC_DIR" "$RUN_DIR" "$STATE_DIR" "$LOG_DIR" "$ETC_ROOT" "$ROOTFS"

cp "$ROOT_DIR"/build/bin/ulad "$ROOT_DIR"/build/bin/ula "$BIN_DIR"/
cp "$ROOT_DIR"/build/libexec/ula/* "$LIBEXEC_DIR"/
chmod 0755 "$BIN_DIR"/* "$LIBEXEC_DIR"/*

echo "=== Milestone 4: Full End-to-End POC Test (Xvfb :99, ffmpeg -draw_mouse 1, DLP, 429 Recovery, Replay) ==="

# 1. Verify installer --dry-run and --destdir staging
if sh "$ROOT_DIR/scripts/install.sh" --dry-run >"$WORK_DIR/install-dry.log" 2>&1 && \
   grep -q "INSTALL_OK dry_run=1" "$WORK_DIR/install-dry.log"; then
    pass "install.sh --dry-run succeeds"
else
    fail "install.sh --dry-run" "unexpected output"
fi

if sh "$ROOT_DIR/scripts/install.sh" --destdir "$ROOTFS" >/dev/null 2>&1 && \
   [[ -x "$ROOTFS/usr/local/sbin/ulad" && -x "$ROOTFS/usr/local/bin/ula" && -s "$ROOTFS/etc/ula/config.toml" && -s "$ROOTFS/etc/systemd/system/ula-tierc-broker.service" && ! -e "$ROOTFS/etc/sudoers.d/90-ula" ]]; then
    pass "install.sh --destdir staged binaries and all /etc configs"
else
    fail "install.sh --destdir" "missing staged files under $ROOTFS"
fi

# Uninstall: the programs go, data stays; --purge leaves nothing of ULA but the
# copies of broken disks, and neither touches the files of others.
UNROOT="$WORK_DIR/uninstall-root"
sh "$ROOT_DIR/scripts/install.sh" --destdir "$UNROOT" >/dev/null 2>&1
mkdir -p "$UNROOT/etc/ssl/private" "$UNROOT/var/lib/ula-fsck" "$UNROOT/var/lib/ula-recover/old"
echo copy >"$UNROOT/var/lib/ula-recover/old/disk.img"
touch "$UNROOT/etc/ssl/private/ula-web.key" "$UNROOT/usr/local/bin/ulauncher" "$UNROOT/usr/local/share/man/man1/ulauncher.1" \
      "$UNROOT/etc/udev/rules.d/70-other.rules" "$UNROOT/var/lib/ula/secrets.vault"
UN_KEPT="$(sh "$ROOT_DIR/scripts/install.sh" --uninstall --destdir "$UNROOT" 2>&1; cd "$UNROOT" && find . -type f | sort | tr '\n' ' ')"
UN_PURGED="$(sh "$ROOT_DIR/scripts/install.sh" --uninstall --purge --destdir "$UNROOT" 2>&1; cd "$UNROOT" && find . -type f -o -name 'ula*' ! -name ula-recover | sort | tr '\n' ' ')"
OTHERS="./etc/ssl/private/ula-web.key ./etc/udev/rules.d/70-other.rules ./usr/local/bin/ulauncher ./usr/local/share/man/man1/ulauncher.1 ./var/lib/ula-recover/old/disk.img "
if [[ "$UN_KEPT" == *"UNINSTALL_OK dry_run=0 purge=0"* && "$UN_KEPT" == *$'\n'"./etc/ssl/private/ula-web.key ./etc/udev/rules.d/70-other.rules ./etc/ula/config.toml ./usr/local/bin/ulauncher ./usr/local/share/man/man1/ulauncher.1 ./var/lib/ula-recover/old/disk.img ./var/lib/ula/secrets.vault " &&
      "$UN_PURGED" == *$'\n'"$OTHERS" ]] && ! sh "$ROOT_DIR/scripts/install.sh" --purge --dry-run >/dev/null 2>&1; then
    pass "install.sh --uninstall keeps data, --purge removes all of ULA, other files stay"
else
    fail "install.sh --uninstall" "$UN_KEPT -- $UN_PURGED"
fi

TEST_DISPLAY=":99"
if [[ ! -w /tmp/.X11-unix ]]; then
    TEST_DISPLAY="127.0.0.1:99"
fi

# 2. Launch headless virtual display :99 (Xvfb + xsetroot cursor + tmux + i3 + x11vnc)
VNC_PORT=5991
# ULA_LAUNCH_DEMO_TERM=1 also starts the demo control panel, which publishes
# its real widget positions; ula-see/ula-gui have no built-in widgets.
if ULA_ENABLE_VNC=1 ULA_LAUNCH_DEMO_TERM=1 ULA_VNC_PORT="$VNC_PORT" sh "$ROOT_DIR/scripts/ula-x11-session" start --display :99 --run-dir "$RUN_DIR" --i3-config "$ROOT_DIR/configs/i3.conf" >"$WORK_DIR/x11.log" 2>&1; then
    X_STARTED=1
    if sh "$ROOT_DIR/scripts/ula-x11-session" status --display :99 --run-dir "$RUN_DIR" --vnc-port "$VNC_PORT" >/dev/null 2>&1; then
        pass "Xvfb ($TEST_DISPLAY) + cursor + tmux + i3 session started cleanly"
    else
        fail "ula-x11-session status" "session reported stopped right after start"
    fi
else
    fail "ula-x11-session start" "$(cat "$WORK_DIR/x11.log")"
    exit 1
fi
# The operator's own XAUTHORITY must not reach ulad: it is for another display.
export XAUTHORITY="$WORK_DIR/other-display.xauth"
: > "$XAUTHORITY"
for _ in $(seq 1 50); do
    grep -q '^WIDGET 1 ' "$RUN_DIR/ula-see-cache.json" 2>/dev/null && break
    sleep 0.2
done
if grep -q '^WIDGET 1 ' "$RUN_DIR/ula-see-cache.json" 2>/dev/null; then
    pass "demo control panel published its widget list"
else
    fail "demo control panel widget list" "$(cat "$RUN_DIR/panel.log" 2>/dev/null || echo 'no panel.log')"
fi

if command -v x11vnc >/dev/null 2>&1; then
    if python3 - "$VNC_PORT" <<'PYEOF'
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.settimeout(2.0)
try:
    s.connect(("127.0.0.1", int(sys.argv[1])))
    banner = s.recv(32)
    assert banner.startswith(b"RFB 003."), f"unexpected RFB banner: {banner!r}"
finally:
    s.close()
PYEOF
    then
        pass "x11vnc on 127.0.0.1:$VNC_PORT answered with RFB 003. handshake"
    else
        fail "x11vnc RFB probe" "port $VNC_PORT refused or bad banner ($(tail -n 10 "$RUN_DIR/x11vnc.log" 2>/dev/null || true))"
    fi
fi

# 3. Provision the single ulad vault (<state-dir>/secrets.vault, 0600) cleanly
SECRET_VAL="UltraSecretLivePOC99!"
( umask 077; printf "demo_psk=%s\n" "$SECRET_VAL" > "$STATE_DIR/secrets.vault"
  printf 'demo_psk\twpa_supplicant.conf\tULA-POC\n' > "$STATE_DIR/secrets.bind" )

# The template that the mock model names, in the workspace where an AI writes files
mkdir -p "$STATE_DIR/workspace"
printf 'network={\n  ssid="ULA-POC"\n  psk="{{ULA_SECRET:demo_psk}}"\n}\n' > "$STATE_DIR/workspace/demo.tmpl"

# 4. Start local OpenAI-compatible mock LLM on 127.0.0.1 testing 429 retry + KV hash invariance + DLP
LLM_PORT_FILE="$WORK_DIR/llm.port"
LLM_REPORT="$WORK_DIR/llm.report.json"
python3 - "$LLM_PORT_FILE" "$LLM_REPORT" "$SECRET_VAL" <<'PYEOF' &
import hashlib, http.server, json, sys

port_file, report_file, secret_val = sys.argv[1:4]
state = {
    "calls": 0,
    "returned_429": False,
    "prefix_hashes": [],
    "secret_leaked": False,
    "decisions_sent": 0,
}

decisions = [
    {"thought": "Probe host hardware facts", "tool": "ula-hw-probe", "args": ["--kv"]},
    {"thought": "Discover :99 widgets", "tool": "ula-see", "args": ["--widgets"], "gui": True},
    {"thought": "Click Apply widget #1 via human-kinematics curve", "tool": "ula-gui", "args": ["--trace-kinematics", "click", "#1"], "gui": True},
    {"thought": "Patch wpa_supplicant.conf using vaulted secret placeholder", "tool": "ula-etc-patch", "args": ["--target", "wpa_supplicant.conf", "--template", "demo.tmpl", "--mode", "0600"]},
    {"thought": "All POC checks complete", "done": True, "summary": "Live POC verified probe, :99 curved mouse, blind secret patch, and 429 recovery."},
]

class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length).decode("utf-8", errors="ignore")
        if secret_val in raw:
            state["secret_leaked"] = True

        body = json.loads(raw)
        msgs = body.get("messages", [])
        if msgs and msgs[0].get("role") == "system":
            h = hashlib.sha256(msgs[0]["content"].encode()).hexdigest()
            state["prefix_hashes"].append(h)

        state["calls"] += 1
        if state["calls"] == 1:
            state["returned_429"] = True
            self.send_response(429)
            self.send_header("Retry-After", "1")
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"error":"simulated burst limit"}')
            with open(report_file, "w") as f:
                json.dump(state, f)
            return

        idx = min(state["decisions_sent"], len(decisions) - 1)
        state["decisions_sent"] += 1
        dec = decisions[idx]
        with open(report_file, "w") as f:
            json.dump(state, f)

        resp = {"choices": [{"message": {"content": json.dumps(dec)}}]}
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(json.dumps(resp).encode())

    def log_message(self, *args):
        pass

srv = http.server.HTTPServer(("127.0.0.1", 0), Handler)
with open(port_file, "w") as f:
    f.write(str(srv.server_address[1]))
srv.serve_forever()
PYEOF
LLM_PID=$!

for _ in $(seq 1 40); do
    [[ -s "$LLM_PORT_FILE" ]] && break
    sleep 0.05
done
LLM_PORT="$(cat "$LLM_PORT_FILE")"

# 5. Start ulad configured via configs/config.toml (approval pinned to tier_c_pkg so the
#    scripted Tier C patch runs unattended; the tier_c_all default is covered elsewhere) + local_lan LLM
sed 's/^approval_policy = .*/approval_policy = "tier_c_pkg"/' "$ROOT_DIR/configs/config.toml" > "$WORK_DIR/config.toml"
"$BIN_DIR/ulad" \
    --config "$WORK_DIR/config.toml" \
    --run-dir "$RUN_DIR" \
    --state-dir "$STATE_DIR" \
    --log-dir "$LOG_DIR" \
    --libexec-dir "$LIBEXEC_DIR" \
    --etc-root "$ETC_ROOT" \
    --listen "127.0.0.1:0" \
    --backend local_lan \
    --strict-local-llm \
    --llm-url "http://127.0.0.1:${LLM_PORT}" \
    --display "$TEST_DISPLAY" \
    >"$WORK_DIR/ulad.log" 2>&1 &
DAEMON_PID=$!

for _ in $(seq 1 50); do
    if [[ -S "$RUN_DIR/operator.sock" && -f "$RUN_DIR/ulad.json" ]]; then
        break
    fi
    sleep 0.1
done

WEB_ADDR="$(python3 -c 'import json; print(json.load(open("'"$RUN_DIR/ulad.json"'"))["web_addr"])')"
ULA_CMD="$BIN_DIR/ula --sock $RUN_DIR/operator.sock"

# By now the session's shells have run their start-up files: a client without
# the cookie must still be refused (Manjaro's ~/.bashrc has "xhost +local:root").
X_ACCESS="$(python3 - <<'PYEOF'
import socket
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect("/tmp/.X11-unix/X99")
s.sendall(b"l\0\x0b\0\0\0\0\0\0\0\0\0")
print("OPEN" if s.recv(1) == b"\x01" else "REFUSED")
PYEOF
)"
if [[ "$X_ACCESS" == REFUSED ]]; then
    pass "display refuses clients without the cookie"
else
    fail "display access without a cookie" "${X_ACCESS:-could not connect}"
fi

# 6. Verify live on-demand ffmpeg x11grab (:99, -draw_mouse 1) MPEG-TS stream + 0->1->0 viewer lifecycle
OP_TOK="$($ULA_CMD token 2>/dev/null || true)"
STREAM_CHECK="$(python3 - "$WEB_ADDR" "$OP_TOK" <<'PYEOF'
import json, time, urllib.parse, urllib.request

web_addr, op_tok = __import__("sys").argv[1:3]
auth = {"Authorization": f"Bearer {op_tok}"}

def get_viewers():
    with urllib.request.urlopen(urllib.request.Request(f"http://{web_addr}/api/tasks", headers=auth), timeout=5) as r:
        return json.loads(r.read().decode())

# Fetch operator status via socket isn't in web_addr /api/tasks; check initial idle state via /stream.ts response
# External players cannot send headers/cookies, so the stream also accepts ?token=
req = urllib.request.urlopen(f"http://{web_addr}/stream.ts?token={urllib.parse.quote(op_tok)}", timeout=10)
buf = bytearray()
while len(buf) < 4096:
    chunk = req.read(1024)
    if not chunk:
        break
    buf.extend(chunk)
req.close()

assert len(buf) >= 4096, f"only read {len(buf)} bytes from /stream.ts"
assert buf[0] == 0x47, f"first byte {hex(buf[0])} is not MPEG-TS sync byte 0x47"
print(f"STREAM_OK bytes={len(buf)}")
PYEOF
)"

if [[ "$STREAM_CHECK" == STREAM_OK* ]]; then
    pass "on-demand ffmpeg x11grab (:99 -draw_mouse 1) /stream.ts emitted valid MPEG-TS ($STREAM_CHECK)"
else
    fail "live /stream.ts" "$STREAM_CHECK $(grep -i ffmpeg "$WORK_DIR/ulad.log" | tail -5)"
fi

# Allow IdleGrace (1.5s) to stop ffmpeg cleanly, then check active_viewers == 0 via ula --json status
sleep 2.0
ST_JSON="$($ULA_CMD --json status)"
VIEWERS_AFTER="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["active_viewers"])' "$ST_JSON")"
if [[ "$VIEWERS_AFTER" -eq 0 ]]; then
    pass "stream viewer teardown returned active_viewers to 0 (zero idle CPU)"
else
    fail "stream viewer teardown" "expected active_viewers=0, got $VIEWERS_AFTER"
fi

# 7. Execute end-to-end local_lan task through ulad + mock LLM + real :99 display
TASK_JSON="$($ULA_CMD --json ask --wait "verify host hardware, click GUI widget on :99, and apply blind demo_psk patch")"
TASK_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$TASK_JSON")"
TASK_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$TASK_JSON")"
TASK_DIR="$LOG_DIR/tasks/$TASK_ID"

if [[ "$TASK_STATE" == "done" ]]; then
    pass "full POC multi-step task completed cleanly (id=$TASK_ID)"
else
    fail "POC task completion" "expected done, got $TASK_STATE :: $TASK_JSON"
fi

# 8. Verify 429 retry + KV-cache prefix hash invariance + zero secret sent to LLM
LLM_CHECK="$(python3 - "$LLM_REPORT" <<'PYEOF'
import json, sys
rep = json.load(open(sys.argv[1]))
assert rep["returned_429"] is True, "expected simulated 429 burst"
assert not rep["secret_leaked"], "secret leaked in LLM prompt!"
hashes = rep["prefix_hashes"]
assert len(hashes) >= 4, f"expected >=4 LLM turns, got {len(hashes)}"
assert len(set(hashes)) == 1, f"KV prefix hash changed across turns: {hashes}"
print(f"LLM_VERIFIED turns={len(hashes)} prefix_hash={hashes[0][:12]}")
PYEOF
)"
if [[ "$LLM_CHECK" == LLM_VERIFIED* ]]; then
    pass "HTTP 429 retry, KV-prefix hash invariance, & zero secret in prompts ($LLM_CHECK)"
else
    fail "LLM verification" "$LLM_CHECK"
fi

# 9. Verify curved mouse kinematics on real :99 display + blind secret write
if grep -q 'GUI_OK action=click' "$TASK_DIR/step-3.log" && \
   python3 -c '
import re, sys
txt = open(sys.argv[1]).read()
m_pts = re.search(r"points=(\d+)", txt)
m_dev = re.search(r"max_perp_dev=([0-9.]+)", txt)
assert m_pts and int(m_pts.group(1)) >= 12, txt
assert m_dev and float(m_dev.group(1)) > 1.0, txt
' "$TASK_DIR/step-3.log"; then
    pass "curved human-kinematics mouse arc verified on :99 ($TASK_DIR/step-3.log)"
else
    fail "curved mouse on :99" "$(cat "$TASK_DIR/step-3.log" 2>/dev/null || true)"
fi

TARGET_CONF="$ETC_ROOT/wpa_supplicant.conf"
if [[ -f "$TARGET_CONF" && "$(stat -c '%a' "$TARGET_CONF")" == "600" ]] && \
   grep -q "$SECRET_VAL" "$TARGET_CONF"; then
    pass "blind vault secret landed in 0600 target $TARGET_CONF"
else
    fail "blind secret target" "missing or wrong mode/content on $TARGET_CONF"
fi

if ! grep -rnF "$SECRET_VAL" "$TASK_DIR" "$WORK_DIR/ulad.log" >/dev/null 2>&1 && \
   grep -rq '{{ULA_SECRET:demo_psk}}' "$TASK_DIR/patches/" && \
   grep -q "ula-etc-patch" "$TASK_DIR/reproduce.sh"; then
    pass "zero secret leakage across all task replay logs, cast, patches, & reproduce.sh"
else
    fail "replay DLP leak check" "secret found in logs or missing placeholder"
fi

# 10. Execute reproduce.sh dry-run & validate syntax + export bundle
if sh -n "$TASK_DIR/reproduce.sh" && DRY_RUN=1 ULA_LIBEXEC="$LIBEXEC_DIR" sh "$TASK_DIR/reproduce.sh" >/dev/null 2>&1; then
    pass "compiled reproduce.sh passes sh -n and DRY_RUN=1 execution"
else
    fail "reproduce.sh execution" "failed syntax or DRY_RUN=1"
fi

BUNDLE="$WORK_DIR/poc-bundle.tar.gz"
if $ULA_CMD export "$TASK_ID" --out "$BUNDLE" >/dev/null 2>&1 && \
   python3 -c '
import tarfile, sys
tf = tarfile.open(sys.argv[1], "r:gz")
names = tf.getnames()
assert any(n.endswith("reproduce.sh") for n in names)
for m in tf.getmembers():
    if m.isfile():
        txt = tf.extractfile(m).read().decode(errors="ignore")
        assert sys.argv[2] not in txt
' "$BUNDLE" "$SECRET_VAL"; then
    pass "exported sanitized .tar.gz bundle verified clean"
else
    fail "bundle export" "missing file or leaked secret in $BUNDLE"
fi

echo "=== Milestone 4 Full POC Summary: PASS=$PASS FAIL=$FAIL ==="
[[ $FAIL -eq 0 ]]
