package webui

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"ula/internal/dlp"
	"ula/internal/helpers"
	"ula/internal/replay"
)

type fakeProvider struct {
	bindings []dlp.Binding
	brain    BrainConfig
	secrets  map[string]string
	prefs    map[string]string
}

func newFakeProvider() *fakeProvider {
	return &fakeProvider{
		brain:   BrainConfig{Backend: "demo", StrictLocalLLM: true},
		secrets: map[string]string{"wifi_psk": "TopSecretWifi42"},
		prefs:   map[string]string{"approval_policy": "tier_c_pkg"},
	}
}

func (f *fakeProvider) Tasks() []TaskSnapshot {
	return []TaskSnapshot{
		{
			ID:      "t-1",
			Goal:    "configure wifi with TopSecretWifi42",
			State:   "done",
			Backend: f.brain.Backend,
			Step:    2,
			Summary: "used TopSecretWifi42 cleanly",
		},
	}
}
func (f *fakeProvider) Facts() map[string]string { return map[string]string{"ARCH": "x86_64"} }
func (f *fakeProvider) SecretNames() []string {
	var out []string
	for k := range f.secrets {
		out = append(out, k)
	}
	return out
}
func (f *fakeProvider) Prefs() map[string]string { return f.prefs }
func (f *fakeProvider) SubmitGoal(g string) (TaskSnapshot, error) {
	return TaskSnapshot{ID: "t-2", Goal: g, State: "queued"}, nil
}
func (f *fakeProvider) ApproveTask(string, bool, string) error { return nil }
func (f *fakeProvider) RollbackTask(id string) (TaskSnapshot, error) {
	return TaskSnapshot{ID: id, Goal: "demo", State: "rolled_back", Summary: "rolled back"}, nil
}
func (f *fakeProvider) TaskDetail(id string) (TaskDetail, error) {
	return TaskDetail{
		Task:        TaskSnapshot{ID: id, Goal: "demo", State: "done", Backend: f.brain.Backend},
		Steps:       []replay.AuditEntry{{Step: 1, Event: "tool_exec", Tool: "ula-hw-probe", Summary: "TopSecretWifi42 leaked test"}},
		SessionLog:  "session log with TopSecretWifi42",
		ReproduceSh: "#!/bin/sh\necho ok\n",
	}, nil
}
func (f *fakeProvider) BrainStatus() BrainConfig {
	out := f.brain
	out.APIKey = ""
	out.ProviderKeys = map[string]bool{
		"gemini":     f.secrets["gemini_api_key"] != "",
		"openai":     f.secrets["openai_api_key"] != "",
		"openrouter": f.secrets["openrouter_api_key"] != "",
		"local_lan":  f.secrets["llm_api_key"] != "",
	}
	return out
}

func (f *fakeProvider) ConfigureBrain(c BrainConfig) error {
	secretName := "llm_api_key"
	switch strings.ToLower(c.Provider) {
	case "gemini":
		secretName = "gemini_api_key"
	case "openai":
		secretName = "openai_api_key"
	case "openrouter":
		secretName = "openrouter_api_key"
	}
	if c.APIKey != "" {
		f.secrets[secretName] = c.APIKey
	}
	c.HasAPIKey = f.secrets[secretName] != ""
	c.APIKey = ""
	f.brain = c
	return nil
}
func (f *fakeProvider) SetSecret(n, v string) error { f.secrets[n] = v; return nil }
func (f *fakeProvider) RemoveSecret(n string) bool  { delete(f.secrets, n); return true }
func (f *fakeProvider) SetPref(k, v string) error   { f.prefs[k] = v; return nil }
func (f *fakeProvider) FetchLog() []FetchLogEntry {
	return []FetchLogEntry{{SHA256: strings.Repeat("ab", 32), URL: "https://example.org/fw.bin?k=TopSecretWifi42", Time: "2026-12-19T10:00:00Z", Task: "t-1"}}
}
func (f *fakeProvider) Helpers() helpers.Catalog { return helpers.Describe() }

