package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

type toServer struct{ url string }

func (t toServer) RoundTrip(r *http.Request) (*http.Response, error) {
	r.URL.Host = strings.TrimPrefix(t.url, "http://")
	return http.DefaultTransport.RoundTrip(r)
}

func runLines(t *testing.T, h http.HandlerFunc, lines ...string) map[string]map[string]any {
	t.Helper()
	srv := httptest.NewServer(h)
	defer srv.Close()
	var out bytes.Buffer
	if err := cmdMCP(&http.Client{Transport: toServer{srv.URL}}, strings.NewReader(strings.Join(lines, "\n")+"\n"), &out); err != nil {
		t.Fatal(err)
	}
	res := map[string]map[string]any{}
	for _, l := range strings.Split(strings.TrimSpace(out.String()), "\n") {
		var m map[string]any
		if err := json.Unmarshal([]byte(l), &m); err != nil {
			t.Fatalf("not one JSON object per line: %q", l)
		}
		res[fmt.Sprint(m["id"])] = m
	}
	return res
}

func TestMCP(t *testing.T) {
	sessions, ended := 0, ""
	h := func(w http.ResponseWriter, r *http.Request) {
		var b map[string]any
		_ = json.NewDecoder(r.Body).Decode(&b)
		switch r.URL.Path {
		case "/v1/tools":
			if sessions != 0 {
				t.Error("a session was opened before the first call")
			}
			fmt.Fprint(w, `{"tools":[{"name":"ula-svc","title":"Services","usage":"list | stop","allowed":"list ..."}]}`)
		case "/v1/session":
			sessions++
			fmt.Fprintf(w, `{"session":"s%d"}`, sessions)
		case "/v1/call":
			if b["session"] == "s1" { // as after a restart of ulad
				http.Error(w, "no such session", 404)
				return
			}
			fmt.Fprintf(w, `{"output":"%v %v","exit_code":1}`, b["tool"], b["args"])
		case "/v1/end":
			ended = fmt.Sprint(b["session"])
			w.WriteHeader(204)
		}
	}
	res := runLines(t, h,
		`{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"test"}}}`,
		`{"jsonrpc":"2.0","method":"notifications/initialized"}`,
		`{"jsonrpc":"2.0","id":"two","method":"tools/list"}`,
		`{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"ula-svc","arguments":{"args":["list"]}}}`,
		`{"jsonrpc":"2.0","id":4,"method":"server/discover"}`,
		`nonsense`)
	if len(res) != 5 {
		t.Errorf("%d answers: %v", len(res), res)
	}
	if v := res["1"]["result"].(map[string]any)["protocolVersion"]; v != "2025-06-18" {
		t.Errorf("version %v", v)
	}
	tool := res["two"]["result"].(map[string]any)["tools"].([]any)[0].(map[string]any)
	if d := tool["description"].(string); !strings.Contains(d, "Here only: list ...") {
		t.Errorf("description %q", d)
	}
	call := res["3"]["result"].(map[string]any)
	if s := fmt.Sprint(call); call["isError"] != true || !strings.Contains(s, "ula-svc [list]") || !strings.Contains(s, "[exit code 1]") {
		t.Errorf("call %v", call)
	}
	if res["4"]["error"] == nil || res["<nil>"]["error"] == nil {
		t.Error("an unknown method or a broken line is not an error")
	}
	if sessions != 2 || ended != "s2" {
		t.Errorf("%d sessions, ended %q", sessions, ended)
	}
}

func TestMCPWithoutUlad(t *testing.T) {
	var out bytes.Buffer
	c := &http.Client{Transport: toServer{"http://127.0.0.1:1"}}
	_ = cmdMCP(c, strings.NewReader(`{"jsonrpc":"2.0","id":1,"method":"tools/list"}`+"\n"), &out)
	if !strings.Contains(out.String(), "Is ulad running") {
		t.Errorf("answer %q", out.String())
	}
}

func TestConnectArgv(t *testing.T) {
	argv := strings.Join(connectArgv(connectApps["claude"], "xterm", []string{"--resume"}), "\n")
	for _, want := range []string{"User=ula-app", "TemporaryFileSystem=/:ro", "NoNewPrivileges=yes", "CapabilityBoundingSet=\n",
		"ExecStartPre=+/usr/sbin/nft -f /etc/nftables.d/91-ula-connect.nft", "/usr/bin/env\nclaude\n--strict-mcp-config", "--tools=\n"} {
		if !strings.Contains(argv, want) {
			t.Errorf("no %q in\n%s", want, argv)
		}
	}
	if !strings.HasSuffix(argv, "\n--resume") {
		t.Error("the user's options are not last")
	}
	for _, bad := range []string{"/home", "/media", "/root", "operator.sock", "BindReadOnlyPaths=/etc\n", "BindReadOnlyPaths=/var", "BindReadOnlyPaths=/run/ula\n"} {
		if strings.Contains(argv, bad) {
			t.Errorf("%q is visible to the app", bad)
		}
	}
}

func TestTermsNotice(t *testing.T) {
	app := connectApps["claude"]
	marker := filepath.Join(t.TempDir(), "ula", "connect-notice-claude")
	show := func(ask bool, in string) (string, bool) {
		var out bytes.Buffer
		ok := showTerms(app, marker, ask, strings.NewReader(in), &out)
		return out.String(), ok
	}
	if out, ok := show(true, ""); ok || !strings.Contains(out, "consumer-terms") || !strings.Contains(out, "commercial-terms") {
		t.Errorf("closed input must not count as a confirmation: %v %q", ok, out)
	}
	if out, ok := show(false, ""); !ok || out == "" {
		t.Errorf("without a terminal: %v %q", ok, out)
	}
	if out, ok := show(true, "\n"); !ok || out == "" {
		t.Errorf("first start: %v %q", ok, out)
	}
	if out, ok := show(true, ""); !ok || out != "" {
		t.Errorf("shown again after it was confirmed: %v %q", ok, out)
	}
	if err := os.WriteFile(marker, []byte("an older notice"), 0o600); err != nil {
		t.Fatal(err)
	}
	if out, _ := show(true, "\n"); out == "" {
		t.Error("a changed notice must be shown again")
	}
}
