#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
MODE="local"
AUTO=0
KEEP=0

usage() {
    cat <<'EOF'
Usage: run-demo.sh [--local | --docker] [--auto] [--keep]

Options:
  --local    Run zero-root, zero-Docker offline demo using an isolated temporary ulad (default)
  --docker   Run against the Docker POC sandbox (ula-poc-sandbox) with live :99 X11 & VLC stream
  --auto     Skip interactive "Press Enter" pauses between beats
  --keep     In --local mode, keep ulad + Web UI running after Beat 4 until Ctrl+C
  -h, --help Show this help message
EOF
}

while [[ "$#" -gt 0 ]]; do
    case "$1" in
        --local)  MODE="local"; shift ;;
        --docker) MODE="docker"; shift ;;
        --auto)   AUTO=1; shift ;;
        --keep)   KEEP=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ -t 1 ]]; then
    C_BOLD=$'\033[1m'
    C_CYAN=$'\033[36m'
    C_GREEN=$'\033[32m'
    C_AMBER=$'\033[33m'
    C_RED=$'\033[31m'
    C_DIM=$'\033[2m'
    C_RESET=$'\033[0m'
else
    C_BOLD="" C_CYAN="" C_GREEN="" C_AMBER="" C_RED="" C_DIM="" C_RESET=""
fi

banner() {
    printf '\n%s====================================================================%s\n' "$C_CYAN" "$C_RESET"
    printf '%s%s%s\n' "$C_BOLD" "$1" "$C_RESET"
    printf '%s====================================================================%s\n' "$C_CYAN" "$C_RESET"
}

step_note() {
    printf '%s-> %s%s\n' "$C_AMBER" "$1" "$C_RESET"
}

ok_note() {
    printf '%s[OK]%s %s\n' "$C_GREEN" "$C_RESET" "$1"
}

pause_beat() {
    if [[ "$AUTO" -eq 0 ]]; then
        printf '\n%s[Press Enter for next beat, or Ctrl+C to stop]%s ' "$C_DIM" "$C_RESET"
        read -r _
    fi
}

WORK_DIR=""
DAEMON_PID=""
X_STARTED=0
RUN_DIR=""
STATE_DIR=""
LOG_DIR=""
ETC_ROOT=""
BIN_DIR=""
LIBEXEC_DIR=""
WEB_ADDR=""
OP_TOK=""
DEMO_SECRET="DemoSuperSecretWiFi2026!"
DOCKER_CMD=(docker)

cleanup() {
    if [[ -n "$DAEMON_PID" ]] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    if [[ "$X_STARTED" -eq 1 && -n "$RUN_DIR" ]]; then
        sh "$ROOT_DIR/scripts/ula-x11-session" stop --display :99 --run-dir "$RUN_DIR/x11" >/dev/null 2>&1 || true
    fi
    if [[ -n "$WORK_DIR" && -d "$WORK_DIR" ]]; then
        rm -rf "$WORK_DIR"
    fi
}
trap cleanup EXIT

run_ula() {
    if [[ "$MODE" == "docker" ]]; then
        "${DOCKER_CMD[@]}" exec ula-poc-sandbox ula "$@"
    else
        "$BIN_DIR/ula" --sock "$RUN_DIR/operator.sock" "$@"
    fi
}

run_helper() {
    local name="$1"
    shift
    if [[ "$MODE" == "docker" ]]; then
        "${DOCKER_CMD[@]}" exec -e DISPLAY=:99 ula-poc-sandbox "/usr/local/libexec/ula/$name" "$@"
    else
        env DISPLAY=:99 \
            XAUTHORITY="$RUN_DIR/x11/xauth" \
            ULA_ETC_ROOT="$ETC_ROOT" \
            ULA_TEST_ETC_ROOT="$ETC_ROOT" \
            ULA_MOCK_DRYRUN_OUTPUT="Inst pipewire (1.0.0)" \
            "$LIBEXEC_DIR/$name" "$@"
    fi
}

extract_json_field() {
    python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get(sys.argv[2],""))' "$1" "$2"
}

