package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"reflect"
	"strings"
	"sync"
	"testing"
	"time"

	"ula/internal/auth"
	"ula/internal/brain"
	"ula/internal/dlp"
	"ula/internal/webui"
)

// fakeProvider has a token endpoint, which accepts each refresh token once, and
// a model that accepts only the newest access token.
type fakeProvider struct {
	*httptest.Server
	mu       sync.Mutex
	n        int // renewals
	calls    int // model requests
	down     bool
	refuse   bool // the model accepts no token at all
	lifetime int
}

func accessToken(n int) string  { return fmt.Sprintf("example-access-token-%d", n) }
func refreshToken(n int) string { return fmt.Sprintf("example-refresh-token-%d", n) }

func newFakeProvider(t *testing.T) *fakeProvider {
	f := &fakeProvider{lifetime: 3600}
	f.Server = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		f.mu.Lock()
		defer f.mu.Unlock()
		if r.URL.Path != "/token" {
			f.calls++
			if f.refuse || r.Header.Get("Authorization") != "Bearer "+accessToken(f.n) {
				w.WriteHeader(http.StatusUnauthorized)
				return
			}
			content := `{"thought":"t","tool":"finish","args":[],"done":true}`
			_ = json.NewEncoder(w).Encode(map[string]any{"choices": []any{map[string]any{"message": map[string]string{"content": content}}}})
			return
		}
		switch {
		case f.down:
			http.Error(w, `{"error":"server_error"}`, http.StatusServiceUnavailable)
		case r.FormValue("grant_type") != "refresh_token" || r.FormValue("client_id") != "client-1" || r.FormValue("refresh_token") != refreshToken(f.n):
			http.Error(w, `{"error":"invalid_grant"}`, http.StatusBadRequest)
		default:
			f.n++
			_ = json.NewEncoder(w).Encode(auth.TokenResponse{AccessToken: accessToken(f.n), RefreshToken: refreshToken(f.n), ExpiresIn: f.lifetime})
		}
	}))
	t.Cleanup(f.Close)
	return f
}

// login stores a first login that ends after left.
func (f *fakeProvider) login(t *testing.T, o *oauthTokens, provider string, left time.Duration) {
	t.Helper()
	now := time.Now()
	err := o.store(provider, auth.TokenResponse{AccessToken: accessToken(0), RefreshToken: refreshToken(0)},
		auth.Session{TokenURL: f.URL + "/token", ClientID: "client-1", ExpiresAt: now.Add(left), LoginAt: now})
	if err != nil {
		t.Fatal(err)
	}
}

func newLogins(t *testing.T) *oauthTokens {
	return &oauthTokens{scrubber: dlp.NewScrubber(), vaultPath: t.TempDir() + "/secrets.vault"}
}

func TestLoginIsRenewedBeforeItEnds(t *testing.T) {
	f, o := newFakeProvider(t), newLogins(t)
	f.login(t, o, "openai", time.Hour)
	if tok, err := o.token(context.Background(), "openai", ""); err != nil || tok != accessToken(0) || f.n != 0 {
		t.Fatalf("a fresh login: %q %v, %d renewals", tok, err, f.n)
	}

	f.login(t, o, "openai", time.Minute)
	cancelled, cancel := context.WithCancel(context.Background())
	cancel() // a cancelled task must not lose the new refresh token
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			if tok, err := o.token(cancelled, "openai", ""); err != nil || tok != accessToken(1) {
				t.Errorf("got %q, %v", tok, err)
			}
		}()
	}
	wg.Wait()
	if f.n != 1 {
		t.Errorf("%d renewals, want 1", f.n)
	}
	raw, _ := os.ReadFile(o.vaultPath)
	if !strings.Contains(string(raw), accessToken(1)) || !strings.Contains(string(raw), refreshToken(1)) || strings.Contains(string(raw), refreshToken(0)) {
		t.Error("the vault does not hold the new tokens")
	}
	s, err := auth.LoadSessions(auth.SessionsPath(o.vaultPath))
	if err != nil || time.Until(s["openai"].ExpiresAt) < 50*time.Minute {
		t.Errorf("session: %+v %v", s, err)
	}
}

func TestLoginRenewalFailures(t *testing.T) {
	ctx := context.Background()
	f, o := newFakeProvider(t), newLogins(t)
	if _, err := o.token(ctx, "openai", ""); err == nil || !strings.Contains(err.Error(), "ula auth login openai") {
		t.Errorf("without a login: %v", err)
	}
	f.login(t, o, "openai", time.Minute)
	f.down = true
	if tok, err := o.token(ctx, "openai", ""); err != nil || tok != accessToken(0) {
		t.Errorf("provider down, token still valid: %q %v", tok, err)
	}
	if _, err := o.token(ctx, "openai", accessToken(0)); err == nil || errors.Is(err, auth.ErrLoginExpired) {
		t.Errorf("provider down, token refused: %v", err)
	}
	f.down, f.n = false, 5 // the provider no longer knows the refresh token
	_, err := o.token(ctx, "openai", accessToken(0))
	if !errors.Is(err, auth.ErrLoginExpired) || !strings.Contains(err.Error(), "ula auth login openai") || strings.Contains(err.Error(), refreshToken(0)) {
		t.Errorf("expired: %v", err)
	}

	bad := auth.Session{TokenURL: "http://example.com/token"}
	if err := o.store("other", auth.TokenResponse{AccessToken: "example-access"}, bad); err == nil || hasVaultSecret(o.scrubber, "other_oauth_access_token") {
		t.Errorf("a token URL without TLS was accepted: %v", err)
	}
}

