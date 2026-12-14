//go:build !legacyui

package webui

import (
	"encoding/json"
	"io/fs"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"ula/internal/dlp"
)

func serveUI(t *testing.T, method, target string) *httptest.ResponseRecorder {
	t.Helper()
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	srv.SetAuthToken("tok")
	rec := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, newReq(method, target, nil))
	return rec
}

func TestDashboardIsEmbedded(t *testing.T) {
	data, err := fs.ReadFile(dashboardFS, "_app/version.json")
	if err != nil {
		t.Fatalf("dist/ is missing the dashboard build (run make dashboard): %v", err)
	}
	var v struct{ Version string }
	if json.Unmarshal(data, &v) != nil || len(v.Version) < 7 || strings.HasSuffix(v.Version, "-dirty") {
		t.Fatalf("vendored dashboard must come from a clean, pinned commit, got version %q", v.Version)
	}
}

func TestDashboardRoutes(t *testing.T) {
	for _, c := range []struct {
		target string
		code   int
		marker string // substring of the body, "" = don't care
		cache  string
	}{
		{"/", 200, "<!doctype html", "no-cache"},
		{"/tasks", 200, "<!doctype html", "no-cache"},         // prerendered page
		{"/tasks/some-id", 200, "<!doctype html", "no-cache"}, // SPA fallback (200.html)
		{"/favicon.svg", 200, "<svg", "no-cache"},
		{"/missing.js", 404, "", ""},         // assets never fall back
		{"/_app", 200, "<!doctype html", ""}, // SPA fallback, never a directory listing
		{"/_app/immutable/", 200, "<!doctype html", ""},
		{"/api/doctor", 404, "", ""}, // unknown (not yet implemented) API stays 404
		{"/api/no/such/route", 404, "", ""},
		{"/stream.webm", 404, "", ""},
	} {
		rec := serveUI(t, http.MethodGet, c.target)
		if rec.Code != c.code {
			t.Errorf("GET %s: code %d, want %d", c.target, rec.Code, c.code)
			continue
		}
		if c.marker != "" && !strings.Contains(strings.ToLower(rec.Body.String()), strings.ToLower(c.marker)) {
			t.Errorf("GET %s: body lacks %q", c.target, c.marker)
		}
		if c.cache != "" && rec.Header().Get("Cache-Control") != c.cache {
			t.Errorf("GET %s: Cache-Control %q, want %q", c.target, rec.Header().Get("Cache-Control"), c.cache)
		}
	}

	// Hashed assets are cacheable forever.
	var asset string
	_ = fs.WalkDir(dashboardFS, "_app/immutable", func(p string, d fs.DirEntry, err error) error {
		if err == nil && !d.IsDir() && strings.HasSuffix(p, ".js") && asset == "" {
			asset = p
		}
		return nil
	})
	rec := serveUI(t, http.MethodGet, "/"+asset)
	if rec.Code != 200 || !strings.Contains(rec.Header().Get("Cache-Control"), "immutable") ||
		!strings.Contains(rec.Header().Get("Content-Type"), "javascript") {
		t.Fatalf("GET /%s: code=%d cache=%q type=%q", asset, rec.Code, rec.Header().Get("Cache-Control"), rec.Header().Get("Content-Type"))
	}

	if rec := serveUI(t, http.MethodPost, "/tasks"); rec.Code != http.StatusMethodNotAllowed {
		t.Fatalf("POST /tasks: code %d, want 405", rec.Code)
	}
}

func TestSecurityHeadersOnEveryResponse(t *testing.T) {
	for _, target := range []string{"/", "/api/tasks", "/api/auth/status"} {
		rec := serveUI(t, http.MethodGet, target)
		h := rec.Header()
		if h.Get("X-Frame-Options") != "DENY" || h.Get("Content-Security-Policy") != "frame-ancestors 'none'" ||
			h.Get("X-Content-Type-Options") != "nosniff" || h.Get("Referrer-Policy") != "no-referrer" {
			t.Errorf("GET %s: missing security headers: %v", target, h)
		}
	}
}
