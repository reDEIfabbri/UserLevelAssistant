package main

import (
	"io"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"ula/internal/dlp"
	"ula/internal/fetch"
)

func TestRunFetchToolHonoursPolicyAndScrubsSecrets(t *testing.T) {
	up := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.WriteString(w, "firmware-blob")
	}))
	defer up.Close()
	u, _ := url.Parse(up.URL)

	sc := dlp.NewScrubber()
	_ = sc.SetSecret("wifi_psk", "SuperSecretPSK123")
	cfg := fetch.DefaultConfig()
	cfg.Mode = fetch.ModeAllowlist
	cfg.AllowedHosts = []string{"127.0.0.1"}
	cfg.AllowedPorts = append(cfg.AllowedPorts, mustAtoi(t, u.Port()))
	cfg.EtcRoot = t.TempDir()
	state := t.TempDir()
	d := &Daemon{cfg: DaemonConfig{StateDir: state}, scrubber: sc, fetchPol: fetch.NewPolicy(cfg, sc)}

	out, rc := d.runFetchTool([]string{up.URL + "/fw.bin", "--out", "iwlwifi.ucode"}, "task-0007-ab12")
	got, _ := os.ReadFile(filepath.Join(state, "workspace", "downloads", "iwlwifi.ucode"))
	if rc != 0 || !strings.HasPrefix(out, "FETCH_OK") || string(got) != "firmware-blob" {
		t.Fatalf("allowed fetch: rc=%d out=%s file=%q", rc, out, got)
	}
	if out, rc := d.runFetchTool([]string{"https://evil.example/x"}, ""); rc != 3 || !strings.Contains(out, "FETCH_DENY") {
		t.Fatalf("disallowed host: rc=%d out=%s", rc, out)
	}
	if out, rc := d.runFetchTool([]string{up.URL + "/x?k=SuperSecretPSK123"}, ""); rc != 3 || strings.Contains(out, "SuperSecretPSK123") {
		t.Fatalf("secret in URL: rc=%d out=%s", rc, out)
	}
	if _, rc := d.runFetchTool(nil, ""); rc != 2 {
		t.Fatalf("missing url: rc=%d", rc)
	}
	off := &Daemon{scrubber: sc, fetchPol: fetch.NewPolicy(fetch.Config{Mode: fetch.ModeOff}, sc)}
	if _, rc := off.runFetchTool([]string{up.URL}, ""); rc != 3 {
		t.Fatalf("mode=off: rc=%d", rc)
	}
}

func mustAtoi(t *testing.T, s string) int {
	t.Helper()
	n := 0
	for _, c := range s {
		if c < '0' || c > '9' {
			t.Fatalf("bad number %q", s)
		}
		n = n*10 + int(c-'0')
	}
	return n
}
