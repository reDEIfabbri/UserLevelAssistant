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

WORK_DIR="$(mktemp -d /tmp/ula-mvp-m1-XXXXXX)"
BIN_DIR="$WORK_DIR/bin"
LIBEXEC_DIR="$WORK_DIR/libexec"
RUN_DIR="$WORK_DIR/run"
STATE_DIR="$WORK_DIR/state"
LOG_DIR="$WORK_DIR/log"
ETC_ROOT="$WORK_DIR/managed-etc"
DAEMON_PID=""
MOCK_PID=""

cleanup() {
    if [[ -n "$DAEMON_PID" ]] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    if [[ -n "$MOCK_PID" ]] && kill -0 "$MOCK_PID" 2>/dev/null; then
        kill "$MOCK_PID" 2>/dev/null || true
        wait "$MOCK_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK_DIR"
}
trap cleanup EXIT

mkdir -p "$BIN_DIR" "$LIBEXEC_DIR" "$RUN_DIR/x11" "$STATE_DIR" "$LOG_DIR" "$ETC_ROOT"
cp "$ROOT_DIR"/build/bin/ulad "$ROOT_DIR"/build/bin/ula "$ROOT_DIR"/build/bin/ula-worker "$BIN_DIR"/
cp "$ROOT_DIR"/build/libexec/ula/* "$LIBEXEC_DIR"/
chmod 0755 "$BIN_DIR"/* "$LIBEXEC_DIR"/*

ULA_CMD="$BIN_DIR/ula --sock $RUN_DIR/operator.sock"

# The shipped default (tier_c_all) is covered by milestone2_daemon_test.sh; this
# suite drives Tier C patches end-to-end, so it opts into tier_c_pkg.
sed 's/^approval_policy = .*/approval_policy = "tier_c_pkg"/' "$ROOT_DIR/configs/config.toml" > "$WORK_DIR/config.toml"

start_ulad() {
    local extra_args=("$@")
    "$BIN_DIR/ulad" \
        --doc-offline \
        --config "$WORK_DIR/config.toml" \
        --run-dir "$RUN_DIR" \
        --state-dir "$STATE_DIR" \
        --log-dir "$LOG_DIR" \
        --libexec-dir "$LIBEXEC_DIR" \
        --etc-root "$ETC_ROOT" \
        --listen "127.0.0.1:0" \
        "${extra_args[@]}" \
        >>"$WORK_DIR/ulad.stdout.log" 2>&1 &
    DAEMON_PID=$!
    for _ in $(seq 1 50); do
        if [[ -S "$RUN_DIR/operator.sock" && -f "$RUN_DIR/ulad.json" ]]; then
            return 0
        fi
        sleep 0.1
    done
    return 1
}

stop_ulad() {
    if [[ -n "$DAEMON_PID" ]] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    DAEMON_PID=""
}

echo "=== MVP Milestone 1: Control Plane, Auth, Persistence, Quota Sleep & Rollback ==="

# 1. Start ulad with Web UI token auth enabled and verify auth gating.
if ! start_ulad --backend demo --display ":99"; then
    fail "ulad startup" "did not become ready"
    cat "$WORK_DIR/ulad.stdout.log"
    exit 1
fi

WEB_ADDR="$(python3 -c 'import json; print(json.load(open("'"$RUN_DIR/ulad.json"'"))["web_addr"])')"
OP_TOK="$($ULA_CMD token 2>/dev/null || true)"
if [[ -n "$OP_TOK" ]]; then
    pass "ula token retrieved operator Web UI token"
else
    fail "ula token" "empty operator token"
fi

AUTH_CHK="$(python3 - "$WEB_ADDR" "$OP_TOK" 2>&1 <<'PYEOF'
import http.cookiejar, json, sys, urllib.error, urllib.request

web_addr, tok = sys.argv[1:3]

# Unauthenticated read routes (task logs, live view) return 401
for path in ("/api/tasks", "/api/task?id=x"):
    try:
        urllib.request.urlopen(f"http://{web_addr}{path}", timeout=5)
        raise AssertionError(f"expected 401 on unauthenticated GET {path}")
    except urllib.error.HTTPError as e:
        assert e.code == 401, f"GET {path} expected 401, got {e.code}"

# DNS-rebinding style Host header is refused
req_h = urllib.request.Request(f"http://{web_addr}/")
req_h.add_header("Host", "evil.example")
try:
    urllib.request.urlopen(req_h, timeout=5)
    raise AssertionError("expected 403 for foreign Host header")
