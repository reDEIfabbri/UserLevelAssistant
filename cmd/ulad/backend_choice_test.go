package main

import (
	"context"
	"os"
	"strings"
	"testing"

	"ula/internal/brain"
	"ula/internal/webui"
)

func choiceConfig(dir string) DaemonConfig {
	return DaemonConfig{RunDir: dir + "/run", StateDir: dir + "/state", LogDir: dir + "/log", LibexecDir: dir + "/libexec",
		EtcRoot: dir + "/etc", Backend: "demo", LLMModel: "default", DisableWebAuth: true}
}

func start(t *testing.T, cfg DaemonConfig) *Daemon {
	t.Helper()
	d, err := newDaemon(cfg)
	if err != nil {
		t.Fatal(err)
	}
	return d
}

// The model in use is the same after a restart.
func TestChosenModelSurvivesRestart(t *testing.T) {
	for name, cfg := range map[string]webui.BrainConfig{
		"default model":  {Backend: "openrouter"},
		"chosen model":   {Backend: "gemini", Model: "my-model"},
		"own address":    {Provider: "openai", Backend: "http_api", BaseURL: "https://proxy.example/v1", Model: "m1"},
		"plain http_api": {Backend: "http_api", BaseURL: "https://llm.example/v1", Model: "m2"},
		"local":          {Backend: "local_lan", BaseURL: "http://192.168.1.5:8080/v1", Model: "m3"},
		"from options":   {Backend: "http_api", BaseURL: "https://option.example/v1", Model: "opt"},
		"login":          {Backend: "oauth_device", Provider: "openai"},
		"other login":    {Backend: "oauth_device", Provider: "corp", BaseURL: "https://corp.example/v1", Model: "m4"},
		"tool":           {Backend: "cli_bridge", CLIBinary: "/bin/true", CLIArgs: []string{"-p"}},
		"demo":           {Backend: "demo"},
	} {
		opts := choiceConfig(t.TempDir())
		opts.LLMURL, opts.LLMModel = "https://option.example/v1", "opt"
		d := start(t, opts)
		if err := d.ConfigureBrain(cfg); err != nil {
			t.Errorf("%s: %v", name, err)
			continue
		}
		want, wantName := d.BrainStatus(), d.brain.Name()
		d = start(t, opts)
		got := d.BrainStatus()
		if got.Backend != want.Backend || got.Provider != want.Provider || got.BaseURL != want.BaseURL || got.Model != want.Model ||
			got.CLIBinary != want.CLIBinary || strings.Join(got.CLIArgs, " ") != strings.Join(want.CLIArgs, " ") ||
			got.StrictLocalLLM != want.StrictLocalLLM || d.brain.Name() != wantName || d.Prefs()["backend"] != backendPref(want) {
			t.Errorf("%s: after the restart\n%+v %s\nbefore\n%+v %s", name, got, d.brain.Name(), want, wantName)
		}
	}
}

// An address that came from --llm-url follows that option. Without it there is
// no address, and the provider's own is not one the operator chose.
func TestChosenModelFollowsOptions(t *testing.T) {
	opts := choiceConfig(t.TempDir())
	opts.LLMURL, opts.LLMModel = "https://openrouter.ai/api/v1", "m1"
	d := start(t, opts)
	if err := d.SetPref("backend", "http_api"); err != nil {
		t.Fatal(err)
	}
	opts.LLMURL, opts.LLMModel = "https://new.example/v1", "m2"
	if st := start(t, opts).BrainStatus(); st.BaseURL != opts.LLMURL || st.Model != "m2" || st.Provider != "" { // not with OpenRouter's key
		t.Errorf("changed options: %+v", st)
	}
	opts.LLMURL = ""
	if d := start(t, opts); d.brain.Name() != backendUnavailable {
		t.Errorf("no --llm-url: %s %+v", d.brain.Name(), d.BrainStatus())
	}
}

