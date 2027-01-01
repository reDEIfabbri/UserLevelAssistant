package main

import (
	"testing"

	"ula/internal/webui"
)

// "default" is what --llm-model holds when it is not given. Providers know no
// model of that name; a server of one's own often does.
func TestDefaultModelName(t *testing.T) {
	for _, c := range []struct {
		cfg  webui.BrainConfig
		keep bool
	}{
		{webui.BrainConfig{Backend: "openai"}, false},
		{webui.BrainConfig{Backend: "gemini"}, false},
		{webui.BrainConfig{Backend: "openrouter"}, false},
		{webui.BrainConfig{Backend: "oauth_device", Provider: "openai"}, false},
		{webui.BrainConfig{Backend: "oauth_device", Provider: "corp"}, true},
		{webui.BrainConfig{Backend: "http_api", BaseURL: "http://127.0.0.1:9/v1"}, true},
	} {
		c.cfg.Model = "default"
		got, _ := normalizeBrainConfig(c.cfg)
		if got.Model == "" || (got.Model == "default") != c.keep {
			t.Errorf("%+v: model %q", c.cfg, got.Model)
		}
	}
}
