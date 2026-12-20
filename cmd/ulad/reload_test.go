package main

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"ula/internal/dlp"
)

// The reload verb is the portable form of SIGHUP: a secret written straight
// into the vault file becomes known to the scrubber without a signal.
func TestReloadVerbReloadsVault(t *testing.T) {
	vault := t.TempDir() + "/secrets.vault"
	d := &Daemon{scrubber: dlp.NewScrubber(), vaultPath: vault}

	w := dlp.NewScrubber()
	if err := w.SetSecret("wifi_psk", "TopSecretWifi42"); err != nil {
		t.Fatal(err)
	}
	if err := w.SaveVault(vault); err != nil {
		t.Fatal(err)
	}

	rec := httptest.NewRecorder()
	d.handleOpReload(rec, httptest.NewRequest(http.MethodGet, "/v1/reload", nil))
	if rec.Code != http.StatusMethodNotAllowed {
		t.Fatalf("GET /v1/reload = %d, want 405", rec.Code)
	}

	rec = httptest.NewRecorder()
	d.handleOpReload(rec, httptest.NewRequest(http.MethodPost, "/v1/reload", nil))
	if rec.Code != http.StatusOK || !strings.Contains(rec.Body.String(), `"entries":1`) {
		t.Fatalf("POST /v1/reload = %d %s", rec.Code, rec.Body.String())
	}
	if got := d.scrubber.Scrub("psk=TopSecretWifi42"); strings.Contains(got, "TopSecretWifi42") {
		t.Fatalf("secret not scrubbed after reload: %q", got)
	}
}
