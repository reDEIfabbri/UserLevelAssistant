package main

import (
	"strings"
	"testing"
)

// "ula pref set backend" must switch the model, not only store the name.
func TestBackendPreferenceSwitchesTheModel(t *testing.T) {
	dir := t.TempDir()
	d, err := newDaemon(DaemonConfig{RunDir: dir + "/run", StateDir: dir + "/state", LogDir: dir + "/log",
		LibexecDir: dir + "/libexec", EtcRoot: dir + "/etc", Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	if err := d.SetSecret("openrouter_api_key", "example-key-for-the-test"); err != nil {
		t.Fatal(err)
	}
	demo := d.brain.Name()
	if err := d.SetPref("backend", "openrouter"); err != nil {
		t.Fatal(err)
	}
	if st := d.BrainStatus(); st.Provider != "openrouter" || !strings.Contains(st.BaseURL, "openrouter.ai") || d.brain.Name() == demo {
		t.Errorf("after openrouter: %+v, brain %s", st, d.brain.Name())
	}
	for _, bad := range []string{"openruoter", "", "http_api"} { // http_api has no URL here
		if err := d.SetPref("backend", bad); err == nil {
			t.Errorf("backend %q was accepted", bad)
		}
	}
	if st := d.BrainStatus(); st.Provider != "openrouter" || d.Prefs()["backend"] != "openrouter" {
		t.Errorf("a refused backend changed the model: %+v %v", st, d.Prefs())
	}
	if err := d.SetPref("backend", "demo"); err != nil || d.brain.Name() != demo {
		t.Errorf("back to demo: %v, brain %s", err, d.brain.Name())
	}

	// The address from --llm-url is for http_api.
	d.cfg.LLMURL, d.cfg.LLMModel = "http://127.0.0.1:9/v1", "m1"
	if err := d.SetPref("backend", "http_api"); err != nil {
		t.Fatal(err)
	}
	if st := d.BrainStatus(); st.BaseURL != "http://127.0.0.1:9/v1" || st.Model != "m1" {
		t.Errorf("http_api: %+v", st)
	}
}
