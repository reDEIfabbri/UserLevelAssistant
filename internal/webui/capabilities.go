package webui

import (
	"net/http"
	"runtime"
)

// Version is ulad's version as reported to the dashboard. The Makefile sets
// it with -ldflags "-X ula/internal/webui.Version=$(git describe ...)".
var Version = "dev"

// Capabilities answers GET /api/capabilities. Features use the dashboard's
// FeatureId names (ula-dashboard src/lib/api/types.ts); a module whose
// feature is missing stays in preview mode. List a feature only when the
// route behind it is really served.
type Capabilities struct {
	Version  string   `json:"version"`
	Platform string   `json:"platform,omitempty"`
	Features []string `json:"features"`
}

func (s *Server) capabilities() Capabilities {
	features := []string{
		"auth", "tasks", "approval", "rollback", "export",
		"brain", "vault", "vault_bind", "prefs", "gui_actions",
		"fetch_log", "fetch_policy", "deny_reason", "helpers_inventory",
	}
	if s.streamer != nil {
		features = append(features, "stream_mjpeg", "stream_ts")
	}
	features = append(features, s.extraFeatures...)
	return Capabilities{Version: Version, Platform: runtime.GOOS, Features: features}
}

func (s *Server) handleCapabilities(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.capabilities(), s.scrubber)
}