func (f *fakeProvider) FetchPolicy() FetchPolicyView {
	return FetchPolicyView{Mode: "sources", AllowedHosts: []string{"mirror.example"}, AllowedPorts: []int{443}, MaxBytes: 1 << 20, SourceHosts: []string{"deb.debian.org"}}
}
func (f *fakeProvider) InternalSecretNames() []string { return []string{"openai_api_key"} }
func (f *fakeProvider) SecretBindings() []dlp.Binding {
	return append([]dlp.Binding{}, f.bindings...)
}
func (f *fakeProvider) BindSecret(b dlp.Binding) (dlp.Binding, error) {
	if _, ok := f.secrets[b.Name]; !ok {
		return b, fmt.Errorf("%w: no secret named %q", ErrUnknownSecret, b.Name)
	}
	b, err := dlp.NormalizeBinding(b)
	if err != nil {
		return b, err
	}
	f.bindings = append(f.bindings, b)
	return b, nil
}
func (f *fakeProvider) UnbindSecret(name, target string) (int, error) {
	kept, n := f.bindings[:0], 0
	for _, b := range f.bindings {
		if b.Name == name && (target == "" || b.Target == target) {
			n++
			continue
		}
		kept = append(kept, b)
	}
	f.bindings = kept
	return n, nil
}
func (f *fakeProvider) ExportTaskBytes(string) ([]byte, error) { return []byte("tarball"), nil }
func (f *fakeProvider) DirectGUIAction(tool string, args []string) (string, int, error) {
	return "GUI_OK tool=" + tool, 0, nil
}

func TestWebUIScrubsSecretsAndExtendedAPIs(t *testing.T) {
	scrubber := dlp.NewScrubber()
	_ = scrubber.SetSecret("wifi_psk", "TopSecretWifi42")
	fp := newFakeProvider()
	srv := NewServer(fp, scrubber, nil)

	// Index HTML (contents are checked in ui_test.go)
	rec := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, newReq(http.MethodGet, "/", nil))
	if rec.Code != http.StatusOK || !strings.HasPrefix(rec.Header().Get("Content-Type"), "text/html") {
		t.Fatalf("unexpected index response code=%d type=%q", rec.Code, rec.Header().Get("Content-Type"))
	}

	// API tasks redacted
	rec2 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec2, newReq(http.MethodGet, "/api/tasks", nil))
	if rec2.Code != http.StatusOK {
		t.Fatalf("unexpected /api/tasks code=%d", rec2.Code)
	}
	if strings.Contains(rec2.Body.String(), "TopSecretWifi42") {
		t.Fatalf("plaintext secret leaked to /api/tasks: %s", rec2.Body.String())
	}

	// TaskDetail redacted
	rec3 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec3, newReq(http.MethodGet, "/api/task?id=t-1", nil))
	if rec3.Code != http.StatusOK || strings.Contains(rec3.Body.String(), "TopSecretWifi42") {
		t.Fatalf("task detail leaked secret or failed: code=%d body=%s", rec3.Code, rec3.Body.String())
	}

	// Brain POST never echoes api_key back
	reqBrain := newReq(http.MethodPost, "/api/brain", strings.NewReader(`{"backend":"local_lan","base_url":"http://127.0.0.1:11434","model":"qwen","api_key":"sk-supersecret","strict_local_llm":true}`))
	rec4 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec4, reqBrain)
	if rec4.Code != http.StatusOK || strings.Contains(rec4.Body.String(), "sk-supersecret") {
		t.Fatalf("brain endpoint leaked api_key or failed: code=%d body=%s", rec4.Code, rec4.Body.String())
	}
	var gotBrain BrainConfig
	_ = json.Unmarshal(rec4.Body.Bytes(), &gotBrain)
	if gotBrain.Backend != "local_lan" || !gotBrain.HasAPIKey {
		t.Fatalf("unexpected brain status: %+v", gotBrain)
	}

	// Provider-specific submenus: Gemini, OpenAI, OpenRouter never leak keys and track provider_keys
	for _, tc := range []struct {
		provider string
		url      string
		model    string
		secret   string
	}{
		{"gemini", "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-2.5-flash", "AIzaSySecretTestKey123"},
		{"openai", "https://api.openai.com/v1", "gpt-4o-mini", "sk-openai-secret-123"},
		{"openrouter", "https://openrouter.ai/api/v1", "anthropic/claude-3.7-sonnet", "sk-or-secret-123"},
	} {
		payload := `{"backend":"http_api","provider":"` + tc.provider + `","base_url":"` + tc.url + `","model":"` + tc.model + `","api_key":"` + tc.secret + `","strict_local_llm":false}`
		recP := httptest.NewRecorder()
		srv.Handler().ServeHTTP(recP, newReq(http.MethodPost, "/api/brain", strings.NewReader(payload)))
		if recP.Code != http.StatusOK || strings.Contains(recP.Body.String(), tc.secret) {
			t.Fatalf("%s POST failed or leaked key: code=%d body=%s", tc.provider, recP.Code, recP.Body.String())
		}
		var pb BrainConfig
		if err := json.Unmarshal(recP.Body.Bytes(), &pb); err != nil {
			t.Fatalf("%s unmarshal failed: %v", tc.provider, err)
		}
		if pb.Provider != tc.provider || !pb.HasAPIKey || !pb.ProviderKeys[tc.provider] {
			t.Fatalf("%s unexpected provider brain status: %+v", tc.provider, pb)
		}
	}

	// Secret set endpoint never returns secret value
	rec5 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec5, newReq(http.MethodPost, "/api/secret", strings.NewReader(`{"name":"db_pw","value":"Hidden99!"}`)))
	if rec5.Code != http.StatusOK || strings.Contains(rec5.Body.String(), "Hidden99!") {
		t.Fatalf("secret endpoint leaked or failed: code=%d body=%s", rec5.Code, rec5.Body.String())
	}

	// Direct GUI control allows ula-gui and rejects arbitrary binaries
	rec6 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec6, newReq(http.MethodPost, "/api/gui", strings.NewReader(`{"tool":"ula-gui","args":["click","#1"]}`)))
	if rec6.Code != http.StatusOK || !strings.Contains(rec6.Body.String(), "GUI_OK") {
		t.Fatalf("gui action failed: code=%d body=%s", rec6.Code, rec6.Body.String())
	}
	rec7 := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec7, newReq(http.MethodPost, "/api/gui", strings.NewReader(`{"tool":"bash","args":["-c","id"]}`)))
	if rec7.Code != http.StatusForbidden {
		t.Fatalf("expected 403 for disallowed gui tool, got %d", rec7.Code)
	}
}

