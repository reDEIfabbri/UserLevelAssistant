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

WORK_DIR="$(mktemp -d /tmp/ulad-m2-XXXXXX)"
BIN_DIR="$WORK_DIR/bin"
LIBEXEC_DIR="$WORK_DIR/libexec"
RUN_DIR="$WORK_DIR/run"
STATE_DIR="$WORK_DIR/state"
LOG_DIR="$WORK_DIR/log"
ETC_ROOT="$WORK_DIR/managed-etc"
DMESG_SAMPLE="$WORK_DIR/dmesg.sample"
DAEMON_PID=""
WORKER_PID=""

cleanup() {
    if [[ -n "$WORKER_PID" ]] && kill -0 "$WORKER_PID" 2>/dev/null; then
        kill "$WORKER_PID" 2>/dev/null || true
        wait "$WORKER_PID" 2>/dev/null || true
    fi
    if [[ -n "$DAEMON_PID" ]] && kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    rm -rf "$WORK_DIR"
}
trap cleanup EXIT

mkdir -p "$BIN_DIR" "$LIBEXEC_DIR" "$RUN_DIR" "$STATE_DIR" "$LOG_DIR" "$ETC_ROOT"

cp "$ROOT_DIR"/build/bin/ulad "$ROOT_DIR"/build/bin/ula "$ROOT_DIR"/build/bin/ula-worker "$BIN_DIR"/
chmod 0755 "$BIN_DIR"/*
cp "$ROOT_DIR"/build/libexec/ula/* "$LIBEXEC_DIR"/
chmod 0755 "$LIBEXEC_DIR"/*

# Create 45-line synthetic dmesg log with kernel pointer + error keywords to trigger >30-line slicing.
{
    for i in $(seq 1 12); do
        echo "[    0.${i}00000] pci 0000:00:1f.3: enabling device (0000 -> 0002)"
    done
    echo "[    1.250000] snd_hda_intel 0000:00:1f.3: error CORB reset timeout at ptr 0xffff888012345678"
    for i in $(seq 14 45); do
        echo "[    2.${i}0000] usb 1-1: routine USB core status tick $i"
    done
} > "$DMESG_SAMPLE"

echo "=== Milestone 2: Daemon (ulad) & CLI (ula) E2E Tests ==="

# 1. Verify strict_local_llm rejects public endpoint on CLI startup.
if "$BIN_DIR/ulad" --backend local_lan --strict-local-llm --llm-url https://8.8.8.8/v1 >/dev/null 2>&1; then
    fail "strict_local_llm startup guard" "accepted public IP endpoint"
else
    pass "strict_local_llm startup guard rejects public IP"
fi

# 2. Launch ulad daemon cleanly in background.
export ULA_MOCK_DRYRUN_OUTPUT="Inst pipewire (0.3.80 mock)"
# ula-pkg-local test mode (unprivileged): archive root, staging dir, fake apt-get.
PKG_ROOT="$WORK_DIR/pkgroot"; mkdir -p "$PKG_ROOT" "$WORK_DIR/pkgstage" "$WORK_DIR/pkgbin"
printf '#!/bin/sh\necho "Inst hello-ula (1.0 local)"\n' > "$WORK_DIR/pkgbin/apt-get"; chmod 0755 "$WORK_DIR/pkgbin/apt-get"
FW_SRC="$WORK_DIR/fwsrc"; FW_ROOT="$WORK_DIR/fwroot"; mkdir -p "$FW_SRC" "$WORK_DIR/fwstage" "$FW_ROOT"
export ULA_TEST_FW_SRC_ROOT="$FW_SRC" ULA_TEST_FW_STAGE="$WORK_DIR/fwstage" ULA_TEST_FW_ROOT="$FW_ROOT"
CERT_ETC="$WORK_DIR/cert-etc"; mkdir -p "$CERT_ETC"; export ULA_TEST_CERT_ETC="$CERT_ETC"
# ula-etc-patch --grub-rebuild test mode: a boot dir and a grub-mkconfig stub that logs its calls.
BOOT_ROOT="$WORK_DIR/boot"; mkdir -p "$BOOT_ROOT/grub"; echo "original cfg" > "$BOOT_ROOT/grub/grub.cfg"
printf '#!/bin/sh\necho "$*" >> "%s/mkconfig.calls"\n[ "$1" = "-o" ] && echo "generated from $(cat "%s/default/grub" | tr "\\n" " ")" > "$2"\n' \
    "$WORK_DIR" "$ETC_ROOT" > "$WORK_DIR/grub-mkconfig"; chmod 0755 "$WORK_DIR/grub-mkconfig"
export ULA_TEST_BOOT_ROOT="$BOOT_ROOT" ULA_TEST_GRUB_MKCONFIG="$WORK_DIR/grub-mkconfig"
export ULA_TEST_PKG_LOCAL_ROOT="$PKG_ROOT" ULA_TEST_PKG_LOCAL_STAGE="$WORK_DIR/pkgstage" ULA_TEST_PKG_BIN_DIR="$WORK_DIR/pkgbin"
"$BIN_DIR/ulad" \
    --doc-offline \
    --run-dir "$RUN_DIR" \
    --state-dir "$STATE_DIR" \
    --log-dir "$LOG_DIR" \
    --libexec-dir "$LIBEXEC_DIR" \
    --etc-root "$ETC_ROOT" \
    --listen "127.0.0.1:0" \
    --backend demo \
    --display ":99" \
    --dmesg-sample "$DMESG_SAMPLE" \
    >"$WORK_DIR/ulad.stdout.log" 2>&1 &
DAEMON_PID=$!

for _ in $(seq 1 50); do
    if [[ -S "$RUN_DIR/operator.sock" && -S "$RUN_DIR/worker.sock" && -S "$RUN_DIR/doc-proxy.sock" && -f "$RUN_DIR/ulad.json" ]]; then
        break
    fi
    sleep 0.1
done

if [[ -S "$RUN_DIR/operator.sock" && -S "$RUN_DIR/worker.sock" && -S "$RUN_DIR/doc-proxy.sock" ]]; then
    pass "split Unix sockets created (operator/worker/doc-proxy)"
else
    fail "daemon startup" "expected sockets missing in $RUN_DIR"
    cat "$WORK_DIR/ulad.stdout.log"
    exit 1
fi

if [[ -f "$STATE_DIR/context/fs_map.kv" ]] && grep -q '^FSMAP=ws=' "$STATE_DIR/context/fs_map.kv" && [[ "$(stat -c '%a' "$STATE_DIR/context/fs_map.kv")" == "640" ]]; then
    pass "startup non-AI ula-fs map generated fs_map.kv (mode 0640)"
else
    fail "startup fs_map" "missing or invalid $STATE_DIR/context/fs_map.kv"
fi

ULA_CMD="$BIN_DIR/ula --sock $RUN_DIR/operator.sock"
SECRET_VAL="TopSecretWifiPassphrase99!"

# 3. Vault management + zero exposure check.
SET_OUT="$($ULA_CMD secret set wifi_psk "$SECRET_VAL" 2>&1)"
# ula-etc-patch injects only secrets the operator bound to a target + SSID.
$ULA_CMD secret bind wifi_psk wpa_supplicant.conf --ssid ULA-POC >/dev/null
LIST_OUT="$($ULA_CMD secret list 2>&1)"
VAULT_MODE="$(stat -c '%a' "$STATE_DIR/secrets.vault")"
if [[ "$SET_OUT" != *"$SECRET_VAL"* && "$LIST_OUT" == *"wifi_psk"* && "$LIST_OUT" != *"$SECRET_VAL"* && "$VAULT_MODE" == "600" ]] && \
   ! grep -q '^ula_web_operator_token=' "$STATE_DIR/secrets.vault"; then
    pass "ula secret set/list keeps plaintext hidden, vault mode 0600, runtime Web UI token not persisted"
else
    fail "ula secret management" "mode=$VAULT_MODE set=$SET_OUT list=$LIST_OUT"
fi
BIND_RC=0; $ULA_CMD secret bind no_such_secret wpa_supplicant.conf --ssid X >/dev/null 2>&1 || BIND_RC=$?
BIND_MODE="$(stat -c '%a' "$STATE_DIR/secrets.bind" 2>/dev/null || true)"
if [[ "$LIST_OUT" == *'BIND wifi_psk target=/etc/wpa_supplicant.conf ssid="ULA-POC"'* && "$BIND_RC" -ne 0 && "$BIND_MODE" == "600" ]]; then
    pass "ula secret bind records target + SSID (0600 secrets.bind), refuses unknown secrets"
else
    fail "ula secret bind" "rc=$BIND_RC mode=$BIND_MODE list=$LIST_OUT"
fi

# 4. Run WiFi / Tier C template patch workflow and inspect artifacts for secret leaks.
PATCH_RES="$($ULA_CMD --json ask --wait "patch wifi config using secret")"
PATCH_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$PATCH_RES")"
PATCH_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$PATCH_RES")"
# Default approval_policy is tier_c_all: ula-etc-patch must pause for the operator.
if [[ "$PATCH_STATE" == "awaiting_approval" ]]; then
    pass "default approval_policy (tier_c_all) pauses ula-etc-patch for operator approval"
    # ulad previews the change (ula-etc-patch --diff) and pins the template hash.
    PATCH_PENDING="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1]).get("pending_command",""))' "$PATCH_RES")"
    PATCH_TMPL="$LOG_DIR/tasks/$PATCH_ID/patches/wifi_demo.tmpl"
    TMPL_SHA="$(sha256sum "$PATCH_TMPL" | cut -d' ' -f1)"
    if [[ "$PATCH_PENDING" == *"--sha256 $TMPL_SHA"* && "$PATCH_PENDING" == *"ETC_DIFF target=$ETC_ROOT/wpa_supplicant.conf status=new"* && \
          "$PATCH_PENDING" == *'+  psk="{{ULA_SECRET:wifi_psk}}"'* && "$PATCH_PENDING" != *"$SECRET_VAL"* ]] && \
          grep -q '"event":"patch_preview"' "$LOG_DIR/tasks/$PATCH_ID/audit.jsonl"; then
        pass "ula-etc-patch approval shows ulad's diff preview and pins the template SHA-256"
    else
        fail "ula-etc-patch preview" "pending=$PATCH_PENDING"
    fi
    PATCH_WHY="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t.get("pending_tool",""), t.get("approval_reason",""))' "$PATCH_RES")"
    PATCH_RES="$($ULA_CMD --json approve "$PATCH_ID")"
    PATCH_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$PATCH_RES")"
    PATCH_AFTER="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t.get("pending_tool","-"), t.get("approval_reason","-"))' "$PATCH_RES")"
    if [[ "$PATCH_WHY" == "ula-etc-patch policy" && "$PATCH_AFTER" == "- -" ]]; then
        pass "approval request names the tool and reason (ula-etc-patch, policy); cleared after approval"
    else
        fail "approval_reason etc-patch" "before=$PATCH_WHY after=$PATCH_AFTER"
    fi
else
    fail "tier_c_all default" "ula-etc-patch ran without approval (state=$PATCH_STATE)"
fi
PATCHED_FILE="$ETC_ROOT/wpa_supplicant.conf"

if [[ "$PATCH_STATE" == "done" && -f "$PATCHED_FILE" ]] && grep -q "$SECRET_VAL" "$PATCHED_FILE" && [[ "$(stat -c '%a' "$PATCHED_FILE")" == "600" ]]; then
    pass "Tier C ula-etc-patch wrote target file (mode 0600) with vault secret"
else
    fail "Tier C patch execution" "state=$PATCH_STATE file=$PATCHED_FILE"
fi

TASK_PATCH_DIR="$LOG_DIR/tasks/$PATCH_ID"
if ! grep -rnF "$SECRET_VAL" "$TASK_PATCH_DIR" "$WORK_DIR/ulad.stdout.log" >/dev/null 2>&1 && \
   grep -q '{{ULA_SECRET:wifi_psk}}' "$TASK_PATCH_DIR/patches/wifi_demo.tmpl" && \
   grep -q "ula-etc-patch" "$TASK_PATCH_DIR/reproduce.sh"; then
    pass "DLP scrubbed secret from all logs/cast/audit/patches/reproduce.sh"
else
    fail "DLP artifact leak check" "secret leaked or placeholder/reproduce missing in $TASK_PATCH_DIR"
fi

# 4b. A template changed after the preview is refused at write time.
SWAP_RES="$($ULA_CMD --json ask --wait "patch wifi config using secret")"
SWAP_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$SWAP_RES")"
SWAP_TMPL="$LOG_DIR/tasks/$SWAP_ID/patches/wifi_demo.tmpl"
BEFORE_SWAP="$(sha256sum "$PATCHED_FILE" | cut -d' ' -f1)"
printf 'network={\n  ssid="ULA-POC"\n  psk="{{ULA_SECRET:wifi_psk}}"\n  priority=99\n}\n' > "$SWAP_TMPL" 2>/dev/null || true
$ULA_CMD --json approve "$SWAP_ID" >/dev/null 2>&1 || true
SWAP_AUDIT="$LOG_DIR/tasks/$SWAP_ID/audit.jsonl"
if [[ "$(sha256sum "$PATCHED_FILE" | cut -d' ' -f1)" == "$BEFORE_SWAP" ]] && \
   grep '"event":"tool_exec"' "$SWAP_AUDIT" | grep '"tool":"ula-etc-patch"' | grepq '"exit_code":3'; then
    pass "ula-etc-patch refuses a template swapped after the approved preview (exit 3, target unchanged)"
else
    fail "ula-etc-patch template pin" "audit=$(cat "$SWAP_AUDIT" 2>/dev/null)"
fi

# 4c. reproduce.sh replays the patch from the kept template copy, and never
#     replays the refused (swapped) write.
# shellcheck disable=SC2010 # names are checked by the pattern
PATCH_SHA_COPY="$(ls "$TASK_PATCH_DIR"/patches/*.tmpl 2>/dev/null | grep -E '/[0-9a-f]{64}\.tmpl$' | head -n1 || true)"
REPLAY_STAGE="$WORK_DIR/replay-stage"; mkdir -p "$REPLAY_STAGE"
DRY_OUT="$(DRY_RUN=1 ULA_LIBEXEC="$LIBEXEC_DIR" sh "$TASK_PATCH_DIR/reproduce.sh" 2>&1)" && DRY_RC=0 || DRY_RC=$?
cp -p "$PATCHED_FILE" "$WORK_DIR/patched.bak"
unlink "$PATCHED_FILE"
REPLAY_RC=0
REPLAY_OUT="$(ULA_LIBEXEC="$LIBEXEC_DIR" ULA_TEST_ETC_ROOT="$ETC_ROOT/" ULA_ETC_ROOT="$ETC_ROOT" ULA_GIT_DIR="$STATE_DIR/etc-git" ULA_VAULT_PATH="$STATE_DIR/secrets.vault" \
    ULA_STAGE_DIR="$REPLAY_STAGE" sh "$TASK_PATCH_DIR/reproduce.sh" 2>&1)" || REPLAY_RC=$?
SWAP_REPLAY_STEPS="$(grep -c 'ULA_LIBEXEC/ula-etc-patch' "$LOG_DIR/tasks/$SWAP_ID/reproduce.sh" 2>/dev/null || true)"
if [[ -n "$PATCH_SHA_COPY" && "$DRY_RC" == "0" && "$DRY_OUT" == *"[DRY-RUN]"*"ula-etc-patch"* && \
      "$REPLAY_RC" == "0" && -f "$PATCHED_FILE" && "$(stat -c '%a' "$PATCHED_FILE")" == "600" ]] && \
   grep -q "$SECRET_VAL" "$PATCHED_FILE" && [[ "$SWAP_REPLAY_STEPS" == "0" ]]; then
    pass "reproduce.sh replays the etc patch from patches/<sha256>.tmpl (dry run + real), skips the refused write"
else
    fail "reproduce.sh replay" "copy=$PATCH_SHA_COPY dry_rc=$DRY_RC replay_rc=$REPLAY_RC swap_steps=$SWAP_REPLAY_STEPS out=$REPLAY_OUT dry=$DRY_OUT"
fi
[[ -f "$PATCHED_FILE" ]] || cp -p "$WORK_DIR/patched.bak" "$PATCHED_FILE"

# 5. Run default hardware probe + >30-line dmesg slicer + kernel pointer redaction.
DIAG_RES="$($ULA_CMD --json ask --wait "diagnose audio controller reset")"
DIAG_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$DIAG_RES")"
DIAG_DIR="$LOG_DIR/tasks/$DIAG_ID"
DIAG_LOGS="$($ULA_CMD logs "$DIAG_ID")"

if [[ -f "$DIAG_DIR/step-2.log" && "$(stat -c '%a' "$DIAG_DIR/step-2.log")" == "640" ]] && \
   grep -q '\[kptr\]' "$DIAG_DIR/step-2.log" && \
   ! grep -q '0xffff888012345678' "$DIAG_DIR/step-2.log" && \
   grep -q 'ula-hw-probe' "$DIAG_DIR/audit.jsonl" && \
   [[ -f "$DIAG_DIR/terminal.cast" && -n "$DIAG_LOGS" ]]; then
    pass "hw-probe FactSheet + >30-line dmesg slice (0640) + [kptr] redaction"
else
    fail "diagnostic workflow" "missing slice/cast/kptr scrub in $DIAG_DIR"
fi

# 6. GUI workflow: ula-see reports the widget list an app published (as the
# demo control panel does); without an X server ula-gui must refuse (exit 4)
# instead of reporting a simulated click.
mkdir -p "$RUN_DIR/x11"
printf 'WIDGET 1 Button "Apply" 680 260 150 34 0\n' > "$RUN_DIR/x11/ula-see-cache.json"
GUI_RES="$($ULA_CMD --json ask --wait "gui click apply widget")"
GUI_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$GUI_RES")"
GUI_DIR="$LOG_DIR/tasks/$GUI_ID"
if [ -S /tmp/.X11-unix/X99 ]; then
    echo "  (skipping GUI refusal check: an X server is running on :99)"
elif grep -q '^WIDGETS source=.* count=1' "$GUI_DIR/step-1.log" && grep -q '"Apply"' "$GUI_DIR/step-1.log" && \
     grep -q 'UNAVAILABLE: cannot open X display' "$GUI_DIR/step-2.log" && ! grep -q 'GUI_OK' "$GUI_DIR/step-2.log"; then
    pass "GUI workflow: ula-see lists the published widgets, ula-gui refuses without a display (no simulated click)"
else
    fail "GUI workflow" "unexpected output in $GUI_DIR/step-1.log / step-2.log"
fi

# 7. Verify doc-proxy workflow via ula-doc -> doc-proxy.sock.
DOC_RES="$($ULA_CMD --json ask --wait "lookup Arch wiki doc PipeWire")"
DOC_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$DOC_RES")"
if grep -q 'wiki.archlinux.org' "$LOG_DIR/tasks/$DOC_ID/step-1.log"; then
    pass "doc-proxy.sock curated wiki lookup succeeded"
else
    fail "doc-proxy lookup" "expected wiki.archlinux.org in $LOG_DIR/tasks/$DOC_ID/step-1.log"
fi

# 7b. ula-doc reads an installed manual through the same socket.
if [[ -e /usr/share/man/man1/bash.1.gz || -e /usr/share/man/man1/bash.1 ]]; then
    DOC_OUT="$(ULA_DOC_PROXY_SOCK="$RUN_DIR/doc-proxy.sock" "$ROOT_DIR/build/libexec/ula/ula-doc" man bash --match "pipefail|nocaseglob" 2>&1 || true)"
    if [[ "$DOC_OUT" == "[DOC man:bash(1) L"*'match="pipefail|nocaseglob"] '* && "$(wc -l <<<"$DOC_OUT")" -le 28 ]]; then
        pass "ula-doc man --match returns the option entry in at most 28 lines"
    else
        fail "ula-doc man --match" "$(head -5 <<<"$DOC_OUT")"
    fi
else
    echo "[SKIP] ula-doc man: no bash manual on this host"
fi
DOC_RC=0
WIKI_RC=0
WIKI_OUT="$(ULA_DOC_PROXY_SOCK="$RUN_DIR/doc-proxy.sock" "$ROOT_DIR/build/libexec/ula/ula-doc" wiki debian-man sshd_config.5 --match Port 2>&1)" || WIKI_RC=$?
if [[ "$WIKI_RC" -eq 4 && "$WIKI_OUT" == *offline_only* ]]; then
    pass "ula-doc wiki stays offline with --doc-offline (exit=4)"
else
    fail "ula-doc wiki offline" "exit=$WIKI_RC $WIKI_OUT"
fi
ULA_DOC_PROXY_SOCK="$RUN_DIR/doc-proxy.sock" "$ROOT_DIR/build/libexec/ula/ula-doc" man no-such-page-ula >/dev/null 2>&1 || DOC_RC=$?
if [[ "$DOC_RC" -eq 1 ]]; then
    pass "ula-doc reports a missing manual page (exit=1)"
else
    fail "ula-doc missing page" "exit=$DOC_RC"
fi

# 8. Verify Tier C approval gate: ask --wait pauses -> ula approve completes task.
APP_RES="$($ULA_CMD --json ask --wait "install package pipewire")"
APP_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$APP_RES")"
APP_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$APP_RES")"
if [[ "$APP_STATE" == "awaiting_approval" ]]; then
    APP_DONE="$($ULA_CMD --json approve "$APP_ID")"
    FINAL_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$APP_DONE")"
    if [[ "$FINAL_STATE" == "done" ]]; then
        pass "Tier C approval gate transitions awaiting_approval -> approve -> done"
    else
        fail "Tier C approval completion" "expected done, got $FINAL_STATE"
    fi
else
    fail "Tier C approval pause" "expected awaiting_approval, got $APP_STATE"
fi

# 8a. ula-pkg-local: "inspect" runs without approval; for "install" ulad
#     inspects the archive itself, shows that report in the approval request
#     and pins the SHA-256 it computed into the approved command.
if [ "$(id -u)" != "0" ] && command -v dpkg-deb >/dev/null 2>&1; then
    DEB_SRC="$WORK_DIR/debsrc"; mkdir -p "$DEB_SRC/DEBIAN" "$DEB_SRC/usr/bin"
    printf 'Package: hello-ula\nVersion: 1.0\nArchitecture: all\nMaintainer: t <t@example.invalid>\nDescription: t\n' > "$DEB_SRC/DEBIAN/control"
    printf '#!/bin/sh\necho postinst-marker-7731\n' > "$DEB_SRC/DEBIAN/postinst"; chmod 0755 "$DEB_SRC/DEBIAN/postinst"
    printf '#!/bin/sh\n' > "$DEB_SRC/usr/bin/hello-ula"; chmod 0755 "$DEB_SRC/usr/bin/hello-ula"
    dpkg-deb --root-owner-group -b "$DEB_SRC" "$PKG_ROOT/hello-ula_1.0_all.deb" >/dev/null
    DEB_SHA="$(sha256sum "$PKG_ROOT/hello-ula_1.0_all.deb" | cut -d' ' -f1)"
    PL_RES="$($ULA_CMD --json ask --wait "install local package $PKG_ROOT/hello-ula_1.0_all.deb")"
    PL_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$PL_RES")"
    PL_INFO="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t["step"], t.get("pending_tool",""), t.get("approval_reason","")); print(t.get("pending_command",""))' "$PL_RES")"
    PL_DONE="$($ULA_CMD --json approve "$PL_ID")"
    PL_FINAL="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$PL_DONE")"
    PL_AUDIT="$LOG_DIR/tasks/$PL_ID/audit.jsonl"
    if [[ "$PL_INFO" == "awaiting_approval 2 ula-pkg-local always"* && "$PL_INFO" == *"ula-pkg-local install --sha256 $DEB_SHA "* && \
          "$PL_INFO" == *"PACKAGE name=hello-ula version=1.0"* && "$PL_INFO" == *"| echo postinst-marker-7731"* && \
          "$PL_FINAL" == "done" ]] && grep -q '"event":"install_inspect"' "$PL_AUDIT" && \
          grep '"event":"tool_exec"' "$PL_AUDIT" | grepq "\"--sha256\",\"$DEB_SHA\""; then
        pass "ula-pkg-local: inspect needs no approval; install approval shows ulad's report and pins the SHA-256"
    else
        fail "ula-pkg-local ulad flow" "info=$PL_INFO final=$PL_FINAL audit=$(cat "$PL_AUDIT" 2>/dev/null)"
    fi
else
    echo "  (skipping ula-pkg-local ulad flow: needs dpkg-deb and a non-root run)"
fi

# 8a-2. ula-fw-install: approval shows provenance + pinned hash; the file
#       lands in <fw root>/updates/; ula rollback removes it again.
if [ "$(id -u)" != "0" ]; then
    head -c 4096 /dev/urandom > "$FW_SRC/blob.bin"
    FW_SHA="$(sha256sum "$FW_SRC/blob.bin" | cut -d' ' -f1)"
    FW_RES="$($ULA_CMD --json ask --wait "install firmware $FW_SRC/blob.bin as rtl_bt/rtl8761bu_fw.bin")"
    FW_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$FW_RES")"
    FW_INFO="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t["step"]); print(t.get("pending_command",""))' "$FW_RES")"
    FW_DONE="$($ULA_CMD --json approve "$FW_ID")"
    FW_FINAL="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t.get("can_rollback", False))' "$FW_DONE")"
    FW_FILE="$FW_ROOT/updates/rtl_bt/rtl8761bu_fw.bin"
    FW_INSTALLED="$(sha256sum "$FW_FILE" 2>/dev/null | cut -d' ' -f1)"
    $ULA_CMD rollback "$FW_ID" >/dev/null 2>&1 || true
    if [[ "$FW_INFO" == "awaiting_approval 2"* && "$FW_INFO" == *"ula-fw-install install --sha256 $FW_SHA --dest rtl_bt/rtl8761bu_fw.bin "* && \
          "$FW_INFO" == *"PROVENANCE NOT downloaded by ula-fetch"* && "$FW_INFO" == *"FW_TARGET "*"status=new"* && \
          "$FW_FINAL" == "done True" && "$FW_INSTALLED" == "$FW_SHA" && ! -e "$FW_FILE" ]]; then
        pass "ula-fw-install: approval shows provenance and pins the SHA-256; file in updates/; rollback removes it"
    else
        fail "ula-fw-install ulad flow" "info=$FW_INFO final=$FW_FINAL installed=$FW_INSTALLED exists_after_rollback=$([ -e "$FW_FILE" ] && echo yes || echo no)"
    fi
fi

# 8a-2b. Boot settings: patch /etc/default/grub (approval), --grub-rebuild
#        (approval), and a rollback restores the file and rebuilds grub.cfg.
mkdir -p "$ETC_ROOT/default"
printf 'GRUB_DEFAULT=saved\nGRUB_TIMEOUT=5\nGRUB_THEME="/usr/share/grub/themes/x/theme.txt"\n' > "$ETC_ROOT/default/grub"
GR_RES="$($ULA_CMD --json ask --wait "set the grub timeout to 3")"
GR_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$GR_RES")"
GR_S1="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t["step"], t.get("pending_tool",""))' "$GR_RES")"
GR_RES2="$($ULA_CMD --json approve "$GR_ID")"
GR_S2="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t["step"]); print(t.get("pending_command",""))' "$GR_RES2")"
GR_RES3="$($ULA_CMD --json approve "$GR_ID")"
GR_S3="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t.get("can_rollback", False))' "$GR_RES3")"
GR_CFG_AFTER="$(cat "$BOOT_ROOT/grub/grub.cfg")"
GR_PREV="$(cat "$BOOT_ROOT/grub/grub.cfg.ula-prev" 2>/dev/null)"
GR_RB="$($ULA_CMD --json rollback "$GR_ID" 2>&1 || true)"
GR_CFG_RB="$(cat "$BOOT_ROOT/grub/grub.cfg")"
GR_CALLS="$(wc -l < "$WORK_DIR/mkconfig.calls" 2>/dev/null || echo 0)"
GR_REPLAY="$(grep -cF "ula-etc-patch\" '--grub-rebuild'" "$LOG_DIR/tasks/$GR_ID/reproduce.sh" 2>/dev/null || true)"
if [[ "$GR_S1" == "awaiting_approval 2 ula-etc-patch" && "$GR_S2" == "awaiting_approval 3"* && "$GR_S2" == *"--grub-rebuild"* && \
      "$GR_S3" == "done True" && "$GR_CFG_AFTER" == *"GRUB_TIMEOUT=3"* && "$GR_PREV" == "original cfg" && \
      "$GR_RB" == *"rebuilt grub.cfg"* && "$GR_CFG_RB" == *"GRUB_TIMEOUT=5"* && "$GR_CFG_RB" == *"GRUB_THEME"* && \
      "$GR_CALLS" == "2" && "$GR_REPLAY" == "1" ]]; then
    pass "ula-etc-patch --grub-rebuild: approved after the default/grub patch, keeps grub.cfg.ula-prev; rollback rebuilds; replayed"
else
    fail "grub rebuild flow" "s1=$GR_S1 s2=$GR_S2 s3=$GR_S3 after=$GR_CFG_AFTER prev=$GR_PREV rb=$GR_RB cfg_rb=$GR_CFG_RB calls=$GR_CALLS replay=$GR_REPLAY"
fi

# 8a-3. ula-cert-op: key generation waits for approval (tier_c_all), pubinfo
#       does not; the private key appears nowhere in ULA's logs or artifacts.
if [ "$(id -u)" != "0" ] && command -v openssl >/dev/null 2>&1; then
    CO_RES="$($ULA_CMD --json ask --wait "generate wireguard key")"
    CO_ID="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["id"])' "$CO_RES")"
    CO_STATE="$(python3 -c 'import json,sys; t=json.loads(sys.argv[1]); print(t["state"], t["step"])' "$CO_RES")"
    CO_DONE="$($ULA_CMD --json approve "$CO_ID")"
    CO_FINAL="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$CO_DONE")"
    CO_DIR="$LOG_DIR/tasks/$CO_ID"
    WG_PRIV="$(cat "$CERT_ETC/wireguard/wg0.key" 2>/dev/null || true)"
    WG_PUB="$(cat "$CERT_ETC/wireguard/wg0.pub" 2>/dev/null || true)"
    CO_APPROVALS="$(grep -c '"event":"approval_requested"' "$CO_DIR/audit.jsonl" 2>/dev/null || true)"
    if [[ "$CO_STATE" == "awaiting_approval 1" && "$CO_FINAL" == "done" && -n "$WG_PRIV" && "$CO_APPROVALS" == "1" ]] && \
       grep -q "PUBKEY $WG_PUB" "$CO_DIR/step-2.log" && \
       ! grep -rqF "$WG_PRIV" "$CO_DIR" "$WORK_DIR/ulad.stdout.log" "$STATE_DIR" && \
       [[ "$(stat -c %a "$CERT_ETC/wireguard/wg0.key")" == "600" ]]; then
        pass "ula-cert-op: keygen approved once, pubinfo unapproved, private key absent from logs/audit/state (0600 on disk)"
    else
        fail "ula-cert-op ulad flow" "state=$CO_STATE final=$CO_FINAL approvals=$CO_APPROVALS priv_len=${#WG_PRIV}"
    fi
fi

# 8b. CLI: status <id>, logs -f on a finished task, exit codes 4 (offline) / 3 (no permission).
ONE_LINE="$($ULA_CMD status "$PATCH_ID" 2>/dev/null | grep -c "^- $PATCH_ID " || true)"
ONE_JSON="$($ULA_CMD status "$PATCH_ID" --json 2>/dev/null | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])' 2>/dev/null || true)"
FOLLOW_RC=0; timeout 20 $ULA_CMD logs -f "$PATCH_ID" >/dev/null 2>&1 || FOLLOW_RC=$?
OFFLINE_RC=0; "$ROOT_DIR/build/bin/ula" --sock "$WORK_DIR/no-such.sock" status >/dev/null 2>&1 || OFFLINE_RC=$?
python3 -c 'import socket,sys,os,time; s=socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.listen(); os.chmod(sys.argv[1],0); time.sleep(5)' "$WORK_DIR/locked.sock" &
LOCK_PID=$!; sleep 0.5
DENIED_RC=0; "$ROOT_DIR/build/bin/ula" --sock "$WORK_DIR/locked.sock" status >/dev/null 2>&1 || DENIED_RC=$?
kill "$LOCK_PID" 2>/dev/null || true
if [ "$(id -u)" = "0" ]; then DENIED_RC=3; fi  # root ignores socket permissions
if [ "$ONE_LINE" = "1" ] && [ "$ONE_JSON" = "$PATCH_ID" ] && [ "$FOLLOW_RC" = "0" ] && [ "$OFFLINE_RC" = "4" ] && [ "$DENIED_RC" = "3" ]; then
    pass "ula status <id>, logs -f (finished task), exit codes 4 offline / 3 unauthorized"
else
    fail "ula CLI status/logs/exit codes" "line=$ONE_LINE json=$ONE_JSON follow_rc=$FOLLOW_RC offline_rc=$OFFLINE_RC denied_rc=$DENIED_RC"
fi

# 9. Verify worker.sock privilege separation + Web UI HTTP dashboard + bundle export + prefs.
WEB_ADDR="$(python3 -c 'import json; print(json.load(open("'"$RUN_DIR/ulad.json"'"))["web_addr"])')"
EXPORT_TGZ="$WORK_DIR/support-bundle.tar.gz"
$ULA_CMD export "$PATCH_ID" --out "$EXPORT_TGZ" >/dev/null

# 9a. ula export writes client-side: 0600, never overwrites, --out - streams,
#     default ./<id>-bundle.tar.gz; ulad refuses the old server-side write form.
EXPORT_MODE="$(stat -c %a "$EXPORT_TGZ" 2>/dev/null || echo missing)"
if $ULA_CMD export "$PATCH_ID" --out "$EXPORT_TGZ" >/dev/null 2>&1; then OVERWRITE=allowed; else OVERWRITE=refused; fi
STDOUT_LIST="$($ULA_CMD export "$PATCH_ID" --out - | tar tzf - 2>/dev/null | grep -c 'reproduce.sh' || true)"
DEFAULT_NAME="$( (cd "$WORK_DIR" && $ULA_CMD export "$PATCH_ID" >/dev/null && ls "$PATCH_ID-bundle.tar.gz") 2>/dev/null || echo missing)"
POST_CODE="$(python3 - "$RUN_DIR/operator.sock" <<'PYEOF'
import http.client, socket, sys
class U(http.client.HTTPConnection):
    def __init__(self, p): super().__init__("localhost"); self.p = p
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); self.sock.connect(self.p)
c = U(sys.argv[1]); c.request("POST", "/v1/export", '{"task_id":"x","out_path":"/tmp/ula-should-not-exist.tgz"}', {"Content-Type": "application/json"})
print(c.getresponse().status)
PYEOF
)"
if [ "$EXPORT_MODE" = "600" ] && [ "$OVERWRITE" = "refused" ] && [ "$STDOUT_LIST" = "1" ] && [ "$DEFAULT_NAME" = "$PATCH_ID-bundle.tar.gz" ] && [ "$POST_CODE" = "405" ]; then
    pass "ula export writes client-side (0600, no overwrite, --out -, default name); POST server-side write refused"
else
    fail "ula export client-side" "mode=$EXPORT_MODE overwrite=$OVERWRITE stdout=$STDOUT_LIST default=$DEFAULT_NAME post=$POST_CODE"
fi

# 9b. The exported bundle replays on its own: the scrubbed template copy still
#     matches its pinned SHA-256, so a dry run finds every input.
BUNDLE_X="$WORK_DIR/bundle-extract"; mkdir -p "$BUNDLE_X"
tar xzf "$EXPORT_TGZ" -C "$BUNDLE_X"
BDRY_RC=0
BDRY_OUT="$(DRY_RUN=1 ULA_LIBEXEC="$LIBEXEC_DIR" sh "$BUNDLE_X/$PATCH_ID/reproduce.sh" 2>&1)" || BDRY_RC=$?
if [[ "$BDRY_RC" == "0" && "$BDRY_OUT" != *"MISSING_INPUT"* && "$BDRY_OUT" == *"--template $BUNDLE_X/$PATCH_ID/patches/"* ]]; then
    pass "exported bundle: reproduce.sh dry run finds the template copy inside the bundle"
else
    fail "exported bundle replay" "rc=$BDRY_RC out=$BDRY_OUT"
fi
PREF_OUT="$($ULA_CMD pref set ui_theme dark)"

OP_TOK="$($ULA_CMD token 2>/dev/null || true)"
# Ledger lines as ula-fetch writes them (old 3-column format first).
printf '%s\t%s\t%s\n' "$(printf 'ef%.0s' $(seq 32))" "https://old.example/a.bin" "2026-01-01T00:00:00Z" >> "$STATE_DIR/fetch-ledger.tsv"
printf '%s\t%s\t%s\t%s\n' "$(printf 'cd%.0s' $(seq 32))" "https://fw.example/x.bin?k=$SECRET_VAL" "2026-12-19T10:00:00Z" "task-9999-test" >> "$STATE_DIR/fetch-ledger.tsv"
PRIV_CHECK="$(python3 - "$RUN_DIR/worker.sock" "$WEB_ADDR" "$SECRET_VAL" "$EXPORT_TGZ" "$OP_TOK" "$RUN_DIR/operator.sock" <<'PYEOF'
import http.client, json, socket, sys, tarfile, urllib.error, urllib.request

worker_sock, web_addr, secret_val, tgz_path, op_tok = sys.argv[1:6]

class UnixConn(http.client.HTTPConnection):
    def __init__(self, path):
        super().__init__("localhost")
        self.path = path
    def connect(self):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.connect(self.path)
        self.sock = s

c = UnixConn(worker_sock)
c.request("GET", "/v1/health")
r1 = c.getresponse(); r1.read()
c.request("GET", "/v1/secret/list")
r2 = c.getresponse(); r2.read()
c.request("POST", "/v1/approve", b"{}")
r3 = c.getresponse(); r3.read()
c.close()

assert r1.status == 200, f"worker health={r1.status}"
assert r2.status == 403, f"worker secret/list={r2.status}"
assert r3.status == 403, f"worker approve={r3.status}"

idx = urllib.request.urlopen(f"http://{web_addr}/")
html = idx.read().decode()
assert idx.headers.get("X-Frame-Options") == "DENY", "Web UI may be framed (clickjacking)"
api_raw = urllib.request.urlopen(urllib.request.Request(f"http://{web_addr}/api/tasks", headers={"Authorization": f"Bearer {op_tok}"})).read().decode()
assert "<!doctype html" in html.lower() and ("ULA Operator" in html or "UserLevelAssistant" in html), "Web UI HTML missing"
assert secret_val not in api_raw, "Secret leaked in Web UI /api/tasks"
data = json.loads(api_raw)
assert "wifi_psk" in data.get("secret_names", []), "secret name missing in Web UI"
assert "ARCH" in data.get("facts", {}), "FactSheet missing in Web UI"
assert isinstance(data.get("internal_secret_names"), list) and "wifi_psk" not in data["internal_secret_names"], \
    f"internal_secret_names: {data.get('internal_secret_names')}"
assert {"name": "wifi_psk", "target": "wpa_supplicant.conf", "ssid": "ULA-POC"} in data.get("secret_bindings", []), \
    f"CLI binding missing in Web UI snapshot: {data.get('secret_bindings')}"

def web_post(path, body, tok=op_tok):
    req = urllib.request.Request(f"http://{web_addr}{path}", data=json.dumps(body).encode(),
                                 headers={"Authorization": f"Bearer {tok}", "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode()

st, _ = web_post("/api/secret/bind", {"name": "wifi_psk", "target": "NetworkManager/system-connections/Lab.nmconnection", "ssid": "Lab"}, tok="wrong")
assert st == 401, f"web bind without the operator token: {st}"
st, _ = web_post("/api/secret/bind", {"name": "no_such", "target": "wpa_supplicant.conf", "ssid": "X"})
assert st == 404, f"web bind of an unknown secret: {st}"
st, body = web_post("/api/secret/bind", {"name": "wifi_psk", "target": "/etc/NetworkManager/system-connections/Lab.nmconnection", "ssid": "Lab"})
assert st == 200 and body["binding"]["target"] == "NetworkManager/system-connections/Lab.nmconnection", f"web bind: {st} {body}"
c = UnixConn(sys.argv[6]); c.request("GET", "/v1/secret/list"); lst = json.loads(c.getresponse().read()); c.close()
assert any(b["ssid"] == "Lab" for b in lst["bindings"]), f"web binding not visible to ula secret list: {lst}"
c = UnixConn(sys.argv[6]); c.request("POST", "/v1/reload"); rr = c.getresponse(); rl = json.loads(rr.read()); c.close()
assert rr.status == 200 and rl.get("ok") is True and rl.get("entries", 0) >= 1, f"reload verb: {rr.status} {rl}"
c = UnixConn(sys.argv[6]); c.request("GET", "/v1/reload"); rr = c.getresponse(); rr.read(); c.close()
assert rr.status == 405, f"GET /v1/reload: {rr.status}"
st, body = web_post("/api/secret/unbind", {"name": "wifi_psk", "target": "NetworkManager/system-connections/Lab.nmconnection"})
assert st == 200 and body["removed"] == 1, f"web unbind: {st} {body}"
caps = json.loads(urllib.request.urlopen(urllib.request.Request(f"http://{web_addr}/api/capabilities", headers={"Authorization": f"Bearer {op_tok}"})).read())
assert "vault_bind" in caps["features"], f"vault_bind not advertised: {caps}"
assert "fetch_log" in caps["features"] and "fetch_policy" in caps["features"], f"fetch features missing: {caps}"
def web_get(path):
    return json.loads(urllib.request.urlopen(urllib.request.Request(f"http://{web_addr}{path}", headers={"Authorization": f"Bearer {op_tok}"})).read())
flog = web_get("/api/fetch-log")
assert isinstance(flog, list) and flog and flog[0]["sha256"] == "cd" * 32 and flog[0]["task"] == "task-9999-test" \
    and flog[-1]["sha256"] == "ef" * 32 and "task" not in flog[-1], f"fetch-log: {flog}"
assert secret_val not in json.dumps(flog), "secret in fetch-log"
c = UnixConn(sys.argv[6]); c.request("GET", "/v1/fetch-log"); oplog = json.loads(c.getresponse().read()); c.close()
assert oplog == flog, f"operator fetch-log differs from the Web API: {oplog}"
c = UnixConn(worker_sock); c.request("GET", "/v1/fetch-log"); rr = c.getresponse(); rr.read(); c.close()
assert rr.status == 403, f"fetch-log on the worker socket: {rr.status}"
cat = web_get("/api/helpers")
assert "helpers_inventory" in caps["features"] and any(h["name"] == "ula-dmesg" and h["tier"] == "B" for h in cat["helpers"]), f"helpers: {cat}"
assert "ula-pkg-install install" in cat["approval"]["always"], f"helpers: {cat}"
fpol = web_get("/api/fetch-policy")
assert fpol["mode"] == "sources" and isinstance(fpol["source_hosts"], list) and fpol["max_bytes"] > 0, f"fetch-policy: {fpol}"

with tarfile.open(tgz_path, "r:gz") as tf:
    names = tf.getnames()
    assert any(n.endswith("reproduce.sh") for n in names), "reproduce.sh missing in tar"
    for m in tf.getmembers():
        if m.isfile():
            content = tf.extractfile(m).read().decode(errors="ignore")
            assert secret_val not in content, f"Secret leaked in {m.name}"

print("PRIV_WEB_EXPORT_OK")
PYEOF
)"

if [[ "$PRIV_CHECK" == "PRIV_WEB_EXPORT_OK" && "$PREF_OUT" == *"PREF_SET ui_theme=dark"* ]]; then
    pass "worker.sock isolation (403 on secrets/approve), Web UI (+ secret bind/unbind, fetch log/policy), pref, & sanitized .tar.gz export"
else
    fail "worker/webui/export check" "result=$PRIV_CHECK pref=$PREF_OUT"
fi

# 10. Status + secret removal checks.
ST_OUT="$($ULA_CMD status)"
RM_OUT="$($ULA_CMD secret rm wifi_psk)"
if [[ "$ST_OUT" == *"ULAD pid="*"MODEL provider="*" approval_policy="* && "$RM_OUT" == *"SECRET_REMOVED name=wifi_psk"* ]] && \
   ! grep -q '^wifi_psk' "$STATE_DIR/secrets.bind"; then
    pass "ula status and ula secret rm verified (bindings dropped with the secret)"
else
    fail "ula status/rm" "st=$ST_OUT rm=$RM_OUT"
fi

# 11. Launch isolated ula-worker over worker.sock and verify remote helper execution.
"$BIN_DIR/ula-worker" \
    --sock "$RUN_DIR/worker.sock" \
    --libexec-dir "$LIBEXEC_DIR" \
    --x11-run-dir "$RUN_DIR" \
    >"$WORK_DIR/worker.stdout.log" 2>&1 &
WORKER_PID=$!

WORKER_CONNECTED=0
for _ in $(seq 1 30); do
    ST_JSON="$($ULA_CMD --json status 2>/dev/null || true)"
    if python3 -c 'import json,sys; d=json.loads(sys.argv[1]); sys.exit(0 if d.get("worker_connected") is True else 1)' "$ST_JSON" 2>/dev/null; then
        WORKER_CONNECTED=1
        break
    fi
    sleep 0.1
done

if [[ "$WORKER_CONNECTED" -eq 1 ]]; then
    WK_RES="$($ULA_CMD --json ask --wait "diagnose audio controller reset")"
    WK_STATE="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["state"])' "$WK_RES")"
    if [[ "$WK_STATE" == "done" ]] && grep -q 'ula-worker started' "$WORK_DIR/worker.stdout.log"; then
        pass "ula-worker connected via worker.sock and executed task cleanly"
    else
        fail "ula-worker task execution" "state=$WK_STATE res=$WK_RES"
    fi
else
    fail "ula-worker connection" "worker_connected did not become true"
    cat "$WORK_DIR/worker.stdout.log"
fi

echo "=== Milestone 2 Summary: PASS=$PASS FAIL=$FAIL ==="
[[ $FAIL -eq 0 ]]
