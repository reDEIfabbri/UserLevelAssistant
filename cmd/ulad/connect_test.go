package main

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	ulactx "ula/internal/context"
	"ula/internal/helpers"
)

func connectDaemon(t *testing.T) (*Daemon, func(path string, body any) (int, map[string]any)) {
	t.Helper()
	d := historyDaemon(t, "[connect]\nenabled = true\n")
	for name, script := range map[string]string{
		"ula-journal":  "echo \"args: $*\"; echo " + quotedForShell(quotedSecret),
		"ula-svc":      "echo ran > \"$(dirname \"$0\")/svc-ran\"; echo ok",
		"ula-hw-probe": "i=0; while [ $i -lt 90 ]; do echo \"line $i\"; i=$((i+1)); done",
	} {
		if err := os.WriteFile(filepath.Join(d.cfg.LibexecDir, name), []byte("#!/bin/sh\n"+script+"\n"), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	h := d.connectHandler()
	return d, func(path string, body any) (int, map[string]any) {
		b, _ := json.Marshal(body)
		w := httptest.NewRecorder()
		h.ServeHTTP(w, httptest.NewRequest(http.MethodPost, path, bytes.NewReader(b)))
		var out map[string]any
		_ = json.Unmarshal(w.Body.Bytes(), &out)
		return w.Code, out
	}
}

func quotedForShell(s string) string { return "'" + strings.ReplaceAll(s, "'", `'\''`) + "'" }

type args = map[string]any

func TestConnectIsOffByDefault(t *testing.T) {
	if historyDaemon(t, "").cfg.Connect {
		t.Error("on without a setting")
	}
	if historyDaemon(t, "[connect]\nenabled = \"yes\"\n").cfg.Connect {
		t.Error("on with an unclear value")
	}
	shipped, err := os.ReadFile("../../configs/config.toml")
	if err != nil {
		t.Fatal(err)
	}
	if historyDaemon(t, string(shipped)).cfg.Connect {
		t.Error("on in the shipped config.toml")
	}
	if _, err := newDaemon(DaemonConfig{Connect: true, StrictLocalLLM: true}); err == nil || !strings.Contains(err.Error(), "strict_local_llm") {
		t.Errorf("starts together with strict_local_llm: %v", err)
	}
}

func TestConnectSession(t *testing.T) {
	d, post := connectDaemon(t)
	_, res := post("/v1/tools", args{})
	if n := len(res["tools"].([]any)); n != len(helpers.Readers()) || len(d.order) != 0 {
		t.Errorf("%d tools, and %d tasks before the first call", n, len(d.order))
	}
	code, res := post("/v1/session", args{"client": "claude-code<script>\x1b[31m"})
	if code != 200 {
		t.Fatalf("session: %d", code)
	}
	id := res["session"].(string)
	tr := d.tasks[d.order[0]]
	if g := tr.snap.Goal; !strings.Contains(g, `"claude-codescript31m"`) || tr.snap.State != "running" {
		t.Errorf("goal %q, state %s", g, tr.snap.State)
	}

	_, res = post("/v1/call", args{"session": id, "tool": "ula-journal", "args": []string{"--kernel"}})
	out := res["output"].(string)
	if !strings.Contains(out, "args: --kernel") || strings.Contains(out, quotedSecret) {
		t.Errorf("output %q", out)
	}
	_, res = post("/v1/call", args{"session": id, "tool": "ula-hw-probe", "args": []string{"--summary"}})
	if out := res["output"].(string); !strings.Contains(out, "ula-slice step-2.log") {
		t.Errorf("long output is not sliced: %q", out)
	}

	// Refused before anything runs, and recorded.
	for _, c := range [][]string{{"ula-svc", "stop", "ssh.service"}, {"ula-pkg-install", "install", "--", "vim"}, {"ula-fetch", "https://example.org"}, {"../ula-journal"}, {"ula-journal", "--unit\nx"}} {
		_, res = post("/v1/call", args{"session": id, "tool": c[0], "args": c[1:]})
		if res["exit_code"].(float64) != 3 || !strings.Contains(res["output"].(string), "POLICY_DENY") {
			t.Errorf("%v: %v", c, res)
		}
	}
	if _, err := os.Stat(filepath.Join(d.cfg.LibexecDir, "svc-ran")); err == nil {
		t.Error("a refused helper ran")
	}
	audit, _ := os.ReadFile(filepath.Join(d.cfg.LogDir, "tasks", tr.snap.ID, "audit.jsonl"))
	if n := strings.Count(string(audit), `"policy_deny"`); n != 5 {
		t.Errorf("%d refusals recorded", n)
	}

	if code, _ := post("/v1/call", args{"session": "0000", "tool": "ula-journal"}); code != 404 {
		t.Errorf("unknown session: %d", code)
	}
	post("/v1/end", args{"session": id})
	if tr.snap.State != "done" || !strings.Contains(tr.snap.Summary, "7 calls") {
		t.Errorf("after the end: %s %q", tr.snap.State, tr.snap.Summary)
	}
	if code, _ := post("/v1/call", args{"session": id, "tool": "ula-journal"}); code != 404 {
		t.Errorf("call after the end: %d", code)
	}
}

func TestConnectLimits(t *testing.T) {
	d, post := connectDaemon(t)
	var id string
	for i := 0; i < connectMaxSessions; i++ {
		code, res := post("/v1/session", args{})
		if code != 200 {
			t.Fatalf("session %d: %d", i, code)
		}
		id = res["session"].(string)
	}
	if code, _ := post("/v1/session", args{}); code != 429 {
		t.Errorf("one session too many: %d", code)
	}
	d.connect.sessions[id].calls = connectMaxCalls
	if _, res := post("/v1/call", args{"session": id, "tool": "ula-journal"}); !strings.Contains(res["output"].(string), "maximum") {
		t.Errorf("one call too many: %v", res)
	}
	// Nothing of the operator or the worker is on this socket.
	for _, p := range []string{"/v1/approve", "/v1/ask", "/v1/secret/list", "/v1/auth/token", "/v1/jobs/next", "/v1/status"} {
		if code, _ := post(p, args{}); code != 404 {
			t.Errorf("%s: %d", p, code)
		}
	}
}

// Every offered helper needs the line that explains its arguments.
func TestConnectToolsAreExplained(t *testing.T) {
	for _, h := range helpers.Readers() {
		if ulactx.ToolUsage(h.Name) == "" {
			t.Errorf("%s: no usage text in internal/context/prompt.go", h.Name)
		}
	}
}