except urllib.error.HTTPError as e:
    assert e.code == 403, f"foreign Host expected 403, got {e.code}"

# Unauthenticated mutating endpoints return 401
for path, body in [("/api/ask", b'{"goal":"test"}'), ("/api/pref", b'{"key":"k","value":"v"}'), ("/api/secret", b'{"name":"x","value":"y"}')]:
    req = urllib.request.Request(f"http://{web_addr}{path}", data=body, method="POST")
    try:
        urllib.request.urlopen(req, timeout=5)
        raise AssertionError(f"expected 401 on unauthenticated {path}")
    except urllib.error.HTTPError as e:
        assert e.code == 401, f"{path} expected 401, got {e.code}"

# Bearer auth succeeds
req_b = urllib.request.Request(f"http://{web_addr}/api/pref", data=b'{"key":"ui_mode","value":"mvp"}', method="POST")
req_b.add_header("Authorization", f"Bearer {tok}")
with urllib.request.urlopen(req_b, timeout=5) as r:
    assert r.status == 200

# Cookie login flow succeeds
cj = http.cookiejar.CookieJar()
opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cj))
login_req = urllib.request.Request(f"http://{web_addr}/api/auth/login", data=json.dumps({"token": tok}).encode(), method="POST")
with opener.open(login_req, timeout=5) as r:
    assert r.status == 200
pref_req = urllib.request.Request(f"http://{web_addr}/api/pref", data=b'{"key":"cookie_ok","value":"yes"}', method="POST")
with opener.open(pref_req, timeout=5) as r:
    assert r.status == 200

print("WEB_AUTH_OK")
PYEOF
)"
if [[ "$AUTH_CHK" == "WEB_AUTH_OK" ]]; then
    pass "Web UI operator token auth blocks 401 unauthenticated mutations & accepts Bearer + cookie login"
else
    fail "Web UI auth check" "$AUTH_CHK"
fi

# 2. Direct root-style vault write via --stdin --vault-file (to a separate root vault path) + operator.sock/SIGHUP live sync into running ulad.
SIGHUP_SECRET="LiveSighupSecret42!"
SEPARATE_ROOT_VAULT="$WORK_DIR/etc-ula-secrets.vault"
SET_RES="$(printf '%s\n' "$SIGHUP_SECRET" | $ULA_CMD secret set --stdin --vault-file "$SEPARATE_ROOT_VAULT" api_live_key)"
VAULT_MODE="$(stat -c '%a' "$SEPARATE_ROOT_VAULT")"
WEB_SECRETS="$(python3 -c 'import json,sys,urllib.request; r=urllib.request.Request("http://"+sys.argv[1]+"/api/tasks", headers={"Authorization": "Bearer "+sys.argv[2]}); print(json.load(urllib.request.urlopen(r,timeout=5))["secret_names"])' "$WEB_ADDR" "$OP_TOK")"
if [[ "$SET_RES" == *"sighup=true"* && "$SET_RES" != *"$SIGHUP_SECRET"* && "$VAULT_MODE" == "600" && "$WEB_SECRETS" == *"api_live_key"* ]]; then
    pass "ula secret set --stdin --vault-file wrote 0600 vault, synced to ulad & appeared in Web UI secret_names"
else
    fail "vault stdin+SIGHUP" "res=$SET_RES mode=$VAULT_MODE web_secrets=$WEB_SECRETS"
fi

# 2b. Verify ula-etc-snapshot list on empty repo (rc=0, SNAPSHOT_EMPTY) and multi-word --reason slug sanitization.
SNAP_LIST_EMPTY="$(ULA_GIT_DIR="$STATE_DIR/config-history.git" ULA_ETC_ROOT="$ETC_ROOT" "$LIBEXEC_DIR/ula-etc-snapshot" list 2>&1)"
SNAP_COMMIT_SPACES="$(ULA_GIT_DIR="$STATE_DIR/config-history.git" ULA_ETC_ROOT="$ETC_ROOT" "$LIBEXEC_DIR/ula-etc-snapshot" commit --reason "Initial configuration snapshot" 2>&1)"
if [[ "$SNAP_LIST_EMPTY" == *"SNAPSHOT_EMPTY"* && "$SNAP_COMMIT_SPACES" == *"SNAPSHOT_OK action=commit reason=Initial-configuration-snapshot"* ]]; then
    pass "ula-etc-snapshot handles empty list (SNAPSHOT_EMPTY) and multi-word --reason slug sanitization"
