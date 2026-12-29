package brain

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"errors"
	"net/http"
	"net/http/httptest"
	"reflect"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	ulactx "ula/internal/context"
	"ula/internal/dlp"
	"ula/internal/timehint"
)

func TestStrictLocalLLMRejectsPublicEndpoint(t *testing.T) {
	_, err := NewHTTPBrain(HTTPConfig{
		Name:           "blocked_public",
		BaseURL:        "https://8.8.8.8/v1/chat/completions",
		StrictLocalLLM: true,
	})
	if err == nil {
		t.Fatalf("expected strict_local_llm to reject public IP endpoint")
	}

	if _, err := NewHTTPBrain(HTTPConfig{
		Name:           "allowed_loopback",
		BaseURL:        "http://127.0.0.1:8080",
		StrictLocalLLM: true,
	}); err != nil {
		t.Fatalf("expected loopback endpoint to be allowed: %v", err)
	}
}

func TestHTTPBrainQuota429RetryAndFailover(t *testing.T) {
	var calls int32
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		n := atomic.AddInt32(&calls, 1)
		if n == 1 {
			w.Header().Set("Retry-After", "1")
			w.WriteHeader(http.StatusTooManyRequests)
			_, _ = w.Write([]byte(`{"error":"rate limit"}`))
			return
		}
		_ = json.NewEncoder(w).Encode(map[string]any{
			"choices": []map[string]any{
				{"message": map[string]string{"content": "```json\n{\"thought\":\"ok\",\"tool\":\"ula-hw-probe\",\"args\":[\"--kv\"]}\n```"}},
			},
		})
	}))
	defer srv.Close()

	hb, err := NewHTTPBrain(HTTPConfig{
		Name:     "mock_openai",
		BaseURL:  srv.URL,
		Model:    "qwen-test",
		Scrubber: dlp.NewScrubber(),
	})
	if err != nil {
		t.Fatal(err)
	}

	slept := false
	fb := NewFailoverBrain(5*time.Second, hb)
	fb.SleepFunc = func(_ context.Context, d time.Duration) error {
		slept = d == 1*time.Second
		return nil
	}

	dec, err := fb.Decide(context.Background(), Request{
		TaskID: "t1",
		Goal:   "check hardware",
		Step:   1,
		Prompt: ulactx.AssemblePrompt(ulactx.PromptRequest{Goal: "check hardware", Step: 1}),
	})
	if err != nil {
		t.Fatalf("expected 429 retry to succeed, got %v", err)
	}
	if !slept {
		t.Fatalf("expected failover controller to sleep for Retry-After=1s")
	}
	if dec.Tool != "ula-hw-probe" || len(dec.Args) != 1 || dec.Args[0] != "--kv" {
		t.Fatalf("unexpected decision: %+v", dec)
	}

	// Test immediate failover from failing HTTP backend to DemoBrain.
	always429 := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusTooManyRequests)
	}))
	defer always429.Close()
	hb2, _ := NewHTTPBrain(HTTPConfig{Name: "primary_429", BaseURL: always429.URL})
	fb2 := NewFailoverBrain(2*time.Second, hb2, NewDemoBrain())
	dec2, err := fb2.Decide(context.Background(), Request{
		TaskID: "t2",
		Goal:   "gui click widget",
		Step:   1,
	})
	if err != nil {
		t.Fatalf("expected failover to DemoBrain to succeed, got %v", err)
	}
	if fb2.LastBackend != "demo" || dec2.Tool != "ula-see" {
		t.Fatalf("expected demo backend fallback selecting ula-see, got backend=%s dec=%+v", fb2.LastBackend, dec2)
	}

	// Verify single-backend FailoverBrain retries multiple 429s before succeeding (zero DemoBrain hijack).
	var multiCalls int32
	multi429 := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		n := atomic.AddInt32(&multiCalls, 1)
		if n <= 2 {
			w.Header().Set("Retry-After", "1")
			w.WriteHeader(http.StatusTooManyRequests)
			return
		}
		_ = json.NewEncoder(w).Encode(map[string]any{
			"choices": []map[string]any{
				{"message": map[string]string{"content": `{"thought":"found","tool":"ula-fs","args":["find","/tmp","--name","*.png"]}`}},
			},
		})
	}))
	defer multi429.Close()
	hb3, _ := NewHTTPBrain(HTTPConfig{Name: "gemini_mock", BaseURL: multi429.URL})
	fb3 := NewFailoverBrain(5*time.Second, hb3)
	sleeps := 0
	fb3.SleepFunc = func(_ context.Context, d time.Duration) error {
		sleeps++
		return nil
	}
	dec3, err := fb3.Decide(context.Background(), Request{TaskID: "t3", Goal: "find pngs", Step: 1})
	if err != nil {
		t.Fatalf("expected multi-429 retry to succeed, got %v", err)
	}
	if sleeps != 2 || dec3.Tool != "ula-fs" {
		t.Fatalf("expected 2 sleeps and ula-fs decision, got sleeps=%d dec=%+v", sleeps, dec3)
	}
}

