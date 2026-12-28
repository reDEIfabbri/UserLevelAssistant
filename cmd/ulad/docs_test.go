package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"ula/internal/fetch"
	"ula/internal/webui"
)

func TestDocsOffline(t *testing.T) {
	const host = "wiki.archlinux.org"
	for _, c := range []struct {
		name  string
		cfg   DaemonConfig
		brain webui.BrainConfig
		fetch *fetch.Config
		want  string // "" = online
	}{
		{name: "default", fetch: &fetch.Config{Mode: fetch.ModeSources}},
		{name: "any", fetch: &fetch.Config{Mode: fetch.ModeAny}},
		{name: "remote provider", brain: webui.BrainConfig{Backend: "http_api", Provider: "openai"}, fetch: &fetch.Config{Mode: fetch.ModeSources}},
		{name: "offline_only", cfg: DaemonConfig{DocOffline: true}, fetch: &fetch.Config{Mode: fetch.ModeAny}, want: "offline_only"},
		{name: "strict at start", cfg: DaemonConfig{StrictLocalLLM: true}, fetch: &fetch.Config{Mode: fetch.ModeAny}, want: "strict_local_llm"},
		{name: "strict at runtime", brain: webui.BrainConfig{Backend: "http_api", StrictLocalLLM: true}, fetch: &fetch.Config{Mode: fetch.ModeAny}, want: "strict_local_llm"},
		{name: "local_lan at runtime", brain: webui.BrainConfig{Backend: "local_lan"}, fetch: &fetch.Config{Mode: fetch.ModeAny}, want: "strict_local_llm"},
		{name: "fetch off", fetch: &fetch.Config{Mode: fetch.ModeOff}, want: "[fetch] mode"},
		{name: "no policy", want: "[fetch] mode"},
		{name: "not in allowlist", fetch: &fetch.Config{Mode: fetch.ModeAllowlist, AllowedPorts: []int{443}}, want: "allowed_hosts"},
		{name: "in allowlist", fetch: &fetch.Config{Mode: fetch.ModeAllowlist, AllowedPorts: []int{443}, AllowedHosts: []string{host}}},
	} {
		d := &Daemon{cfg: c.cfg, brainCfg: c.brain}
		if c.fetch != nil {
			d.fetchPol = fetch.NewPolicy(*c.fetch, nil)
		}
		got := d.docsOffline(host)
		if (got == "") != (c.want == "") || !strings.Contains(got, c.want) {
			t.Errorf("%s: %q, want %q", c.name, got, c.want)
		}
	}
}

func TestDocOfflineConfig(t *testing.T) {
	t.Setenv("ULA_DOC_OFFLINE", "")
	for value, want := range map[string]bool{"false": false, "0": false, "true": true, "yes": true, `"false"`: false} {
		path := filepath.Join(t.TempDir(), "config.toml")
		if err := os.WriteFile(path, []byte("[doc_proxy]\noffline_only = "+value+"\n"), 0o600); err != nil {
			t.Fatal(err)
		}
		cfg := DaemonConfig{ConfigFile: path}
		applyTOMLDefaults(&cfg, map[string]bool{})
		if cfg.DocOffline != want {
			t.Errorf("offline_only = %s: %v, want %v", value, cfg.DocOffline, want)
		}
	}
}

func TestDebianSuite(t *testing.T) {
	path := filepath.Join(t.TempDir(), "os-release")
	for text, want := range map[string]string{
		"ID=debian\nVERSION_CODENAME=trixie\n":      "trixie",
		"ID=\"debian\"\nVERSION_CODENAME=../../x\n": "",
		"ID=arch\n":                           "",
		"ID=ubuntu\nVERSION_CODENAME=noble\n": "",
	} {
		_ = os.WriteFile(path, []byte(text), 0o600)
		if got := debianSuite(path); got != want {
			t.Errorf("%q: %q, want %q", text, got, want)
		}
	}
}
