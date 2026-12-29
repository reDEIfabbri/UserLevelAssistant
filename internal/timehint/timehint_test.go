//go:build linux

package timehint

import (
	"crypto/tls"
	"crypto/x509"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"testing"
	"time"
)

func response(mod func(*http.Response)) *http.Response {
	leaf := &x509.Certificate{
		NotBefore: time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC),
		NotAfter:  time.Date(2026, 12, 31, 0, 0, 0, 0, time.UTC),
	}
	r := &http.Response{
		Header:  http.Header{"Date": {"Wed, 18 Nov 2026 18:20:00 GMT"}},
		TLS:     &tls.ConnectionState{PeerCertificates: []*x509.Certificate{leaf}, VerifiedChains: [][]*x509.Certificate{{leaf}}},
		Request: &http.Request{URL: &url.URL{Scheme: "https", Host: "LLM.example:443"}},
	}
	mod(r)
	return r
}

func TestFromResponse(t *testing.T) {
	h, ok := FromResponse(response(func(*http.Response) {}), "llm.example")
	if !ok || h.Time.Unix() != 1795026000 || h.Source != "llm.example" || h.Boot <= 0 || len(h.BootID) != 36 {
		t.Fatalf("good response: %+v %v", h, ok)
	}
	for name, mod := range map[string]func(*http.Response){
		"plain http":            func(r *http.Response) { r.TLS = nil },
		"unverified":            func(r *http.Response) { r.TLS.VerifiedChains = nil },
		"other host":            func(r *http.Response) { r.Request.URL.Host = "cdn.example" },
		"cached":                func(r *http.Response) { r.Header.Set("Age", "3600") },
		"no date":               func(r *http.Response) { r.Header.Del("Date") },
		"bad date":              func(r *http.Response) { r.Header.Set("Date", "tomorrow") },
		"after the certificate": func(r *http.Response) { r.Header.Set("Date", "Fri, 01 Jan 2100 00:00:00 GMT") },
		"before it":             func(r *http.Response) { r.Header.Set("Date", "Thu, 01 Jan 2009 00:00:00 GMT") },
	} {
		if h, ok := FromResponse(response(mod), "llm.example"); ok {
			t.Errorf("%s: accepted %+v", name, h)
		}
	}
	if _, ok := FromResponse(nil, "llm.example"); ok {
		t.Error("nil response accepted")
	}
}

func TestBootClockRuns(t *testing.T) {
	a, _, err := bootClock()
	if err != nil {
		t.Fatal(err)
	}
	time.Sleep(20 * time.Millisecond)
	b, _, _ := bootClock()
	if d := b - a; d < 20*time.Millisecond || d > 5*time.Second {
		t.Fatalf("boot clock advanced by %v", d)
	}
}

func TestWrite(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "time-hint")
	for _, epoch := range []int64{1, 1795026000} { // the second replaces the first
		if err := Write(path, Hint{Time: time.Unix(epoch, 0), Boot: 90*time.Second + 7*time.Millisecond, BootID: "b-1", Source: "llm.example"}); err != nil {
			t.Fatal(err)
		}
	}
	data, _ := os.ReadFile(path)
	if !regexp.MustCompile(`^epoch=1795026000\nboottime=90\.007\nboot_id=b-1\nsource=llm\.example\n$`).Match(data) {
		t.Fatalf("content: %q", data)
	}
	if st, _ := os.Stat(path); st.Mode().Perm() != 0o644 {
		t.Fatalf("mode %v", st.Mode())
	}
	if files, _ := os.ReadDir(dir); len(files) != 1 {
		t.Fatalf("temporary file left behind: %v", files)
	}
}
