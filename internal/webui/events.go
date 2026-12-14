package webui

import (
	"bytes"
	"encoding/json"
	"fmt"
	"net/http"
	"time"
)

// handleEvents is GET /api/events, a Server-Sent Events stream for the
// dashboard (FeatureId "events_sse"). It sends {"type":"snapshot","data":…}
// on connect and again whenever the snapshot changes, plus a comment line
// every 15 s so proxies and the browser keep the connection open. The
// client falls back to polling /api/tasks on any error.
//
// The snapshot is the same scrubbed DaemonSnapshot as /api/tasks; only
// changed snapshots are sent, so idle daemons cost one comparison a second.
func (s *Server) handleEvents(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	flusher, ok := w.(http.Flusher)
	if !ok {
		http.Error(w, "streaming unsupported", http.StatusInternalServerError)
		return
	}
	h := w.Header()
	h.Set("Content-Type", "text/event-stream")
	h.Set("Cache-Control", "no-cache")
	h.Set("X-Accel-Buffering", "no")
	w.WriteHeader(http.StatusOK)

	var last []byte
	send := func() bool {
		data, err := json.Marshal(map[string]any{"type": "snapshot", "data": s.snapshot()})
		if err != nil {
			return false
		}
		data = s.scrubber.ScrubBytes(data)
		if bytes.Equal(data, last) {
			return true
		}
		last = data
		if _, err := fmt.Fprintf(w, "data: %s\n\n", data); err != nil {
			return false
		}
		flusher.Flush()
		return true
	}
	if !send() {
		return
	}

	tick := time.NewTicker(s.eventInterval)
	defer tick.Stop()
	keepAlive := time.NewTicker(15 * time.Second)
	defer keepAlive.Stop()
	for {
		select {
		case <-r.Context().Done():
			return
		case <-tick.C:
			if !send() {
				return
			}
		case <-keepAlive.C:
			if _, err := fmt.Fprint(w, ": keep-alive\n\n"); err != nil {
				return
			}
			flusher.Flush()
		}
	}
}