// Nothing else is used in place of a choice that cannot be used.
func TestUnusableChoice(t *testing.T) {
	for name, tc := range map[string]struct {
		file   string
		strict bool
		reason string
	}{
		"damaged":      {`{"backend": "openrou`, false, "JSON"},
		"empty":        {`{}`, false, "no backend"},
		"unknown":      {`{"backend": "skynet"}`, false, "skynet"},
		"now local":    {`{"backend": "http_api", "provider": "openai"}`, true, "strict"},
		"no address":   {`{"backend": "http_api"}`, false, "BaseURL"},
		"key not kept": {`{"backend": "", "not_saved": "its address contains a password"}`, false, "password"},
	} {
		opts := choiceConfig(t.TempDir())
		opts.StrictLocalLLM = tc.strict
		start(t, opts)
		if err := os.WriteFile(backendChoicePath(opts.StateDir), []byte(tc.file), 0o600); err != nil {
			t.Fatal(err)
		}
		d := start(t, opts)
		// A new key must not bring back another backend either.
		if err := d.SetSecret("openai_api_key", "example-key-for-the-test"); err != nil {
			t.Fatal(err)
		}
		_, err := d.brain.Decide(context.Background(), brain.Request{})
		if err == nil || !strings.Contains(err.Error(), tc.reason) || !strings.Contains(err.Error(), "ula pref set backend") {
			t.Errorf("%s: backend %s, error %v", name, d.brain.Name(), err)
		}
		if st := d.BrainStatus(); st.Backend != backendUnavailable || d.Prefs()["backend"] != backendUnavailable {
			t.Errorf("%s: shown as %+v", name, st)
		}
		if err := d.SetPref("backend", "demo"); err != nil || start(t, opts).BrainStatus().Backend != "demo" {
			t.Errorf("%s: choosing again: %v", name, err)
		}
	}
}

// An older ula saved only the name, not where the prompts went.
func TestChoiceOfOlderVersion(t *testing.T) {
	opts := choiceConfig(t.TempDir())
	d := start(t, opts)
	if err := os.WriteFile(d.prefsPath, []byte(`{"approval_policy": "tier_c_pkg", "backend": "openai"}`), 0o644); err != nil {
		t.Fatal(err)
	}
	d = start(t, opts)
	if p := d.Prefs(); p["backend"] != "demo" || p["approval_policy"] != "tier_c_pkg" || d.BrainStatus().Backend != "demo" {
		t.Errorf("%v %+v", p, d.BrainStatus())
	}
}

func TestChoiceKeepsNoSecrets(t *testing.T) {
	const key = "sk-or-v1-0123456789abcdef0123456789abcdef"
	for _, cfg := range []webui.BrainConfig{
		{Backend: "http_api", BaseURL: "https://user:hunter22@llm.example/v1", Model: "m"},
		{Backend: "http_api", BaseURL: "https://llm.example/v1?api_key=" + key, Model: "m"},
		{Backend: "cli_bridge", CLIBinary: "/bin/true", CLIArgs: []string{"--api-key", key}},
		{Backend: "openrouter", APIKey: key},
	} {
		opts := choiceConfig(t.TempDir())
		d := start(t, opts)
		if err := d.ConfigureBrain(cfg); err != nil {
			t.Fatal(err)
		}
		st, err := os.Stat(backendChoicePath(opts.StateDir))
		if err != nil || st.Mode().Perm() != 0o600 {
			t.Fatalf("%v %v", st, err)
		}
		raw, _ := os.ReadFile(backendChoicePath(opts.StateDir))
		if strings.Contains(string(raw), key) || strings.Contains(string(raw), "hunter22") {
			t.Errorf("saved: %s", raw)
		}
		if restarted := start(t, opts).brain.Name(); (cfg.APIKey == "") != (restarted == backendUnavailable) {
			t.Errorf("%+v: %s after the restart", cfg, restarted)
		}
	}
}

// strict_local_llm also holds for the Web UI and for the fallbacks of cli_bridge.
func TestStrictLocalHoldsForEveryChoice(t *testing.T) {
	opts := choiceConfig(t.TempDir())
	opts.StrictLocalLLM = true
	d := start(t, opts)
	if err := d.SetSecret("gemini_api_key", "example-key-for-the-test"); err != nil {
		t.Fatal(err)
	}
	if err := d.ConfigureBrain(webui.BrainConfig{Backend: "openai"}); err == nil {
		t.Error("a remote model was accepted")
	}
	if err := d.ConfigureBrain(webui.BrainConfig{Backend: "cli_bridge", CLIBinary: "/bin/false"}); err != nil {
		t.Fatal(err)
	}
	if _, err := d.brain.Decide(context.Background(), brain.Request{}); err == nil || strings.Contains(err.Error(), "gemini") {
		t.Errorf("cli_bridge: %v", err)
	}
}