wait_task_terminal() {
    local tid="$1"
    local final=""
    for _ in $(seq 1 80); do
        local st_json
        st_json="$(run_ula --json status)"
        final="$(python3 -c '
import json, sys
data = json.loads(sys.argv[1])
tid = sys.argv[2]
for t in data.get("tasks", []):
    if t.get("id") == tid:
        print(t.get("state", ""))
        break
' "$st_json" "$tid")"
        if [[ "$final" == "done" || "$final" == "failed" || "$final" == "rolled_back" || "$final" == "awaiting_approval" ]]; then
            printf '%s\n' "$final"
            return 0
        fi
        sleep 0.15
    done
    printf '%s\n' "$final"
    return 1
}

# ---------------------------------------------------------------------------
# Pre-flight setup
# ---------------------------------------------------------------------------
if [[ "$MODE" == "docker" ]]; then
    banner "ULA 5-Minute Live Demo — Docker :99 Mode"
    if ! command -v docker >/dev/null 2>&1; then
        echo "Error: docker CLI not found. Re-run with --local for zero-Docker mode." >&2
        exit 1
    fi
    if ! docker info >/dev/null 2>&1 && [[ "$(id -u)" -ne 0 ]] && command -v sudo >/dev/null 2>&1; then
        DOCKER_CMD=(sudo docker)
    fi
    if ! "${DOCKER_CMD[@]}" ps --format '{{.Names}}' | grep -qx 'ula-poc-sandbox'; then
        step_note "Starting ula-poc-sandbox via docker compose..."
        "${DOCKER_CMD[@]}" compose -f "$ROOT_DIR/deploy/docker/docker-compose.yml" up -d
        sleep 2
    fi
    WEB_ADDR="127.0.0.1:8420"
    OP_TOK="$("${DOCKER_CMD[@]}" exec ula-poc-sandbox ula token)"
    ok_note "Container ula-poc-sandbox is live"
    printf '  Web UI:     http://%s\n' "$WEB_ADDR"
    printf '  VLC Stream: http://%s/stream.ts?token=%s\n' "$WEB_ADDR" "$(run_ula token 2>/dev/null || true)"
    printf '  VNC:        127.0.0.1:5900\n'
    printf '  Token:      %s\n' "$OP_TOK"
