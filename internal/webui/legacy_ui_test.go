//go:build legacyui

package webui

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"ula/internal/dlp"
)

func TestLegacyIndexHTML(t *testing.T) {
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	rec := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, newReq(http.MethodGet, "/", nil))
	body := rec.Body.String()
	if rec.Code != http.StatusOK || !strings.Contains(body, "UserLevelAssistant") {
		t.Fatalf("unexpected index response code=%d", rec.Code)
	}
	for _, sub := range []string{"sub-gemini", "sub-openai", "sub-openrouter", "sub-local_lan", "sub-cli_bridge", "sub-demo", "cliPreset", "gemini-2.5-flash-lite", "agy", "simCanvas", "streamModePill"} {
		if !strings.Contains(body, sub) {
			t.Fatalf("expected index HTML to contain %q", sub)
		}
	}
	rec = httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, newReq(http.MethodGet, "/tasks", nil))
	if rec.Code != http.StatusNotFound {
		t.Fatalf("legacy UI has no client routes; /tasks got %d", rec.Code)
	}
}
