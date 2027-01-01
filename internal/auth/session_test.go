package auth

import (
	"context"
	"net/http"
	"net/http/httptest"
	"os"
	"testing"
	"time"
)

func TestSessionFile(t *testing.T) {
	path := SessionsPath(t.TempDir() + "/secrets.vault")
	now := time.Now()
	for i, p := range []string{"OpenAI", "corp"} {
		s := NewSession(DeviceConfig{TokenURL: "https://example.com/token", ClientID: "c"}, TokenResponse{ExpiresIn: 60}, now.Add(time.Duration(i)*time.Second))
		if err := SaveSession(path, p, s); err != nil {
			t.Fatal(err)
		}
	}
	all, err := LoadSessions(path)
	if err != nil || len(all) != 2 || all["openai"].ClientID != "c" || LatestLogin(all) != "corp" {
		t.Errorf("%+v %v", all, err)
	}
	if fi, err := os.Stat(path); err != nil || fi.Mode().Perm() != 0o600 {
		t.Errorf("mode: %v %v", fi, err)
	}
	if !all["corp"].Renewed(TokenResponse{}, now).ExpiresAt.IsZero() {
		t.Error("an unknown lifetime must not keep the old end")
	}
}

func TestValidateTokenURL(t *testing.T) {
	for u, ok := range map[string]bool{
		"https://example.com/token": true, "http://127.0.0.1:9/token": true, "http://[::1]:9/t": true, "http://localhost/t": true,
		"http://example.com/token": false, "http://127.0.0.1.example.com/t": false, "https://u:p@example.com/t": false,
		"ftp://localhost/t": false, "": false, "https:///t": false,
	} {
		if err := ValidateTokenURL(u); (err == nil) != ok {
			t.Errorf("%q: %v", u, err)
		}
	}
}

func TestRefreshFollowsNoRedirect(t *testing.T) {
	reached := false
	other := httptest.NewServer(http.HandlerFunc(func(http.ResponseWriter, *http.Request) { reached = true }))
	defer other.Close()
	srv := httptest.NewServer(http.RedirectHandler(other.URL, http.StatusTemporaryRedirect))
	defer srv.Close()
	if _, err := RefreshAccessToken(context.Background(), DeviceConfig{TokenURL: srv.URL, ClientID: "c"}, "example-refresh"); err == nil || reached {
		t.Errorf("err=%v reached=%v", err, reached)
	}
}