func TestWebUIOperatorAuthAndRollback(t *testing.T) {
	scrubber := dlp.NewScrubber()
	fp := newFakeProvider()
	srv := NewServer(fp, scrubber, nil)
	const secretTok = "operator-secret-token-xyz123456"
	srv.SetAuthToken(secretTok)

	// Unauthenticated read routes are refused too (task logs, live view), GET /api/auth/status reports locked.
	for _, path := range []string{"/api/tasks", "/api/task?id=t-1", "/api/helpers"} {
		rTasks := httptest.NewRecorder()
		srv.Handler().ServeHTTP(rTasks, newReq(http.MethodGet, path, nil))
		if rTasks.Code != http.StatusUnauthorized {
			t.Fatalf("expected GET %s 401 without token, got %d", path, rTasks.Code)
		}
	}
	rTasksOK := httptest.NewRecorder()
	reqTasksOK := newReq(http.MethodGet, "/api/tasks", nil)
	reqTasksOK.Header.Set("Authorization", "Bearer "+secretTok)
	srv.Handler().ServeHTTP(rTasksOK, reqTasksOK)
	if rTasksOK.Code != http.StatusOK {
		t.Fatalf("expected GET /api/tasks 200 with bearer token, got %d", rTasksOK.Code)
	}
	rAuth := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rAuth, newReq(http.MethodGet, "/api/auth/status", nil))
	if !strings.Contains(rAuth.Body.String(), `"auth_required":true`) || !strings.Contains(rAuth.Body.String(), `"authenticated":false`) {
		t.Fatalf("unexpected /api/auth/status: %s", rAuth.Body.String())
	}

	// Unauthenticated mutating endpoints and export fail with 401.
	for _, tc := range []struct {
		method string
		path   string
		body   string
	}{
		{http.MethodPost, "/api/ask", `{"goal":"check"}`},
		{http.MethodPost, "/api/approve", `{"task_id":"t-1","allow":true}`},
		{http.MethodPost, "/api/rollback", `{"task_id":"t-1"}`},
		{http.MethodPost, "/api/pref", `{"key":"approval_policy","value":"auto"}`},
		{http.MethodPost, "/api/secret", `{"name":"a","value":"b"}`},
		{http.MethodPost, "/api/brain", `{"backend":"demo"}`},
		{http.MethodGet, "/api/export?task_id=t-1", ``},
	} {
		rec := httptest.NewRecorder()
		var req *http.Request
		if tc.body != "" {
			req = newReq(tc.method, tc.path, strings.NewReader(tc.body))
		} else {
			req = newReq(tc.method, tc.path, nil)
		}
		srv.Handler().ServeHTTP(rec, req)
		if rec.Code != http.StatusUnauthorized {
			t.Fatalf("%s %s expected 401 without token, got %d", tc.method, tc.path, rec.Code)
		}
	}

	// Bearer token authorizes POST /api/rollback.
	reqRB := newReq(http.MethodPost, "/api/rollback", strings.NewReader(`{"task_id":"t-1"}`))
	reqRB.Header.Set("Authorization", "Bearer "+secretTok)
	recRB := httptest.NewRecorder()
	srv.Handler().ServeHTTP(recRB, reqRB)
	if recRB.Code != http.StatusOK || !strings.Contains(recRB.Body.String(), `"rolled_back"`) {
		t.Fatalf("Bearer rollback failed: code=%d body=%s", recRB.Code, recRB.Body.String())
	}

	// Cookie login via POST /api/auth/login authorizes subsequent mutations.
	recLogin := httptest.NewRecorder()
	srv.Handler().ServeHTTP(recLogin, newReq(http.MethodPost, "/api/auth/login", strings.NewReader(`{"token":"`+secretTok+`"}`)))
	if recLogin.Code != http.StatusOK {
		t.Fatalf("login failed: code=%d body=%s", recLogin.Code, recLogin.Body.String())
	}
	cookies := recLogin.Result().Cookies()
	if len(cookies) == 0 {
		t.Fatalf("expected auth cookie from /api/auth/login")
	}
	reqPref := newReq(http.MethodPost, "/api/pref", strings.NewReader(`{"key":"approval_policy","value":"tier_c_all"}`))
	for _, c := range cookies {
		reqPref.AddCookie(c)
	}
	recPref := httptest.NewRecorder()
	srv.Handler().ServeHTTP(recPref, reqPref)
	if recPref.Code != http.StatusOK || !strings.Contains(recPref.Body.String(), `"tier_c_all"`) {
		t.Fatalf("cookie-authed pref failed: code=%d body=%s", recPref.Code, recPref.Body.String())
	}
}

