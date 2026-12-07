package auth

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"sync/atomic"
	"testing"
	"time"
)

func TestLoadOrCreateOperatorTokenAndVerify(t *testing.T) {
	dir := t.TempDir()
	tokPath := filepath.Join(dir, "webui.token")

	tok1, err := LoadOrCreateOperatorToken(tokPath)
	if err != nil {
		t.Fatalf("LoadOrCreateOperatorToken create failed: %v", err)
	}
	if len(tok1) < 32 {
		t.Fatalf("expected >=32 char token, got %q", tok1)
	}
	info, err := os.Stat(tokPath)
	if err != nil {
		t.Fatalf("stat failed: %v", err)
	}
	if info.Mode().Perm() != 0o640 {
		t.Fatalf("expected mode 0640, got %o", info.Mode().Perm())
	}

	tok2, err := LoadOrCreateOperatorToken(tokPath)
	if err != nil {
		t.Fatalf("LoadOrCreateOperatorToken reload failed: %v", err)
	}
	if tok1 != tok2 {
		t.Fatalf("expected persisted token %q, got %q", tok1, tok2)
	}

	if !VerifyToken(tok1, tok2) {
		t.Fatalf("expected VerifyToken to accept matching token")
	}
	if VerifyToken(tok1, "wrong-token") {
		t.Fatalf("expected VerifyToken to reject mismatched token")
	}
	if VerifyToken("", "") || VerifyToken(tok1, "") {
		t.Fatalf("expected VerifyToken to reject empty tokens")
	}
}

func TestOAuthDeviceCodeFlowAndRefresh(t *testing.T) {
	var pollCount int32
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_ = r.ParseForm()
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case "/device/code":
			if r.Form.Get("client_id") != "ula-test-client" {
				http.Error(w, "bad client", http.StatusBadRequest)
				return
			}
			_ = json.NewEncoder(w).Encode(DeviceCodeResponse{
				DeviceCode:      "dev-code-123",
				UserCode:        "ABCD-EFGH",
				VerificationURI: "https://example.invalid/device",
				ExpiresIn:       30,
				Interval:        1,
			})
		case "/token":
			grant := r.Form.Get("grant_type")
			if grant == "refresh_token" {
				if r.Form.Get("refresh_token") != "rtok-initial" {
					http.Error(w, "bad refresh token", http.StatusBadRequest)
					return
				}
				_ = json.NewEncoder(w).Encode(TokenResponse{
					AccessToken:  "atok-refreshed",
					RefreshToken: "rtok-rotated",
					TokenType:    "Bearer",
					ExpiresIn:    3600,
				})
				return
			}
			n := atomic.AddInt32(&pollCount, 1)
			if n == 1 {
				w.WriteHeader(http.StatusBadRequest)
				_, _ = w.Write([]byte(`{"error":"authorization_pending"}`))
				return
			}
			_ = json.NewEncoder(w).Encode(TokenResponse{
				AccessToken:  "atok-initial",
				RefreshToken: "rtok-initial",
				TokenType:    "Bearer",
				ExpiresIn:    3600,
			})
		default:
			http.NotFound(w, r)
		}
	}))
	defer srv.Close()

	cfg := DeviceConfig{
		Provider:      "openai",
		ClientID:      "ula-test-client",
		Scope:         "openid offline_access",
		DeviceAuthURL: srv.URL + "/device/code",
		TokenURL:      srv.URL + "/token",
		Client:        srv.Client(),
	}

	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	dc, err := RequestDeviceCode(ctx, cfg)
	if err != nil {
		t.Fatalf("RequestDeviceCode failed: %v", err)
	}
	if dc.UserCode != "ABCD-EFGH" {
		t.Fatalf("unexpected user_code: %+v", dc)
	}

	tok, err := PollDeviceToken(ctx, cfg, dc.DeviceCode, 1, dc.ExpiresIn)
	if err != nil {
		t.Fatalf("PollDeviceToken failed: %v", err)
	}
	if tok.AccessToken != "atok-initial" || tok.RefreshToken != "rtok-initial" {
		t.Fatalf("unexpected token response: %+v", tok)
	}

	ref, err := RefreshAccessToken(ctx, cfg, tok.RefreshToken)
	if err != nil {
		t.Fatalf("RefreshAccessToken failed: %v", err)
	}
	if ref.AccessToken != "atok-refreshed" || ref.RefreshToken != "rtok-rotated" {
		t.Fatalf("unexpected refreshed token: %+v", ref)
	}

	ak, rk := VaultTokenKeys("gemini")
	if ak != "gemini_oauth_access_token" || rk != "gemini_oauth_refresh_token" {
		t.Fatalf("unexpected vault token keys: %s / %s", ak, rk)
	}
}