func TestOAuthBackendUsesTheLogin(t *testing.T) {
	f, dir := newFakeProvider(t), t.TempDir()
	d, err := newDaemon(DaemonConfig{RunDir: dir + "/run", StateDir: dir + "/state", LogDir: dir + "/log",
		LibexecDir: dir + "/libexec", EtcRoot: dir + "/etc", Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	decide := func() error {
		_, err := d.brain.Decide(context.Background(), brain.Request{})
		return err
	}
	use := func(provider string) {
		t.Helper()
		if err := d.ConfigureBrain(webui.BrainConfig{Backend: "oauth_device", Provider: provider, BaseURL: f.URL + "/v1", Model: "m1"}); err != nil {
			t.Fatal(err)
		}
	}

	// The session says an hour, but the provider has already ended the token.
	f.login(t, d.logins, "openai", time.Hour)
	f.n = 0
	use("openai")
	if st := d.BrainStatus(); st.Backend != "oauth_device" || st.Provider != "openai" || !st.HasAPIKey {
		t.Errorf("status: %+v", st)
	}
	if err := decide(); err != nil || f.calls != 1 {
		t.Errorf("first request: %v, %d calls", err, f.calls)
	}
	if err := d.scrubber.SetSecret("openai_oauth_access_token", "example-ended-token"); err != nil {
		t.Fatal(err)
	}
	f.calls = 0
	if err := decide(); err != nil || f.calls != 2 || f.n != 1 {
		t.Errorf("after a refusal: %v, %d calls, %d renewals", err, f.calls, f.n)
	}

	// The token of a login must not go to the server of another backend.
	d.cfg.LLMURL = f.URL + "/other"
	if err := d.SetPref("backend", "demo"); err != nil {
		t.Fatal(err)
	}
	if err := d.SetPref("backend", "oauth_device"); err != nil {
		t.Fatal(err)
	}
	if st := d.BrainStatus(); st.Provider != "openai" || st.BaseURL != "https://api.openai.com/v1" || d.Prefs()["backend"] != "oauth_device" {
		t.Errorf("pref set backend oauth_device: %+v", st)
	}
	// The API key of the same provider is another backend.
	if err := d.SetPref("backend", "openai"); err != nil || d.BrainStatus().Backend != "http_api" {
		t.Errorf("pref set backend openai: %v %+v", err, d.BrainStatus())
	}

	// A provider without a built-in address uses --llm-url; the newest login wins.
	f.login(t, d.logins, "corp", time.Hour)
	if err := d.SetPref("backend", "oauth_device"); err != nil {
		t.Fatal(err)
	}
	if st := d.BrainStatus(); st.Provider != "corp" || st.BaseURL != d.cfg.LLMURL {
		t.Errorf("newest login: %+v", st)
	}
	d.scrubber.RemoveSecret("corp_oauth_access_token")
	d.scrubber.RemoveSecret("corp_oauth_refresh_token")
	if got := d.logins.choose(webui.BrainConfig{Backend: "oauth_device"}).Provider; got != "openai" {
		t.Errorf("after the newest login was removed: %q", got)
	}
}

// A model that refuses every token gets one renewed token, not endless ones.
func TestRefusedLoginIsTriedOnce(t *testing.T) {
	f, o := newFakeProvider(t), newLogins(t)
	f.login(t, o, "corp", time.Hour)
	f.refuse = true
	b, err := brain.NewHTTPBrain(brain.HTTPConfig{BaseURL: f.URL + "/v1", Model: "m1", Token: o.source("corp"), Scrubber: o.scrubber})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := b.Decide(context.Background(), brain.Request{}); err == nil || f.calls != 2 || f.n != 1 {
		t.Errorf("%v, %d calls, %d renewals", err, f.calls, f.n)
	}
}

func TestNormalizeKeepsTheLogin(t *testing.T) {
	once, secret := normalizeBrainConfig(webui.BrainConfig{Backend: "oauth_device", Provider: "gemini"})
	twice, _ := normalizeBrainConfig(once)
	if once.Backend != "oauth_device" || once.Provider != "gemini" || secret != "gemini_oauth_access_token" || !reflect.DeepEqual(once, twice) {
		t.Errorf("%+v, %+v, %s", once, twice, secret)
	}
}