func TestCLIBridgeAndExpandedDemoWorkflows(t *testing.T) {
	if _, err := NewCLIBridgeBrain(CLIBridgeConfig{Binary: "/bin/bash"}); err == nil {
		t.Fatalf("expected cli_bridge to reject shell interpreters")
	}

	cb, err := NewCLIBridgeBrain(CLIBridgeConfig{
		Binary: "python3",
		Args:   []string{"-c", "import json,sys; s=sys.stdin.read(); assert 'SECRET99' not in s; print(json.dumps({'thought':'ok','tool':'ula-net-diag','args':['ifaces']}))"},
		Scrubber: func() *dlp.Scrubber {
			sc := dlp.NewScrubber()
			_ = sc.SetSecret("tok", "SECRET99")
			return sc
		}(),
	})
	if err != nil {
		t.Fatalf("NewCLIBridgeBrain failed: %v", err)
	}

	dec, err := cb.Decide(context.Background(), Request{
		TaskID: "cli-1",
		Goal:   "check interfaces SECRET99",
		Step:   1,
		Prompt: ulactx.AssemblePrompt(ulactx.PromptRequest{Goal: "check interfaces SECRET99", Step: 1}),
	})
	if err != nil {
		t.Fatalf("CLIBridgeBrain Decide failed: %v", err)
	}
	if dec.Tool != "ula-net-diag" || len(dec.Args) != 1 || dec.Args[0] != "ifaces" {
		t.Fatalf("unexpected CLIBridge decision: %+v", dec)
	}

	demo := NewDemoBrain()
	d8, _ := demo.Decide(context.Background(), Request{Goal: "Full Workstation Rescue", Step: 8})
	if d8.Tool != "ula-gui" || !d8.GUIMode {
		t.Fatalf("expected step 8 of workstation rescue to click #1 via ula-gui, got %+v", d8)
	}
	d9, _ := demo.Decide(context.Background(), Request{Goal: "Full Workstation Rescue", Step: 9})
	if !d9.Done {
		t.Fatalf("expected step 9 of workstation rescue to complete")
	}
	dn, _ := demo.Decide(context.Background(), Request{Goal: "Network & Socket Audit", Step: 2})
	if dn.Tool != "ula-net-diag" || dn.Args[0] != "sockets" {
		t.Fatalf("expected step 2 of network audit to run ula-net-diag sockets, got %+v", dn)
	}

	// Verify compact {"t":"...","cmd":[...],"done":false} JSON alias parsing
	dCompact, err := ParseDecision(`{"t":"check pci","cmd":["ula-pci-diag","--all"],"done":false}`)
	if err != nil {
		t.Fatalf("ParseDecision compact failed: %v", err)
	}
	if dCompact.Thought != "check pci" || dCompact.Tool != "ula-pci-diag" || len(dCompact.Args) != 1 || dCompact.Args[0] != "--all" {
		t.Fatalf("unexpected compact ParseDecision result: %+v", dCompact)
	}
	dCompactDone, err := ParseDecision(`{"t":"finished cleanly","done":true}`)
	if err != nil || !dCompactDone.Done || dCompactDone.Summary != "finished cleanly" {
		t.Fatalf("unexpected compact done ParseDecision result: %+v err=%v", dCompactDone, err)
	}
}

func TestDemoSummaryReportsFailedLastStep(t *testing.T) {
	demo := &DemoBrain{}
	ok, _ := demo.Decide(context.Background(), Request{Goal: "install local package /tmp/ula-work/x.deb", Step: 3, LastTool: "ula-pkg-local", LastExit: 0})
	bad, _ := demo.Decide(context.Background(), Request{Goal: "install local package /tmp/ula-work/x.deb", Step: 3, LastTool: "ula-pkg-local", LastExit: 1})
	if !ok.Done || !strings.Contains(ok.Summary, "installed") {
		t.Fatalf("success path changed: %+v", ok)
	}
	if !bad.Done || strings.Contains(bad.Summary, "installed") || !strings.Contains(bad.Summary, "ula-pkg-local") || !strings.Contains(bad.Summary, "exit code 1") {
		t.Fatalf("failed last step must not read as success: %+v", bad)
	}
}

