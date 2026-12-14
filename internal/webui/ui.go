//go:build !legacyui

package webui

// The operator Web UI is the ula-dashboard SvelteKit app, vendored into
// dist/ by `make dashboard` (scripts/build-dashboard.sh) and embedded here.
// Build with -tags legacyui for the previous single-page UI (legacy_ui.go).

import (
	"embed"
	"io/fs"
	"net/http"
	"path"
	"strings"
)

// UIName identifies which Web UI this binary serves.
const UIName = "dashboard"

//go:embed all:dist
var distFS embed.FS

var dashboardFS = func() fs.FS {
	sub, err := fs.Sub(distFS, "dist")
	if err != nil {
		panic(err)
	}
	return sub
}()

// handleIndex serves the dashboard for every path not claimed by a more
// specific route: prerendered pages (/tasks -> tasks.html), hashed assets
// under /_app/immutable/, and 200.html as the SPA fallback for other
// client-side routes.
func (s *Server) handleIndex(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet && r.Method != http.MethodHead {
		w.Header().Set("Allow", "GET, HEAD")
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	name := strings.TrimPrefix(path.Clean("/"+r.URL.Path), "/")

	// Unknown API and stream paths must stay 404: the dashboard reads that
	// as "this ulad does not offer the feature yet" and shows a preview.
	if name == "api" || strings.HasPrefix(name, "api/") || strings.HasPrefix(name, "stream.") {
		http.NotFound(w, r)
		return
	}

	switch {
	case name == "":
		name = "index.html"
	case path.Ext(name) == "":
		if isFile(name + ".html") {
			name += ".html"
		} else {
			name = "200.html"
		}
	}
	if !isFile(name) {
		http.NotFound(w, r)
		return
	}

	if strings.HasPrefix(name, "_app/immutable/") {
		w.Header().Set("Cache-Control", "public, max-age=31536000, immutable")
	} else {
		w.Header().Set("Cache-Control", "no-cache")
	}
	http.ServeFileFS(w, r, dashboardFS, name)
}

func isFile(name string) bool {
	fi, err := fs.Stat(dashboardFS, name)
	return err == nil && fi.Mode().IsRegular()
}
