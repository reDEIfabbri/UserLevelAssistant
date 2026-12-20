package main

import (
	"errors"
	"strings"
	"testing"

	"ula/internal/dlp"
	"ula/internal/webui"
)

func TestInternalSecretNamesCannotBeBound(t *testing.T) {
	for name, want := range map[string]bool{
		"gemini_api_key": true, "openai_api_key": true, "openrouter_api_key": true, "llm_api_key": true,
		"openai_oauth_access_token": true, "openai_oauth_refresh_token": true,
		internalWebTokenSecretName: true,
		"wifi_psk":                 false, "corp_eap_password": false, "api_key": false,
	} {
		if got := isInternalSecretName(name); got != want {
			t.Errorf("isInternalSecretName(%q) = %v, want %v", name, got, want)
		}
	}

	sc := dlp.NewScrubber()
	_ = sc.SetSecret("openai_api_key", "sk-test-0123456789")
	_ = sc.SetSecret("wifi_psk", "TopSecretWifi42")
	d := &Daemon{scrubber: sc, vaultPath: t.TempDir() + "/secrets.vault"}

	_, err := d.BindSecret(dlp.Binding{Name: "openai_api_key", Target: "wpa_supplicant.conf", SSID: "Home"})
	if err == nil || errors.Is(err, webui.ErrUnknownSecret) || !strings.Contains(err.Error(), "used by ulad itself") {
		t.Fatalf("binding an LLM key: err=%v", err)
	}
	if _, err := d.BindSecret(dlp.Binding{Name: "wifi_psk", Target: "wpa_supplicant.conf", SSID: "Home"}); err != nil {
		t.Fatalf("binding a Wi-Fi secret: %v", err)
	}
	if got := d.InternalSecretNames(); len(got) != 1 || got[0] != "openai_api_key" {
		t.Fatalf("InternalSecretNames = %v", got)
	}

	// A binding made before internal names were refused is dropped at startup.
	if err := dlp.SaveBindings(dlp.BindingsPath(d.vaultPath), []dlp.Binding{
		{Name: "openai_api_key", Target: "wpa_supplicant.conf", SSID: "Home"},
		{Name: "wifi_psk", Target: "wpa_supplicant.conf", SSID: "Home"},
	}); err != nil {
		t.Fatal(err)
	}
	d.dropInternalBindings()
	if bs := d.SecretBindings(); len(bs) != 1 || bs[0].Name != "wifi_psk" {
		t.Fatalf("after dropInternalBindings: %+v", bs)
	}
}