else
    fail "ula-etc-snapshot empty/spaces" "list=$SNAP_LIST_EMPTY commit=$SNAP_COMMIT_SPACES"
fi

sleep 0.2
SIGHUP_TASK="$($ULA_CMD --json ask --wait "diagnose hardware with $SIGHUP_SECRET")"
SIGHUP_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$SIGHUP_TASK")"
if ! grep -rnF "$SIGHUP_SECRET" "$LOG_DIR/tasks/$SIGHUP_ID" >/dev/null 2>&1 && \
   grep -q '{{ULA_SECRET:api_live_key}}' "$LOG_DIR/tasks/$SIGHUP_ID/session.log"; then
    pass "SIGHUP live-reloaded Aho-Corasick DLP trie and redacted new secret cleanly"
else
    fail "SIGHUP DLP redaction" "secret not redacted in $LOG_DIR/tasks/$SIGHUP_ID"
fi

# 3. Baseline file + pre/post ula-etc-snapshot + ula rollback <task-id>.
printf 'baseline_ssid="ORIGINAL-BASELINE"\n' > "$ETC_ROOT/wpa_supplicant.conf"
chmod 0644 "$ETC_ROOT/wpa_supplicant.conf"
$ULA_CMD secret set wifi_psk "PatchedSecret88!" >/dev/null
$ULA_CMD secret bind wifi_psk wpa_supplicant.conf --ssid ULA-POC >/dev/null
PATCH_RES="$($ULA_CMD --json ask --wait "patch wifi config using secret")"
PATCH_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$PATCH_RES")"

if grep -q 'PatchedSecret88!' "$ETC_ROOT/wpa_supplicant.conf"; then
    pass "ula-etc-patch mutated baseline config with pre/post snapshots"
else
    fail "pre-rollback patch" "expected PatchedSecret88! in $ETC_ROOT/wpa_supplicant.conf"
fi

RB_OUT="$($ULA_CMD rollback "$PATCH_ID")"
if [[ "$RB_OUT" == *"ROLLBACK_OK"* && "$RB_OUT" == *"state=rolled_back"* ]] && \
   grep -q 'ORIGINAL-BASELINE' "$ETC_ROOT/wpa_supplicant.conf" && \
   ! grep -q 'PatchedSecret88!' "$ETC_ROOT/wpa_supplicant.conf"; then
    pass "ula rollback restored baseline wpa_supplicant.conf cleanly"
else
    fail "ula rollback" "out=$RB_OUT content=$(cat "$ETC_ROOT/wpa_supplicant.conf")"
fi

# 4. Restart ulad and verify persistent task history survives across restarts.
stop_ulad
if ! start_ulad --backend demo --display ":99"; then
    fail "ulad restart" "failed to restart"
    exit 1
fi

PERSIST_CHK="$(python3 - "$($ULA_CMD --json status)" "$PATCH_ID" "$SIGHUP_ID" <<'PYEOF'
import json, sys
st = json.loads(sys.argv[1])
tasks = {t["id"]: t for t in st.get("tasks", [])}
assert sys.argv[2] in tasks and tasks[sys.argv[2]]["state"] == "rolled_back", tasks.get(sys.argv[2])
assert sys.argv[3] in tasks and tasks[sys.argv[3]]["state"] == "done", tasks.get(sys.argv[3])
print("PERSISTENCE_OK")
PYEOF
)"
if [[ "$PERSIST_CHK" == "PERSISTENCE_OK" ]]; then
    pass "task queue & state persisted cleanly across ulad restart"
else
    fail "task persistence" "$PERSIST_CHK"
fi

# 5. RFC 8628 ula auth login against local mock OAuth device-code server + vault + SIGHUP.
OAUTH_PORT_FILE="$WORK_DIR/oauth.port"
OAUTH_ATOK="oauth_access_tok_mvp_999"
OAUTH_RTOK="oauth_refresh_tok_mvp_888"
python3 - "$OAUTH_PORT_FILE" "$OAUTH_ATOK" "$OAUTH_RTOK" <<'PYEOF' &
import http.server, json, sys, urllib.parse

port_file, atok, rtok = sys.argv[1:4]
state = {"polls": 0}