func TestResolveChatCompletionsURLAndProviderDefaults(t *testing.T) {
	cases := []struct {
		in   string
		want string
	}{
		{"https://generativelanguage.googleapis.com/v1beta/openai", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"},
		{"https://generativelanguage.googleapis.com/v1beta/openai/", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"},
		{"https://openrouter.ai/api/v1", "https://openrouter.ai/api/v1/chat/completions"},
		{"https://openrouter.ai/api/v1/chat/completions", "https://openrouter.ai/api/v1/chat/completions"},
		{"https://api.openai.com/v1", "https://api.openai.com/v1/chat/completions"},
		{"https://api.openai.com", "https://api.openai.com/v1/chat/completions"},
		{"http://127.0.0.1:11434", "http://127.0.0.1:11434/v1/chat/completions"},
		{"http://127.0.0.1:11434/v1", "http://127.0.0.1:11434/v1/chat/completions"},
	}
	for _, tc := range cases {
		if got := ResolveChatCompletionsURL(tc.in); got != tc.want {
			t.Fatalf("ResolveChatCompletionsURL(%q) = %q, want %q", tc.in, got, tc.want)
		}
	}

	gURL, gModel, gSec, gStrict := ProviderDefaults("gemini")
	if gURL != "https://generativelanguage.googleapis.com/v1beta/openai" || gModel != "gemini-2.5-flash" || gSec != "gemini_api_key" || gStrict {
		t.Fatalf("unexpected gemini defaults: url=%s model=%s sec=%s strict=%v", gURL, gModel, gSec, gStrict)
	}
	oURL, oModel, oSec, oStrict := ProviderDefaults("openai")
	if oURL != "https://api.openai.com/v1" || oModel != "gpt-4o-mini" || oSec != "openai_api_key" || oStrict {
		t.Fatalf("unexpected openai defaults: url=%s model=%s sec=%s strict=%v", oURL, oModel, oSec, oStrict)
	}
	orURL, orModel, orSec, orStrict := ProviderDefaults("openrouter")
	if orURL != "https://openrouter.ai/api/v1" || orModel == "" || orSec != "openrouter_api_key" || orStrict {
		t.Fatalf("unexpected openrouter defaults: url=%s model=%s sec=%s strict=%v", orURL, orModel, orSec, orStrict)
	}
	lURL, lModel, lSec, lStrict := ProviderDefaults("local_lan")
	if lURL != "http://127.0.0.1:11434/v1" || lModel == "" || lSec != "llm_api_key" || !lStrict {
		t.Fatalf("unexpected local_lan defaults: url=%s model=%s sec=%s strict=%v", lURL, lModel, lSec, lStrict)
	}
}

func TestProviderModelBucketsAndSubscriptionCLIPresets(t *testing.T) {
	buckets := ProviderModelBuckets("gemini", "gemini-2.5-pro")
	want := []string{
		"gemini-2.5-pro",
		"gemini-2.5-flash",
		"gemini-2.5-flash-lite",
		"gemini-2.0-flash",
		"gemini-2.0-flash-lite",
	}
	if !reflect.DeepEqual(buckets, want) {
		t.Fatalf("ProviderModelBuckets(gemini, gemini-2.5-pro) = %v, want %v", buckets, want)
	}
	if single := ProviderModelBuckets("openai", ""); !reflect.DeepEqual(single, []string{"gpt-4o-mini"}) {
		t.Fatalf("ProviderModelBuckets(openai, empty) = %v, want [gpt-4o-mini]", single)
	}

	// Simulate bucket 1 hitting HTTP 429 daily quota and rotating cleanly to bucket 2.
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		var body struct {
			Model string `json:"model"`
		}
		_ = json.NewDecoder(r.Body).Decode(&body)
		if body.Model == "gemini-2.5-pro" {
			w.WriteHeader(http.StatusTooManyRequests)
			_, _ = w.Write([]byte(`{"error":"quota exceeded for pro"}`))
			return
		}
		_ = json.NewEncoder(w).Encode(map[string]any{
			"choices": []map[string]any{
				{"message": map[string]string{"content": `{"thought":"ok via flash","tool":"ula-fs","args":["map","--kv"]}`}},
			},
		})
	}))
	defer srv.Close()

	var chain []Backend
	for _, m := range ProviderModelBuckets("gemini", "gemini-2.5-pro")[:2] {
		hb, err := NewHTTPBrain(HTTPConfig{
			Name:    "http_api:gemini:" + m,
			BaseURL: srv.URL,
			Model:   m,
		})
		if err != nil {
			t.Fatal(err)
		}
		chain = append(chain, hb)
	}
	fb := NewFailoverBrain(1*time.Second, chain...)
	dec, err := fb.Decide(context.Background(), Request{TaskID: "b1", Goal: "map fs", Step: 1})
	if err != nil {
		t.Fatalf("expected bucket failover to succeed, got %v", err)
	}
	if fb.LastBackend != "http_api:gemini:gemini-2.5-flash" || dec.Tool != "ula-fs" {
		t.Fatalf("unexpected bucket failover result: backend=%s dec=%+v", fb.LastBackend, dec)
	}

	// Verify NormalizeCLIBridgeArgs for official subscription CLIs.
	if got := NormalizeCLIBridgeArgs("agy", nil); !reflect.DeepEqual(got, []string{"--sandbox", "-p", "{{PROMPT}}"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(agy, nil) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("/usr/bin/agy", []string{"--model", "gemini-2.5-pro", "-p", ""}); !reflect.DeepEqual(got, []string{"--sandbox", "--model", "gemini-2.5-pro", "-p", "{{PROMPT}}"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(agy, -m -p) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("gemini", nil); !reflect.DeepEqual(got, []string{"-p", ""}) {
		t.Fatalf("NormalizeCLIBridgeArgs(gemini, nil) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("/usr/local/bin/gemini", []string{"-m", "gemini-2.5-pro"}); !reflect.DeepEqual(got, []string{"-p", "", "-m", "gemini-2.5-pro"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(gemini, -m) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("claude", nil); !reflect.DeepEqual(got, []string{"-p", "--tools", "", "--output-format", "json"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(claude, nil) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("codex", nil); !reflect.DeepEqual(got, []string{"exec", "-"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(codex, nil) = %v", got)
	}
	if got := NormalizeCLIBridgeArgs("ollama", nil); !reflect.DeepEqual(got, []string{"run", "qwen2.5-coder:7b"}) {
		t.Fatalf("NormalizeCLIBridgeArgs(ollama, nil) = %v", got)
	}

	// Verify CLI JSON wrapper envelopes parse cleanly.
	if dWrap, err := ParseDecision(`{"response":"{\"thought\":\"wrapped\",\"tool\":\"ula-hw-probe\",\"args\":[\"--kv\"]}"}`); err != nil || dWrap.Tool != "ula-hw-probe" {
		t.Fatalf("ParseDecision gemini wrapper failed: %+v err=%v", dWrap, err)
	}
	if dClaude, err := ParseDecision(`{"type":"result","result":"{\"t\":\"claude wrapped\",\"done\":true}"}`); err != nil || !dClaude.Done || dClaude.Summary != "claude wrapped" {
		t.Fatalf("ParseDecision claude wrapper failed: %+v err=%v", dClaude, err)
	}

	// Verify CLIBridgeBrain strips GEMINI_API_KEY / GOOGLE_API_KEY so Google AI Pro OAuth is used,
	// and classifies quota/ResourceExhausted CLI errors as *ErrQuotaExceeded.
	t.Setenv("GEMINI_API_KEY", "AIzaShouldBeStripped")
	t.Setenv("GOOGLE_API_KEY", "AIzaGoogleShouldBeStripped")
	cbEnv, err := NewCLIBridgeBrain(CLIBridgeConfig{
		Binary: "python3",
		Args:   []string{"-c", "import os,json; assert 'GEMINI_API_KEY' not in os.environ and 'GOOGLE_API_KEY' not in os.environ; print(json.dumps({'response': json.dumps({'thought':'oauth ok','tool':'ula-fs','args':['ls','-R','.']})}))"},
	})
	if err != nil {
		t.Fatal(err)
	}
	decEnv, err := cbEnv.Decide(context.Background(), Request{TaskID: "cli-oauth", Goal: "list files", Step: 1})
	if err != nil || decEnv.Tool != "ula-fs" {
		t.Fatalf("expected OAuth env-stripped CLI call to succeed, got dec=%+v err=%v", decEnv, err)
	}

	cbQuota, err := NewCLIBridgeBrain(CLIBridgeConfig{
		Binary: "python3",
		Args:   []string{"-c", "import sys; sys.stderr.write('ResourceExhausted: Quota exceeded 429'); sys.exit(1)"},
	})
	if err != nil {
		t.Fatal(err)
	}
	_, qErr := cbQuota.Decide(context.Background(), Request{TaskID: "cli-quota", Goal: "list files", Step: 1})
	var quotaErr *ErrQuotaExceeded
	if !errors.As(qErr, &quotaErr) {
		t.Fatalf("expected *ErrQuotaExceeded on CLI quota output, got %v", qErr)
	}
	if !strings.Contains(quotaErr.Detail, "ResourceExhausted") {
		t.Fatalf("expected quota detail to capture stderr, got %q", quotaErr.Detail)
	}

	// Verify {{PROMPT}} arg injection, DLP scrubbing, and separate stdout/stderr parsing (for agy).
	scAgy := dlp.NewScrubber()
	_ = scAgy.SetSecret("agy_tok", "SECRET_AGY")
	cbAgy, err := NewCLIBridgeBrain(CLIBridgeConfig{
		Binary:   "python3",
		Args:     []string{"-c", "import sys,json; sys.stderr.write('I1121 server.go {noise}\\n'); assert 'SECRET_AGY' not in sys.argv[1]; print(json.dumps({'thought':'agy ok','tool':'ula-fs','args':['map','--kv']}))", "{{PROMPT}}"},
		Scrubber: scAgy,
	})
	if err != nil {
		t.Fatal(err)
	}
	decAgy, err := cbAgy.Decide(context.Background(), Request{
		TaskID: "cli-agy",
		Goal:   "map files SECRET_AGY",
		Step:   1,
		Prompt: ulactx.AssemblePrompt(ulactx.PromptRequest{Goal: "map files SECRET_AGY", Step: 1}),
	})
	if err != nil || decAgy.Tool != "ula-fs" {
		t.Fatalf("expected agy-style arg prompt & separated stderr to succeed, got dec=%+v err=%v", decAgy, err)
	}

	// Verify ParseDecision ignores {{ULA_SECRET:...}} placeholders in surrounding prose.
	dSecretProse, err := ParseDecision("Injecting {{ULA_SECRET:live_test_key}} into template:\n{\"thought\":\"patch config\",\"tool\":\"ula-etc-patch\",\"args\":[\"--target\",\"/etc/wpa_supplicant.conf\",\"--template\",\"/var/lib/ula/workspace/wpa.tmpl\"]}")
	if err != nil || dSecretProse.Tool != "ula-etc-patch" {
		t.Fatalf("expected ParseDecision with {{ULA_SECRET:...}} in prose to succeed, got dec=%+v err=%v", dSecretProse, err)
	}

	// Verify CLIBridgeBrain rejects non-JSON OAuth login prompts ("Authentication required...") instead of marking Done=true,
	// and FailoverBrain circuit-breaks unauthenticated CLI / 401 fallback backends while preserving *ErrQuotaExceeded.
	var cliAuthCalls int32
	cbUnauth, err := NewCLIBridgeBrain(CLIBridgeConfig{
		Name:   "cli_bridge:agy",
		Binary: "python3",
		Args:   []string{"-c", "import sys; print('Authentication required. Please visit the URL to log in: https://accounts.google.com/o/oauth2/auth?client_id=1071')"},
	})
	if err != nil {
		t.Fatal(err)
	}
	_, authErr := cbUnauth.Decide(context.Background(), Request{TaskID: "cli-unauth", Goal: "patch config", Step: 1})
	if authErr == nil || !isAuthFailureError(authErr) {
		t.Fatalf("expected unauthenticated CLI prompt to return auth failure error, got %v", authErr)
	}

	var geminiCalls int32
	geminiSrv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		n := atomic.AddInt32(&geminiCalls, 1)
		if n == 1 {
			_ = json.NewEncoder(w).Encode(map[string]any{
				"choices": []map[string]any{
					{"message": map[string]string{"content": `{"thought":"snapshot via gemini","tool":"ula-etc-snapshot","args":["list"]}`}},
				},
			})
			return
		}
		w.Header().Set("Retry-After", "5")
		w.WriteHeader(http.StatusTooManyRequests)
		_, _ = w.Write([]byte(`{"error":"gemini 429 quota exceeded"}`))
	}))
	defer geminiSrv.Close()

	openRouter401Srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusUnauthorized)
		_, _ = w.Write([]byte(`{"error":{"message":"User not found.","code":401}}`))
	}))
	defer openRouter401Srv.Close()

	hbGem, _ := NewHTTPBrain(HTTPConfig{Name: "http_api:gemini", BaseURL: geminiSrv.URL, Model: "gemini-2.5-flash"})
	hbOR401, _ := NewHTTPBrain(HTTPConfig{Name: "http_api:openrouter", BaseURL: openRouter401Srv.URL, Model: "free"})
	_ = cliAuthCalls
	fbChain := NewFailoverBrain(1*time.Second, cbUnauth, hbGem, hbOR401)

	// Step 1: cbUnauth fails with Authentication required -> circuit-broken; hbGem succeeds.
	dStep1, err := fbChain.Decide(context.Background(), Request{TaskID: "chain-1", Goal: "snapshot", Step: 1})
	if err != nil || dStep1.Tool != "ula-etc-snapshot" || fbChain.LastBackend != "http_api:gemini" {
		t.Fatalf("expected failover from unauth cli_bridge to gemini, got dec=%+v backend=%s err=%v", dStep1, fbChain.LastBackend, err)
	}
	if !fbChain.disabledAuth["cli_bridge:agy"] {
		t.Fatalf("expected cli_bridge:agy to be marked auth-disabled after OAuth login prompt")
	}

	// Step 2: cbUnauth is skipped; hbGem returns 429 (*ErrQuotaExceeded); hbOR401 returns 401 -> *ErrQuotaExceeded is preserved!
	_, errStep2 := fbChain.Decide(context.Background(), Request{TaskID: "chain-1", Goal: "snapshot", Step: 2})
	var qErrStep2 *ErrQuotaExceeded
	if !errors.As(errStep2, &qErrStep2) {
		t.Fatalf("expected *ErrQuotaExceeded to be preserved even when fallback returned 401, got %v", errStep2)
	}
	if !fbChain.disabledAuth["http_api:openrouter"] {
		t.Fatalf("expected http_api:openrouter to be marked auth-disabled after 401")
	}
}