// newReq builds a test request addressed to the loopback listener.
func newReq(method, target string, body io.Reader) *http.Request {
	r := httptest.NewRequest(method, target, body)
	r.Host = "127.0.0.1:8420"
	return r
}

func TestHostGuardBlocksDNSRebinding(t *testing.T) {
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	for host, want := range map[string]int{
		"127.0.0.1:8420":     http.StatusOK,
		"localhost:8420":     http.StatusOK,
		"[::1]:8420":         http.StatusOK,
		"192.168.1.20:8420":  http.StatusOK,
		"evil.example:8420":  http.StatusForbidden,
		"localhost.evil.com": http.StatusForbidden,
		"":                   http.StatusForbidden,
	} {
		r := httptest.NewRequest(http.MethodGet, "/", nil)
		r.Host = host
		rec := httptest.NewRecorder()
		srv.Handler().ServeHTTP(rec, r)
		if rec.Code != want {
			t.Errorf("Host %q: got %d, want %d", host, rec.Code, want)
		}
	}
}

func TestStreamRequiresTokenOrQueryToken(t *testing.T) {
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	const tok = "stream-operator-token-abcdef123"
	srv.SetAuthToken(tok)
	h := srv.requireStreamAuth(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { w.WriteHeader(http.StatusOK) }))
	for target, want := range map[string]int{
		"/stream.mjpeg":           http.StatusUnauthorized,
		"/stream.ts?token=wrong":  http.StatusUnauthorized,
		"/stream.ts?token=" + tok: http.StatusOK,
	} {
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, newReq(http.MethodGet, target, nil))
		if rec.Code != want {
			t.Errorf("%s: got %d, want %d", target, rec.Code, want)
		}
	}
	cookieReq := newReq(http.MethodGet, "/stream.mjpeg", nil)
	cookieReq.AddCookie(&http.Cookie{Name: "ula_operator_token", Value: tok})
	rec := httptest.NewRecorder()
	h.ServeHTTP(rec, cookieReq)
	if rec.Code != http.StatusOK {
		t.Errorf("cookie auth on stream: got %d", rec.Code)
	}
}