class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = urllib.parse.parse_qs(self.rfile.read(n).decode())
        self.send_response(200 if self.path == "/device/code" or state["polls"] >= 1 else 400)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        if self.path == "/device/code":
            self.wfile.write(json.dumps({
                "device_code": "dev123",
                "user_code": "M1-CODE",
                "verification_uri": "http://127.0.0.1/verify",
                "expires_in": 30,
                "interval": 1,
            }).encode())
            return
        state["polls"] += 1
        if state["polls"] == 1:
            self.wfile.write(b'{"error":"authorization_pending"}')
            return
        self.wfile.write(json.dumps({
            "access_token": atok,
            "refresh_token": rtok,
            "token_type": "Bearer",
            "expires_in": 3600,
        }).encode())
    def log_message(self, *args): pass

s = http.server.HTTPServer(("127.0.0.1", 0), H)
open(port_file, "w").write(str(s.server_address[1]))
s.serve_forever()
PYEOF
MOCK_PID=$!
for _ in $(seq 1 40); do [[ -s "$OAUTH_PORT_FILE" ]] && break; sleep 0.05; done
OAUTH_PORT="$(cat "$OAUTH_PORT_FILE")"

OAUTH_OUT="$($ULA_CMD auth login openai \
    --device-url "http://127.0.0.1:${OAUTH_PORT}/device/code" \
    --token-url "http://127.0.0.1:${OAUTH_PORT}/token" \
    --vault-file "$STATE_DIR/secrets.vault" 2>&1)"
LIST_AFTER_OAUTH="$($ULA_CMD secret list)"
kill "$MOCK_PID" 2>/dev/null || true; wait "$MOCK_PID" 2>/dev/null || true; MOCK_PID=""

if [[ "$OAUTH_OUT" == *"OAUTH_OK provider=openai"* && "$OAUTH_OUT" != *"$OAUTH_ATOK"* && "$OAUTH_OUT" != *"$OAUTH_RTOK"* ]] && \
   grep -q "openai_oauth_access_token=$OAUTH_ATOK" "$STATE_DIR/secrets.vault" && \
   grep -q "127.0.0.1:${OAUTH_PORT}/token" "$STATE_DIR/oauth-sessions.json" && \
   [[ "$LIST_AFTER_OAUTH" == *"openai_oauth_access_token"* ]]; then
    pass "RFC 8628 ula auth login stored OAuth tokens into vault & reloaded ulad without echoing secrets"
else
    fail "ula auth login" "out=$OAUTH_OUT list=$LIST_AFTER_OAUTH"
fi

# 6. Rolling-window quota pause & autonomous resume (--quota-short-max 500ms, HTTP 429 Retry-After: 2).
stop_ulad
LLM_PORT_FILE="$WORK_DIR/llm.port"
python3 - "$LLM_PORT_FILE" "$STATE_DIR/workspace" "$ETC_ROOT" <<'PYEOF' &
import http.server, json, sys

port_file, ws_dir, etc_root = sys.argv[1:4]
state = {"calls": 0, "patch_calls": 0}

class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body_raw = self.rfile.read(n).decode("utf-8", errors="ignore")
        if "ula-test-wifi.conf" in body_raw:
            state["patch_calls"] += 1
            pc = state["patch_calls"]
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            tmpl = f"{ws_dir}/ula-test-wifi.conf.template"
            if pc == 1:
                dec = {"thought": "snapshot first", "tool": "ula-etc-snapshot", "args": ["commit", "--reason", "Before patching ula-test-wifi.conf"]}
            elif pc == 2:
                dec = {"thought": "write template", "tool": "ula-fs", "args": ["write", tmpl, "network={\nssid=\"LIVE\"\npsk={{ULA_SECRET:api_live_key}}\n}\n"]}
            elif pc == 3:
                # Simulate premature done=true before running ula-etc-patch
                dec = {"thought": "premature done", "done": True, "summary": "Claimed patched before calling ula-etc-patch"}
            else:
                # Simulate setting both tool="ula-etc-patch" and done=True on the same turn
                dec = {"thought": "patch and finish", "tool": "ula-etc-patch", "args": ["--target", f"{etc_root.rstrip('/')}/wpa_supplicant/ula-test-wifi.conf", "--template", tmpl], "done": True, "summary": "Patched ula-test-wifi.conf"}
            self.wfile.write(json.dumps({"choices": [{"message": {"content": json.dumps(dec)}}]}).encode())
            return

        state["calls"] += 1
        if state["calls"] == 1:
            self.send_response(429)
            self.send_header("Retry-After", "2")
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"error":"rolling quota window hit"}')
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        resp = {"choices": [{"message": {"content": json.dumps({
            "thought": "Quota window reset cleanly",
            "done": True,
            "summary": "Resumed automatically after quota pause"
        })}}]}
        self.wfile.write(json.dumps(resp).encode())
    def log_message(self, *args): pass

