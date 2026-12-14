package webui

import (
	"bufio"
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"

	"ula/internal/dlp"
)

// changingProvider lets the test change prefs while /api/events streams.
type changingProvider struct {
	*fakeProvider
	mu     sync.Mutex
	policy string
}

func (c *changingProvider) Prefs() map[string]string {
	c.mu.Lock()
	defer c.mu.Unlock()
	return map[string]string{"approval_policy": c.policy}
}

func (c *changingProvider) setPolicy(p string) {
	c.mu.Lock()
	c.policy = p
	c.mu.Unlock()
}

func TestEventsStreamSnapshotsOnConnectAndOnChange(t *testing.T) {
	scrubber := dlp.NewScrubber()
	_ = scrubber.SetSecret("wifi_psk", "TopSecretWifi42")
	prov := &changingProvider{fakeProvider: newFakeProvider(), policy: "tier_c_all"}
	srv := NewServer(prov, scrubber, nil)
	srv.SetAuthToken("tok")
	srv.eventInterval = 20 * time.Millisecond
	ts := httptest.NewServer(srv.Handler())
	defer ts.Close()

	// No token -> 401, like every other API route.
	resp, err := http.Get(ts.URL + "/api/events")
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusUnauthorized {
		t.Fatalf("unauthenticated: %d", resp.StatusCode)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	req, _ := http.NewRequestWithContext(ctx, http.MethodGet, ts.URL+"/api/events", nil)
	req.Header.Set("Authorization", "Bearer tok")
	resp, err = http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	if ct := resp.Header.Get("Content-Type"); resp.StatusCode != 200 || ct != "text/event-stream" {
		t.Fatalf("code=%d type=%q", resp.StatusCode, ct)
	}

	lines := bufio.NewScanner(resp.Body)
	next := func() map[string]any {
		t.Helper()
		for lines.Scan() {
			line := lines.Text()
			if !strings.HasPrefix(line, "data: ") {
				continue
			}
			if strings.Contains(line, "TopSecretWifi42") {
				t.Fatal("secret value leaked into the event stream")
			}
			var ev struct {
				Type string         `json:"type"`
				Data map[string]any `json:"data"`
			}
			if err := json.Unmarshal([]byte(strings.TrimPrefix(line, "data: ")), &ev); err != nil {
				t.Fatal(err)
			}
			if ev.Type != "snapshot" {
				t.Fatalf("event type %q", ev.Type)
			}
			return ev.Data
		}
		t.Fatalf("stream ended: %v", lines.Err())
		return nil
	}
	policy := func(d map[string]any) string {
		return d["prefs"].(map[string]any)["approval_policy"].(string)
	}

	first := next()
	if policy(first) != "tier_c_all" || first["tasks"] == nil {
		t.Fatalf("first snapshot: %v", first)
	}

	// Several ticks without a change must not resend; the next event is the change.
	time.Sleep(100 * time.Millisecond)
	prov.setPolicy("tier_c_pkg")
	if got := policy(next()); got != "tier_c_pkg" {
		t.Fatalf("after change: policy %q", got)
	}
}

func TestCapabilitiesAdvertiseEvents(t *testing.T) {
	srv := NewServer(newFakeProvider(), dlp.NewScrubber(), nil)
	found := false
	for _, f := range srv.capabilities().Features {
		found = found || f == "events_sse"
	}
	if !found {
		t.Fatal("events_sse not advertised although /api/events is served")
	}
}