func TestSecretBindAPI(t *testing.T) {
	scrubber := dlp.NewScrubber()
	_ = scrubber.SetSecret("wifi_psk", "TopSecretWifi42")
	fp := newFakeProvider()
	h := NewServer(fp, scrubber, nil).Handler()
	post := func(path, body string) *httptest.ResponseRecorder {
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, newReq(http.MethodPost, path, strings.NewReader(body)))
		return rec
	}

	if rec := post("/api/secret/bind", `{"name":"nope","target":"wpa_supplicant.conf","ssid":"Home"}`); rec.Code != http.StatusNotFound {
		t.Fatalf("unknown secret: code=%d body=%s", rec.Code, rec.Body.String())
	}
	if rec := post("/api/secret/bind", `{"name":"wifi_psk","target":"../shadow","ssid":"Home"}`); rec.Code != http.StatusBadRequest {
		t.Fatalf("bad target accepted: code=%d", rec.Code)
	}
	if rec := post("/api/secret/bind", `{"name":"wifi_psk","target":"x.conf","ssid":"Home","domain":"a.example","eap_domain":"b.example"}`); rec.Code != http.StatusBadRequest {
		t.Fatalf("conflicting domains accepted: code=%d", rec.Code)
	}
	rec := post("/api/secret/bind", `{"name":"wifi_psk","target":"/etc/wpa_supplicant.conf","ssid":"Home","eap_domain":"radius.example"}`)
	if rec.Code != http.StatusOK || !strings.Contains(rec.Body.String(), `"target":"wpa_supplicant.conf"`) ||
		!strings.Contains(rec.Body.String(), `"domain":"radius.example"`) {
		t.Fatalf("bind: code=%d body=%s", rec.Code, rec.Body.String())
	}

	snap := httptest.NewRecorder()
	h.ServeHTTP(snap, newReq(http.MethodGet, "/api/tasks", nil))
	var got struct {
		Bindings []dlp.Binding `json:"secret_bindings"`
	}
	if err := json.Unmarshal(snap.Body.Bytes(), &got); err != nil || len(got.Bindings) != 1 || got.Bindings[0].SSID != "Home" {
		t.Fatalf("snapshot bindings: err=%v body=%s", err, snap.Body.String())
	}
	if strings.Contains(snap.Body.String(), "TopSecretWifi42") {
		t.Fatalf("secret value in snapshot")
	}
	if !strings.Contains(snap.Body.String(), `"internal_secret_names":["openai_api_key"]`) {
		t.Fatalf("internal_secret_names missing: %s", snap.Body.String())
	}

	caps := httptest.NewRecorder()
	h.ServeHTTP(caps, newReq(http.MethodGet, "/api/capabilities", nil))
	if !strings.Contains(caps.Body.String(), `"vault_bind"`) {
		t.Fatalf("vault_bind not advertised: %s", caps.Body.String())
	}

	if rec := post("/api/secret/unbind", `{"target":"x"}`); rec.Code != http.StatusBadRequest {
		t.Fatalf("unbind without name: code=%d", rec.Code)
	}
	if rec := post("/api/secret/unbind", `{"name":"wifi_psk"}`); rec.Code != http.StatusOK || !strings.Contains(rec.Body.String(), `"removed":1`) {
		t.Fatalf("unbind: code=%d body=%s", rec.Code, rec.Body.String())
	}
	if len(fp.SecretBindings()) != 0 {
		t.Fatalf("binding not removed")
	}
	get := httptest.NewRecorder()
	h.ServeHTTP(get, newReq(http.MethodGet, "/api/secret/bind", nil))
	if get.Code != http.StatusMethodNotAllowed {
		t.Fatalf("GET bind: code=%d", get.Code)
	}
}

