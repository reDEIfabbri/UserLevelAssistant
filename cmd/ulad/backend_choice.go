package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"net/url"
	"os"
	"path/filepath"
	"strings"

	"ula/internal/brain"
	"ula/internal/dlp"
	"ula/internal/webui"
)

// backendChoice is the model chosen with "ula pref set backend" or in the Web
// UI, as saved for the next start. It never holds a key.
//
// What came from ulad's own options is marked, not copied, so that a changed
// --llm-url or --llm-model counts. A model or address that is the provider's
// default is left out: a newer ula may have a better default.
type backendChoice struct {
	Backend      string   `json:"backend"`
	Provider     string   `json:"provider,omitempty"`
	BaseURL      string   `json:"base_url,omitempty"`
	URLOption    string   `json:"url_from_option,omitempty"` // --llm-url at that time
	Model        string   `json:"model,omitempty"`
	ModelOption  bool     `json:"model_from_option,omitempty"`
	CLIBinary    string   `json:"cli_binary,omitempty"`
	CLIArgs      []string `json:"cli_args,omitempty"`
	StrictLocal  bool     `json:"strict_local_llm,omitempty"`
	NotSavedNote string   `json:"not_saved,omitempty"`
}

// newBackendChoice describes a normalized configuration.
func newBackendChoice(cfg webui.BrainConfig, opts DaemonConfig, scrubber *dlp.Scrubber) backendChoice {
	c := backendChoice{Backend: cfg.Backend, Provider: cfg.Provider, CLIBinary: cfg.CLIBinary, CLIArgs: cfg.CLIArgs, StrictLocal: cfg.StrictLocalLLM}
	if cfg.Backend == "demo" || cfg.Backend == "cli_bridge" {
		return c.withoutSecrets(scrubber)
	}
	defURL, defModel, _, _ := brain.ProviderDefaults(cfg.Provider)
	switch {
	case opts.LLMURL != "" && cfg.BaseURL == opts.LLMURL && (cfg.Backend != "oauth_device" || defURL == ""):
		c.URLOption = opts.LLMURL
	case cfg.BaseURL != defURL:
		c.BaseURL = cfg.BaseURL
	}
	switch {
	case cfg.Model == opts.LLMModel && opts.LLMModel != "" && opts.LLMModel != "default":
		c.ModelOption = true
	case cfg.Model != defModel || defURL == "":
		c.Model = cfg.Model
	}
	return c.withoutSecrets(scrubber)
}

// withoutSecrets refuses to write a key that was entered as part of an address
// or a command line.
func (c backendChoice) withoutSecrets(scrubber *dlp.Scrubber) backendChoice {
	for _, v := range []string{c.BaseURL, c.URLOption, c.Model, c.CLIBinary, strings.Join(c.CLIArgs, " ")} {
		u, err := url.Parse(v)
		if scrubber.Scrub(v) != v || err == nil && u.User != nil {
			return backendChoice{NotSavedNote: "its address or command line contains a password or key, which is only saved in the vault"}
		}
	}
	return c
}

// config is the configuration to use now.
func (c backendChoice) config(opts DaemonConfig) (webui.BrainConfig, error) {
	cfg := webui.BrainConfig{Backend: c.Backend, Provider: c.Provider, BaseURL: c.BaseURL, Model: c.Model,
		CLIBinary: c.CLIBinary, CLIArgs: c.CLIArgs, StrictLocalLLM: c.StrictLocal || opts.StrictLocalLLM}
	if c.NotSavedNote != "" {
		return cfg, errors.New(c.NotSavedNote)
	}
	if c.Backend == "" {
		return cfg, errors.New("the file names no backend")
	}
	if c.URLOption != "" {
		if opts.LLMURL == "" { // not the provider's own address instead
			return cfg, errors.New("it used the address from --llm-url, which is not set any more")
		}
		cfg.BaseURL = opts.LLMURL
		if opts.LLMURL != c.URLOption && c.Backend == "http_api" {
			cfg.Provider = "" // a new address gets the key that belongs to it
		}
	}
	if c.ModelOption {
		cfg.Model = opts.LLMModel
	}
	return cfg, nil
}

func backendChoicePath(stateDir string) string { return filepath.Join(stateDir, "backend.json") }

func (c backendChoice) save(path string) error {
	raw, err := json.MarshalIndent(c, "", "  ")
	if err != nil {
		return err
	}
	tmp, err := os.CreateTemp(filepath.Dir(path), ".backend-*") // 0600
	if err != nil {
		return err
	}
	defer os.Remove(tmp.Name())
	_, err = tmp.Write(append(raw, '\n'))
	if serr := tmp.Sync(); err == nil {
		err = serr
	}
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		return err
	}
	return os.Rename(tmp.Name(), path)
}

// loadBackendChoice returns false if nothing was chosen yet.
func loadBackendChoice(path string) (c backendChoice, chosen bool, err error) {
	raw, err := os.ReadFile(path)
	if errors.Is(err, fs.ErrNotExist) {
		return c, false, nil
	}
	if err == nil {
		err = json.Unmarshal(raw, &c)
	}
	return c, true, err
}

// backendPref is the value of the "backend" preference for a configuration.
func backendPref(cfg webui.BrainConfig) string {
	if cfg.Backend == "oauth_device" || cfg.Provider == "" {
		return cfg.Backend
	}
	return cfg.Provider
}

const backendUnavailable = "unavailable"

// unavailableBackend takes the place of a choice that cannot be used. Another
// model in its place could send the prompts to a host nobody chose for them.
type unavailableBackend struct{ reason error }

func (unavailableBackend) Name() string { return backendUnavailable }

func (b unavailableBackend) Decide(context.Context, brain.Request) (brain.Decision, error) {
	return brain.Decision{}, fmt.Errorf("the chosen AI model cannot be used: %w. Choose one with: ula pref set backend NAME", b.reason)
}