// Only a verified HTTPS response gives a time hint, also when it is an error.
func TestDecideReportsServerTime(t *testing.T) {
	status := http.StatusOK
	h := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(status)
		_, _ = w.Write([]byte(`{"choices":[{"message":{"content":"{\"done\":true,\"summary\":\"ok\"}"}}]}`))
	})
	tlsSrv, plain := httptest.NewTLSServer(h), httptest.NewServer(h)
	defer tlsSrv.Close()
	defer plain.Close()
	insecure := &http.Client{Transport: &http.Transport{TLSClientConfig: &tls.Config{InsecureSkipVerify: true}}}
	for _, c := range []struct {
		name   string
		url    string
		client *http.Client
		status int
		want   int
	}{
		{"verified", tlsSrv.URL, tlsSrv.Client(), http.StatusOK, 1},
		{"verified, 429", tlsSrv.URL, tlsSrv.Client(), http.StatusTooManyRequests, 1},
		{"not verified", tlsSrv.URL, insecure, http.StatusOK, 0},
		{"plain http", plain.URL, plain.Client(), http.StatusOK, 0},
	} {
		status = c.status
		b, err := NewHTTPBrain(HTTPConfig{BaseURL: c.url, Client: c.client})
		if err != nil {
			t.Fatal(err)
		}
		var got []timehint.Hint
		_, err = b.Decide(context.Background(), Request{OnTime: func(h timehint.Hint) { got = append(got, h) }})
		if (err == nil) != (c.status == http.StatusOK) || len(got) != c.want {
			t.Errorf("%s: %d hints, err=%v", c.name, len(got), err)
		}
		if len(got) == 1 && (got[0].Source != "127.0.0.1" || time.Since(got[0].Time).Abs() > time.Minute) {
			t.Errorf("%s: hint %+v", c.name, got[0])
		}
		if _, err := b.Decide(context.Background(), Request{}); (err == nil) != (c.status == http.StatusOK) {
			t.Errorf("%s without OnTime: %v", c.name, err)
		}
	}
}