s = http.server.HTTPServer(("127.0.0.1", 0), H)
open(port_file, "w").write(str(s.server_address[1]))
s.serve_forever()
PYEOF
MOCK_PID=$!
for _ in $(seq 1 40); do [[ -s "$LLM_PORT_FILE" ]] && break; sleep 0.05; done
LLM_PORT="$(cat "$LLM_PORT_FILE")"

if ! start_ulad --backend local_lan --strict-local-llm --llm-url "http://127.0.0.1:${LLM_PORT}" --quota-short-max 500ms; then
    fail "ulad quota restart" "failed to start with local_lan mock"
    exit 1
fi

QT_ASK="$($ULA_CMD --json ask "check quota sleep and auto resume")"
QT_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$QT_ASK")"

SAW_PAUSED=0
QT_FINAL=""
for _ in $(seq 1 50); do
    ST_J="$($ULA_CMD --json status)"
    CUR_ST="$(python3 -c 'import json,sys; ts={t["id"]:t["state"] for t in json.loads(sys.argv[1])["tasks"]}; print(ts.get(sys.argv[2],""))' "$ST_J" "$QT_ID")"
    if [[ "$CUR_ST" == "paused_quota" ]]; then
        SAW_PAUSED=1
    fi
    if [[ "$CUR_ST" == "done" || "$CUR_ST" == "failed" ]]; then
        QT_FINAL="$CUR_ST"
        break
    fi
    sleep 0.15
done

AUDIT_FILE="$LOG_DIR/tasks/$QT_ID/audit.jsonl"
HUD_FILE="$RUN_DIR/x11/hud-status.txt"
if [[ "$QT_FINAL" == "done" && -f "$HUD_FILE" ]] && \
   grep -q '"quota_paused"' "$AUDIT_FILE" && \
   grep -q '"quota_resumed"' "$AUDIT_FILE"; then
    pass "rolling-window quota pause -> hud-status.txt -> autonomous resume verified (saw_paused=$SAW_PAUSED)"
else
    fail "quota pause/resume" "final=$QT_FINAL hud=$(cat "$HUD_FILE" 2>/dev/null || true) audit=$(cat "$AUDIT_FILE" 2>/dev/null || true)"
fi

# 7. Verify premature done=true after ula-fs template write is caught by verifier, tool+done=true executes ula-etc-patch, and rollback succeeds.
LIVE_TARGET="$ETC_ROOT/wpa_supplicant/ula-test-wifi.conf"
mkdir -p "$ETC_ROOT/wpa_supplicant"
printf 'ssid="LIVE-BASELINE"\n' > "$LIVE_TARGET"
chmod 0644 "$LIVE_TARGET"
$ULA_CMD secret bind api_live_key wpa_supplicant/ula-test-wifi.conf --ssid LIVE >/dev/null
LIVE_PATCH_RES="$($ULA_CMD --json ask --wait "take an /etc snapshot, then patch /etc/ula-test-wifi.conf with a template containing psk={{ULA_SECRET:api_live_key}}")"
LIVE_PATCH_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$LIVE_PATCH_RES")"
LIVE_PATCHED=0
grep -q '^psk=' "$LIVE_TARGET" && LIVE_PATCHED=1
LIVE_RB_OUT="$($ULA_CMD rollback "$LIVE_PATCH_ID" 2>&1)"
if [[ "$LIVE_PATCHED" == 1 && "$LIVE_RB_OUT" == *"ROLLBACK_OK"* ]] && grep -q 'LIVE-BASELINE' "$LIVE_TARGET" && \
   grep -q '"verification_retry"' "$LOG_DIR/tasks/$LIVE_PATCH_ID/audit.jsonl"; then
    pass "verifier blocks premature done before ula-etc-patch, executes tool+done turn, and rolls back ula-test-wifi.conf"
else
    fail "verifier + tool+done rollback" "patched=$LIVE_PATCHED rb=$LIVE_RB_OUT audit=$(cat "$LOG_DIR/tasks/$LIVE_PATCH_ID/audit.jsonl" 2>/dev/null || true)"
fi

echo "=== MVP Milestone 1 Summary: PASS=$PASS FAIL=$FAIL ==="
[[ $FAIL -eq 0 ]]