func TestFetchLogAndPolicyAPI(t *testing.T) {
	scrubber := dlp.NewScrubber()
	_ = scrubber.SetSecret("wifi_psk", "TopSecretWifi42")
	h := NewServer(newFakeProvider(), scrubber, nil).Handler()
	get := func(path string) *httptest.ResponseRecorder {
		rec := httptest.NewRecorder()
		h.ServeHTTP(rec, newReq(http.MethodGet, path, nil))
		return rec
	}
	rec := get("/api/fetch-log")
	var log []FetchLogEntry
	if rec.Code != http.StatusOK || json.Unmarshal(rec.Body.Bytes(), &log) != nil || len(log) != 1 || log[0].Task != "t-1" {
		t.Fatalf("fetch-log: code=%d body=%s", rec.Code, rec.Body.String())
	}
	if strings.Contains(rec.Body.String(), "TopSecretWifi42") {
		t.Fatalf("secret in fetch-log URL")
	}
	rec = get("/api/fetch-policy")
	var pol FetchPolicyView
	if rec.Code != http.StatusOK || json.Unmarshal(rec.Body.Bytes(), &pol) != nil || pol.Mode != "sources" || pol.SourceHosts[0] != "deb.debian.org" {
		t.Fatalf("fetch-policy: code=%d body=%s", rec.Code, rec.Body.String())
	}
	if c := get("/api/capabilities").Body.String(); !strings.Contains(c, `"fetch_log"`) || !strings.Contains(c, `"fetch_policy"`) {
		t.Fatalf("features missing: %s", c)
	}
	post := httptest.NewRecorder()
	h.ServeHTTP(post, newReq(http.MethodPost, "/api/fetch-policy", strings.NewReader("{}")))
	if post.Code != http.StatusMethodNotAllowed {
		t.Fatalf("POST fetch-policy: %d", post.Code)
	}
}

func TestCrossOriginWritesRefused(t *testing.T) {
	h := NewServer(newFakeProvider(), dlp.NewScrubber(), nil).Handler()
	for _, tc := range []struct {
		method, origin string
		want           int
	}{
		{http.MethodPost, "", http.StatusOK},                             // CLI, scripts
		{http.MethodPost, "http://127.0.0.1:8420", http.StatusOK},        // the dashboard itself
		{http.MethodPost, "http://127.0.0.1:8080", http.StatusForbidden}, // another local program
		{http.MethodPost, "http://localhost:8420", http.StatusForbidden}, // different host spelling = different origin
		{http.MethodPost, "null", http.StatusForbidden},
		{http.MethodPost, "https://evil.example", http.StatusForbidden},
		{http.MethodGet, "http://127.0.0.1:8080", http.StatusOK},
	} {
		rec := httptest.NewRecorder()
		var body io.Reader
		path := "/api/tasks"
		if tc.method == http.MethodPost {
			path, body = "/api/pref", strings.NewReader(`{"key":"ui_theme","value":"dark"}`)
		}
		req := newReq(tc.method, path, body)
		if tc.origin != "" {
			req.Header.Set("Origin", tc.origin)
		}
		h.ServeHTTP(rec, req)
		if rec.Code != tc.want {
			t.Errorf("%s origin=%q: code=%d want %d (%s)", tc.method, tc.origin, rec.Code, tc.want, rec.Body.String())
		}
	}
}

func TestHelpersAPI(t *testing.T) {
	h := NewServer(newFakeProvider(), nil, nil).Handler()
	rec := httptest.NewRecorder()
	h.ServeHTTP(rec, newReq(http.MethodGet, "/api/helpers", nil))
	var c helpers.Catalog
	if rec.Code != http.StatusOK || json.Unmarshal(rec.Body.Bytes(), &c) != nil || len(c.Helpers) == 0 || len(c.Approval.Always) == 0 {
		t.Fatalf("helpers: code=%d body=%s", rec.Code, rec.Body.String())
	}
	if !strings.Contains(rec.Body.String(), `"auto":[]`) {
		t.Fatalf("empty lists must be arrays: %s", rec.Body.String())
	}
	rec = httptest.NewRecorder()
	h.ServeHTTP(rec, newReq(http.MethodPost, "/api/helpers", strings.NewReader("{}")))
	if rec.Code != http.StatusMethodNotAllowed {
		t.Fatalf("POST helpers: %d", rec.Code)
	}
}
