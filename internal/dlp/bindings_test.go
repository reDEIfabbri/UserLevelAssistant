package dlp

import (
	"os"
	"path/filepath"
	"testing"
)

func TestBindingsRoundTrip(t *testing.T) {
	dir := t.TempDir()
	path := BindingsPath(filepath.Join(dir, "secrets.vault"))
	if filepath.Base(path) != "secrets.bind" {
		t.Fatalf("BindingsPath = %s", path)
	}
	b, err := AddBinding(path, Binding{Name: "wifi_psk", Target: "/etc/NetworkManager/system-connections/Home.nmconnection", SSID: "Home Net"})
	if err != nil {
		t.Fatal(err)
	}
	if b.Target != "NetworkManager/system-connections/Home.nmconnection" {
		t.Fatalf("target not normalized: %q", b.Target)
	}
	if _, err := AddBinding(path, Binding{Name: "wifi_psk", Target: "wpa_supplicant/*.conf", SSID: "Home Net"}); err != nil {
		t.Fatal(err)
	}
	// Re-adding the same name+target replaces it.
	if _, err := AddBinding(path, Binding{Name: "wifi_psk", Target: "wpa_supplicant/*.conf", SSID: "Other"}); err != nil {
		t.Fatal(err)
	}
	bs, err := LoadBindings(path)
	if err != nil || len(bs) != 2 {
		t.Fatalf("LoadBindings = %v, %v", bs, err)
	}
	st, err := os.Stat(path)
	if err != nil || st.Mode().Perm() != 0o600 {
		t.Fatalf("mode = %v, %v", st.Mode(), err)
	}
	n, err := RemoveBindings(path, "wifi_psk", "/etc/wpa_supplicant/*.conf")
	if err != nil || n != 1 {
		t.Fatalf("RemoveBindings target = %d, %v", n, err)
	}
	n, err = RemoveBindings(path, "wifi_psk", "")
	if err != nil || n != 1 {
		t.Fatalf("RemoveBindings all = %d, %v", n, err)
	}
	if bs, _ := LoadBindings(path); len(bs) != 0 {
		t.Fatalf("bindings left: %v", bs)
	}
}

func TestNormalizeBindingRejects(t *testing.T) {
	bad := []Binding{
		{Name: "bad name", Target: "wpa_supplicant.conf", SSID: "x"},
		{Name: "psk", Target: "", SSID: "x"},
		{Name: "psk", Target: "../shadow", SSID: "x"},
		{Name: "psk", Target: "/root/x", SSID: "x"},
		{Name: "psk", Target: "a//b", SSID: "x"},
		{Name: "psk", Target: "wpa\tsupplicant.conf", SSID: "x"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: ""},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "123456789012345678901234567890123"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "a\tb"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "x", Domain: "rad ius.example"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "x", Domain: ".example.org"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "x", Domain: "a..b"},
		{Name: "psk", Target: "wpa_supplicant.conf", SSID: "x", Domain: "*.example.org"},
	}
	for _, b := range bad {
		if _, err := NormalizeBinding(b); err == nil {
			t.Errorf("NormalizeBinding(%+v) accepted", b)
		}
	}
}

func TestBindingsEAPDomainRoundTrip(t *testing.T) {
	path := filepath.Join(t.TempDir(), "secrets.bind")
	if _, err := AddBinding(path, Binding{Name: "eap_pw", Target: "NetworkManager/system-connections/Corp.nmconnection", SSID: "Corp", Domain: "radius.corp.example"}); err != nil {
		t.Fatal(err)
	}
	if _, err := AddBinding(path, Binding{Name: "psk", Target: "wpa_supplicant.conf", SSID: "Home"}); err != nil {
		t.Fatal(err)
	}
	bs, err := LoadBindings(path)
	if err != nil || len(bs) != 2 {
		t.Fatalf("LoadBindings = %v, %v", bs, err)
	}
	if bs[0].Name != "eap_pw" || bs[0].Domain != "radius.corp.example" || bs[1].Domain != "" {
		t.Fatalf("unexpected bindings: %+v", bs)
	}
}