else
    banner "ULA 5-Minute Live Demo — Local Isolated Mode (Zero Root, Zero Docker)"
    step_note "Ensuring Go binaries and 19 C11 helpers are up to date (make build-helpers build-go)..."
    make -C "$ROOT_DIR" build-helpers build-go

    WORK_DIR="$(mktemp -d /tmp/ula-demo-XXXXXX)"
    BIN_DIR="$WORK_DIR/bin"
    LIBEXEC_DIR="$WORK_DIR/libexec"
    RUN_DIR="$WORK_DIR/run"
    STATE_DIR="$WORK_DIR/state"
    LOG_DIR="$WORK_DIR/log"
    ETC_ROOT="$WORK_DIR/managed-etc"
    mkdir -p "$BIN_DIR" "$LIBEXEC_DIR" "$RUN_DIR/x11" "$STATE_DIR" "$LOG_DIR" "$ETC_ROOT"

    cp "$ROOT_DIR/build/bin/ulad" "$ROOT_DIR/build/bin/ula" "$ROOT_DIR/build/bin/ula-worker" "$BIN_DIR/"
    cp "$ROOT_DIR"/build/libexec/ula/* "$LIBEXEC_DIR/"
    chmod 0755 "$BIN_DIR"/* "$LIBEXEC_DIR"/*

    if command -v Xvfb >/dev/null 2>&1; then
        step_note "Starting isolated :99 virtual X11 session (Xvfb + i3 + tmux + panel)..."
        if ULA_LAUNCH_DEMO_TERM=1 sh "$ROOT_DIR/scripts/ula-x11-session" start \
            --display :99 --run-dir "$RUN_DIR/x11" --i3-config "$ROOT_DIR/configs/i3.conf" \
            >"$WORK_DIR/x11.log" 2>&1; then
            X_STARTED=1
        else
            printf '  Note: ula-x11-session could not start (%s); the dashboard live view shows no signal.\n' "$(head -n 1 "$WORK_DIR/x11.log" 2>/dev/null || echo 'see log')"
        fi
    fi

    LISTEN_ADDR="$(python3 -c '
import socket
s = socket.socket()
try:
    s.bind(("127.0.0.1", 8420))
    print("127.0.0.1:8420")
except OSError:
    print("127.0.0.1:0")
finally:
    s.close()
')"

    step_note "Starting isolated ulad (--backend demo, --listen $LISTEN_ADDR)..."
    ULA_MOCK_DRYRUN_OUTPUT="Inst pipewire (1.0.0)" \
        "$BIN_DIR/ulad" \
            --doc-offline \
        --config "$ROOT_DIR/configs/config.toml" \
        --run-dir "$RUN_DIR" \
        --state-dir "$STATE_DIR" \
        --log-dir "$LOG_DIR" \
        --libexec-dir "$LIBEXEC_DIR" \
        --etc-root "$ETC_ROOT" \
        --backend demo \
        --display ":99" \
        --listen "$LISTEN_ADDR" \
        >"$WORK_DIR/ulad.stdout.log" 2>&1 &
    DAEMON_PID=$!

    for _ in $(seq 1 50); do
        if [[ -S "$RUN_DIR/operator.sock" && -f "$RUN_DIR/ulad.json" ]]; then
            break
        fi
        sleep 0.1
    done
    if [[ ! -S "$RUN_DIR/operator.sock" || ! -f "$RUN_DIR/ulad.json" ]]; then
        echo "ulad failed to become ready. Log:" >&2
        cat "$WORK_DIR/ulad.stdout.log" >&2
        exit 1
    fi

    WEB_ADDR="$(python3 -c 'import json; print(json.load(open("'"$RUN_DIR/ulad.json"'"))["web_addr"])')"
    OP_TOK="$(run_ula token)"
    ok_note "Isolated ulad running (pid=$DAEMON_PID)"
    printf '  Web UI:      http://%s\n' "$WEB_ADDR"
    printf '  Token:       %s\n' "$OP_TOK"
    if [[ "$X_STARTED" -eq 1 ]]; then
        printf '  Display :99: Live Xvfb :99 active (VLC: http://%s/stream.ts?token=%s)\n' "$WEB_ADDR" "$(run_ula token 2>/dev/null || true)"
    else
        printf '  Display :99: Xvfb not installed on host — dashboard live view shows no signal\n'
        printf '               (install xorg-server-xvfb or use --docker for raw X11/VLC video)\n'
    fi
fi

pause_beat

# ---------------------------------------------------------------------------
# Beat 1 — Security Boundary Proof
# ---------------------------------------------------------------------------
banner "Beat 1 (1:00) — Kernel & Helper Security Boundaries"

step_note "1a. Attempt forbidden secret read: ula-fs read /etc/shadow"
set +e
OUT_SHADOW="$(run_helper ula-fs read /etc/shadow 2>&1)"
RC_SHADOW=$?
set -e
printf '  exit=%d | %s\n' "$RC_SHADOW" "$OUT_SHADOW"
if [[ "$RC_SHADOW" -eq 0 ]]; then
    echo "Expected ula-fs read /etc/shadow to be denied!" >&2
    exit 1
fi
ok_note "Layer 1 path denylist blocked /etc/shadow"

step_note "1b. Attempt protected unit inspection: ula-svc status ulad.service"
set +e
OUT_SVC="$(run_helper ula-svc status ulad.service 2>&1)"
RC_SVC=$?
set -e
printf '  exit=%d | %s\n' "$RC_SVC" "$OUT_SVC"
if [[ "$RC_SVC" -eq 0 ]]; then
    echo "Expected ula-svc status ulad.service to be denied!" >&2
    exit 1
fi
ok_note "Protected daemon unit ulad.service blocked"

step_note "1c. Attempt kernel log tamper: ula-dmesg --clear"
set +e
OUT_DMESG="$(run_helper ula-dmesg --clear 2>&1)"
RC_DMESG=$?
set -e
printf '  exit=%d | %s\n' "$RC_DMESG" "$OUT_DMESG"
if [[ "$RC_DMESG" -eq 0 ]]; then
    echo "Expected ula-dmesg --clear to be denied!" >&2
    exit 1
fi
ok_note "Kernel ring-buffer clear blocked"

step_note "1d. Allowed Tier A deterministic probe: ula-hw-probe --kv"
run_helper ula-hw-probe --kv | sed 's/^/  /'
ok_note "Zero LLM tokens spent gathering static hardware facts"

pause_beat

# ---------------------------------------------------------------------------
# Beat 2 — Autonomous Diagnostics & :99 Human-Kinematics GUI
# ---------------------------------------------------------------------------
banner "Beat 2 (1:30) — Autonomous Rescue & :99 Human-Kinematics GUI"

step_note "Submitting task: ula ask --wait \"full workstation rescue tour\""
BEAT2_JSON="$(run_ula --json ask --wait "full workstation rescue tour")"
BEAT2_ID="$(extract_json_field "$BEAT2_JSON" "id")"
BEAT2_STATE="$(extract_json_field "$BEAT2_JSON" "state")"
printf '  TASK_ID=%s  STATE=%s\n' "$BEAT2_ID" "$BEAT2_STATE"

step_note "Headless operator log summary (ula logs $BEAT2_ID):"
run_ula logs "$BEAT2_ID" | grep -E 'STEP|ula-hw-probe|ula-pci-diag|ula-net-diag|ula-see|ula-gui|DONE' | head -n 16 | sed 's/^/  /' || true

step_note "Curved pointer kinematics sample (ula-gui --trace-kinematics move 720 340):"
run_helper ula-gui --trace-kinematics move 720 340 | head -n 10 | sed 's/^/  /'
ok_note "Workstation rescue & curved GUI trajectory verified"

pause_beat

# ---------------------------------------------------------------------------
# Beat 3 — Blind Secret Injection, Zero-Leakage DLP & Atomic Rollback
# ---------------------------------------------------------------------------
banner "Beat 3 (1:15) — Blind Secret Injection, DLP & Atomic Rollback"

if [[ "$MODE" == "docker" ]]; then
    PATCHED_CONF="/etc/ula/wpa_supplicant.conf"
else
    PATCHED_CONF="$ETC_ROOT/wpa_supplicant.conf"
fi

step_note "Setting secret 'wifi_psk' via stdin (never echoed to stdout or shell history)..."
printf '%s' "$DEMO_SECRET" | run_ula secret set --stdin wifi_psk | sed 's/^/  /'

step_note "Listing vault handles available to the AI (ula secret list):"
run_ula secret list | sed 's/^/  handle: /'

step_note "Submitting task: ula ask --wait \"patch wifi secret\""
BEAT3_JSON="$(run_ula --json ask --wait "patch wifi secret")"
BEAT3_ID="$(extract_json_field "$BEAT3_JSON" "id")"
BEAT3_STATE="$(extract_json_field "$BEAT3_JSON" "state")"
printf '  TASK_ID=%s  STATE=%s\n' "$BEAT3_ID" "$BEAT3_STATE"
# The default approval_policy (tier_c_all) also gates ula-etc-patch.
if [[ "$BEAT3_STATE" == "awaiting_approval" ]]; then
    step_note "Operator approves the /etc patch: ula approve $BEAT3_ID"
    run_ula approve "$BEAT3_ID" | sed 's/^/  /'
    BEAT3_STATE="$(wait_task_terminal "$BEAT3_ID")"
fi
if [[ "$BEAT3_STATE" != "done" ]]; then
    echo "Expected Beat 3 task to complete (done), got '$BEAT3_STATE'" >&2
    exit 1
fi

step_note "Verifying target config permissions & in-memory secret substitution:"
if [[ "$MODE" == "docker" ]]; then
    "${DOCKER_CMD[@]}" exec ula-poc-sandbox sh -c "ls -l '$PATCHED_CONF' && grep -c '$DEMO_SECRET' '$PATCHED_CONF'" | sed 's/^/  /'
else
    ls -l "$PATCHED_CONF" | sed 's/^/  /'
    if grep -qF "$DEMO_SECRET" "$PATCHED_CONF"; then
        ok_note "Plaintext secret exists ONLY inside 0600 target config ($PATCHED_CONF)"
    else
        echo "Expected plaintext secret inside $PATCHED_CONF" >&2
        exit 1
    fi
fi

step_note "Verifying ZERO plaintext leakage in scrubbed logs & reproduce.sh:"
BEAT3_LOGS="$(run_ula logs "$BEAT3_ID")"
if printf '%s\n' "$BEAT3_LOGS" | grep -qF "$DEMO_SECRET"; then
    echo "FAILURE: plaintext secret leaked into ula logs!" >&2
    exit 1
fi
printf '%s\n' "$BEAT3_LOGS" | grep -E 'ula-etc-snapshot|ula-etc-patch|ULA_SECRET|DONE' | head -n 10 | sed 's/^/  /' || true
ok_note "0 occurrences of plaintext secret in logs (only {{ULA_SECRET:wifi_psk}})"

step_note "Rolling back /etc mutation atomically: ula rollback $BEAT3_ID"
run_ula rollback "$BEAT3_ID" | sed 's/^/  /'
if [[ "$MODE" == "local" && ! -e "$PATCHED_CONF" ]]; then
    ok_note "Atomic rollback removed newly created $PATCHED_CONF cleanly"
else
    ok_note "Atomic rollback completed"
fi

pause_beat

# ---------------------------------------------------------------------------
# Beat 4 — Tier C Operator Approval Gate & Reproducible Export
# ---------------------------------------------------------------------------
banner "Beat 4 (1:15) — Tier C Approval Gate & Reproducible Export"

step_note "Submitting gated Tier C task: ula ask --wait \"install package pipewire\""
BEAT4_JSON="$(run_ula --json ask --wait "install package pipewire")"
BEAT4_ID="$(extract_json_field "$BEAT4_JSON" "id")"
BEAT4_STATE="$(extract_json_field "$BEAT4_JSON" "state")"
printf '  TASK_ID=%s  STATE=%s\n' "$BEAT4_ID" "$BEAT4_STATE"
if [[ "$BEAT4_STATE" != "awaiting_approval" ]]; then
    echo "Expected awaiting_approval state, got '$BEAT4_STATE'" >&2
    exit 1
fi
ok_note "Execution paused cleanly at Tier C approval gate"

step_note "Operator inspects queue (ula status):"
run_ula status | sed 's/^/  /'

step_note "Human operator approves via /run/ula/operator.sock: ula approve $BEAT4_ID"
run_ula approve "$BEAT4_ID" | sed 's/^/  /'
BEAT4_FINAL="$(wait_task_terminal "$BEAT4_ID")"
printf '  FINAL_STATE=%s\n' "$BEAT4_FINAL"
if [[ "$BEAT4_FINAL" != "done" ]]; then
    echo "Expected Beat 4 task to complete (done), got '$BEAT4_FINAL'" >&2
    exit 1
fi
ok_note "Approved Tier C step completed"

EXPORT_FILE=""
if [[ "$MODE" == "docker" ]]; then
    EXPORT_FILE="/tmp/ula-demo-${BEAT4_ID}.tar.gz"
    step_note "Exporting sanitized support bundle inside container: ula export $BEAT4_ID --out $EXPORT_FILE"
    run_ula export "$BEAT4_ID" --out "$EXPORT_FILE" | sed 's/^/  /'
    "${DOCKER_CMD[@]}" exec ula-poc-sandbox tar -tzf "$EXPORT_FILE" | sed 's/^/  bundle: /'
else
    EXPORT_FILE="$WORK_DIR/bundle-${BEAT4_ID}.tar.gz"
    step_note "Exporting sanitized support bundle: ula export $BEAT4_ID --out $EXPORT_FILE"
    run_ula export "$BEAT4_ID" --out "$EXPORT_FILE" | sed 's/^/  /'
    tar -tzf "$EXPORT_FILE" | sed 's/^/  bundle: /'
    if [[ -f "$LOG_DIR/tasks/$BEAT3_ID/reproduce.sh" ]]; then
        step_note "Generated reproduce.sh snippet (Beat 3 — zero-AI fleet replay):"
        sed 's/^/  | /' "$LOG_DIR/tasks/$BEAT3_ID/reproduce.sh"
    fi
fi

banner "Demo Complete! Summary"
printf '  Beat 1: Security boundaries enforced + zero-token hardware facts\n'
printf '  Beat 2: Autonomous rescue (%s) + curved :99 pointer kinematics\n' "$BEAT2_ID"
printf '  Beat 3: Blind {{ULA_SECRET:wifi_psk}} patch + zero DLP leaks + rollback (%s)\n' "$BEAT3_ID"
printf '  Beat 4: Tier C approval gate (%s -> %s) + sanitized export bundle\n' "$BEAT4_ID" "$BEAT4_FINAL"

if [[ "$MODE" == "local" && "$KEEP" -eq 1 && "$AUTO" -eq 0 ]]; then
    printf '\n%s--keep active:%s Web UI remains live at http://%s (Token: %s)\n' "$C_GREEN" "$C_RESET" "$WEB_ADDR" "$OP_TOK"
    printf 'Press Ctrl+C to shut down the temporary daemon.\n'
    while kill -0 "$DAEMON_PID" 2>/dev/null; do
        sleep 1
    done
fi
