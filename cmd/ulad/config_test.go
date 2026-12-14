package main

import (
	"os"
	"strings"
	"testing"
)

func TestParseConfigValuesIsSectionAware(t *testing.T) {
	values, warnings := parseConfigValues(`
# comment
[daemon]
listen_http = "127.0.0.1:9000"   # trailing comment
approval_policy = "tier_c_pkg"
operator_socket = "/run/ula/operator.sock"
[display]
display = ":42"
[brain]
display = ":1"
strict_local_llm = true
[fetch]
mode = "allowlist"
allowed_hosts = ["a.example"]
`)
	want := map[string]string{
		"daemon.listen_http":     "127.0.0.1:9000",
		"daemon.approval_policy": "tier_c_pkg",
		"display.display":        ":42",
		"brain.strict_local_llm": "true",
	}
	for k, v := range want {
		if values[k] != v {
			t.Errorf("%s = %q, want %q", k, values[k], v)
		}
	}
	if len(values) != len(want) {
		t.Errorf("unexpected values: %v", values)
	}
	// The same key name in the wrong section is not applied, and unused keys
	// are reported instead of being silently ignored. [fetch] is not ours.
	joined := strings.Join(warnings, "\n")
	for _, w := range []string{"[daemon] operator_socket", "[brain] display"} {
		if !strings.Contains(joined, w) {
			t.Errorf("no warning for %s in %q", w, joined)
		}
	}
	if strings.Contains(joined, "fetch") {
		t.Errorf("[fetch] keys must be left to internal/fetch: %q", joined)
	}
}

func TestShippedConfigHasNoUnusedKeys(t *testing.T) {
	data, err := os.ReadFile("../../configs/config.toml")
	if err != nil {
		t.Fatal(err)
	}
	values, warnings := parseConfigValues(string(data))
	if len(warnings) != 0 {
		t.Fatalf("configs/config.toml has keys ulad does not use: %v", warnings)
	}
	if len(values) != len(configKeys) {
		t.Errorf("shipped config sets %d of %d keys: %v", len(values), len(configKeys), values)
	}
}
