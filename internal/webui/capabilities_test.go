package webui

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"slices"
	"testing"

	"ula/internal/dlp"
	"ula/internal/stream"
)

func TestCapabilitiesRequireAuthAndListServedFeatures(t *testing.T) {
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	srv.SetAuthToken("tok")

	rec := httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, newReq(http.MethodGet, "/api/capabilities", nil))
	if rec.Code != http.StatusUnauthorized {
		t.Fatalf("unauthenticated: code %d, want 401", rec.Code)
	}

	req := newReq(http.MethodGet, "/api/capabilities", nil)
	req.Header.Set("Authorization", "Bearer tok")
	rec = httptest.NewRecorder()
	srv.Handler().ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("code %d", rec.Code)
	}
	var c Capabilities
	if err := json.Unmarshal(rec.Body.Bytes(), &c); err != nil {
		t.Fatal(err)
	}
	// Everything the dashboard infers for Milestone 1 when the route is
	// missing (MILESTONE_1_FEATURES) must still be listed, or those pages
	// would drop back to preview data.
	for _, f := range []string{"auth", "tasks", "approval", "rollback", "export", "brain", "vault", "prefs", "gui_actions"} {
		if !slices.Contains(c.Features, f) {
			t.Errorf("feature %q missing from %v", f, c.Features)
		}
	}
	if slices.Contains(c.Features, "stream_ts") {
		t.Error("stream_ts listed without a streamer")
	}
	if c.Version == "" || c.Platform == "" {
		t.Errorf("version/platform empty: %+v", c)
	}

	withStream := NewServer(newFakeProvider(), dlp.NewScrubber(), stream.NewStreamer(stream.Config{Display: ":99"}))
	if f := withStream.capabilities().Features; !slices.Contains(f, "stream_ts") || !slices.Contains(f, "stream_mjpeg") {
		t.Errorf("streams not listed with a streamer: %v", f)
	}
}
