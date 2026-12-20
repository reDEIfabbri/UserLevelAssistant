package fetch

import (
	"context"
	"crypto/tls"
	"errors"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

func portOf(t *testing.T, rawURL string) int {
	t.Helper()
	u, _ := url.Parse(rawURL)
	p, err := strconv.Atoi(u.Port())
	if err != nil {
		t.Fatal(err)
	}
	return p
}

func TestParseConfigFileReadsOnlyFetchSection(t *testing.T) {
	dir := t.TempDir()
	cfgPath := filepath.Join(dir, "config.toml")
	_ = os.WriteFile(cfgPath, []byte(`
[daemon]
mode = "ignored"
[fetch]
mode = "allowlist"   # company mirrors only
allowed_hosts = ["mirror.corp.example", "*.pkg.corp.example", "10.0.0.5"]
allowed_ports = [443, 8443]
allow_plain_http = false
max_bytes = 1048576
proxy_listen = "127.0.0.1:3199"
[display]
max_bytes = 1
`), 0o644)
	cfg, err := ParseConfigFile(cfgPath, DefaultConfig())
	if err != nil {
		t.Fatal(err)
	}
	if cfg.Mode != ModeAllowlist || len(cfg.AllowedHosts) != 3 || cfg.AllowedHosts[1] != "*.pkg.corp.example" ||
		len(cfg.AllowedPorts) != 2 || cfg.AllowPlainHTTP || cfg.MaxBytes != 1048576 || cfg.ProxyListen != "127.0.0.1:3199" {
		t.Fatalf("unexpected config: %+v", cfg)
	}
	_ = os.WriteFile(cfgPath, []byte("[fetch]\nmode = \"wide-open\"\n"), 0o644)
	if _, err := ParseConfigFile(cfgPath, DefaultConfig()); err == nil {
		t.Fatal("invalid mode accepted")
	}
	if cfg, err := ParseConfigFile(filepath.Join(dir, "missing.toml"), DefaultConfig()); err != nil || cfg.Mode != ModeSources {
		t.Fatalf("missing file should yield defaults, got %+v %v", cfg, err)
	}
}

type fakeScrubber struct{ secret string }

func (f fakeScrubber) Scrub(s string) string {
	return strings.ReplaceAll(s, f.secret, "{{ULA_SECRET:x}}")
}

func TestCheckModes(t *testing.T) {
	etc := t.TempDir()
	_ = os.MkdirAll(filepath.Join(etc, "apt", "sources.list.d"), 0o755)
	_ = os.MkdirAll(filepath.Join(etc, "pacman.d"), 0o755)
	_ = os.WriteFile(filepath.Join(etc, "apt", "sources.list"), []byte("deb [arch=amd64 signed-by=/usr/share/keyrings/x.gpg] http://deb.debian.org/debian bookworm main\n# deb http://commented.example/ x y\n"), 0o644)
	_ = os.WriteFile(filepath.Join(etc, "apt", "sources.list.d", "corp.sources"), []byte("Types: deb\nURIs: https://apt.corp.example/debian\nSuites: stable\n"), 0o644)
	_ = os.WriteFile(filepath.Join(etc, "pacman.d", "mirrorlist"), []byte("Server = https://geo.mirror.pkgbuild.com/$repo/os/$arch\n"), 0o644)

	base := DefaultConfig()
	base.EtcRoot = etc
	base.AllowedHosts = []string{"files.corp.example", "*.cdn.example"}

	type tc struct {
		mode, scheme, host string
		port               int
		ok                 bool
	}
	cases := []tc{
		{ModeOff, "https", "deb.debian.org", 443, false},
		{ModeSources, "http", "deb.debian.org", 80, true},
		{ModeSources, "https", "apt.corp.example", 443, true},
		{ModeSources, "https", "geo.mirror.pkgbuild.com", 443, true},
		{ModeSources, "https", "commented.example", 443, false},
		{ModeSources, "https", "files.corp.example", 443, true},
		{ModeSources, "https", "a.b.cdn.example", 443, true},
		{ModeSources, "https", "cdn.example", 443, false}, // wildcard is subdomains only
		{ModeSources, "https", "evil.example", 443, false},
		{ModeAllowlist, "https", "deb.debian.org", 443, false}, // sources ignored
		{ModeAllowlist, "https", "files.corp.example", 443, true},
		{ModeAny, "https", "evil.example", 443, true},
		{ModeAny, "https", "127.0.0.1", 443, false},
		{ModeAny, "https", "10.1.2.3", 443, false},
		{ModeAny, "https", "localhost", 443, false},
		{ModeAny, "https", "evil.example", 22, false}, // port not allowed
		{ModeAny, "ftp", "evil.example", 443, false},
	}
	for _, c := range cases {
		cfg := base
		cfg.Mode = c.mode
		_, err := NewPolicy(cfg, nil).Check(c.scheme, c.host, c.port, "")
		if (err == nil) != c.ok {
			t.Errorf("mode=%s %s://%s:%d: err=%v, want ok=%v", c.mode, c.scheme, c.host, c.port, err, c.ok)
		}
		if err != nil && !errors.Is(err, ErrDenied) {
			t.Errorf("denial must wrap ErrDenied: %v", err)
		}
	}

	noHTTP := base
	noHTTP.AllowPlainHTTP = false
	if _, err := NewPolicy(noHTTP, nil).Check("http", "deb.debian.org", 80, ""); err == nil {
		t.Error("plain http allowed with allow_plain_http=false")
	}
	if _, err := NewPolicy(base, fakeScrubber{"S3cretValue"}).Check("https", "files.corp.example", 443, "https://files.corp.example/x?k=S3cretValue"); err == nil {
		t.Error("URL carrying a vault secret was allowed")
	}
}

// Debian cloud images point apt at mirror lists instead of hosts (found on a
// Debian 13 VM: every download was refused in mode "sources").
func TestDiscoverSourceHostsFollowsAptMirrorLists(t *testing.T) {
	etc := t.TempDir()
	_ = os.MkdirAll(filepath.Join(etc, "apt", "sources.list.d"), 0o755)
	_ = os.MkdirAll(filepath.Join(etc, "apt", "mirrors"), 0o755)
	_ = os.WriteFile(filepath.Join(etc, "apt", "sources.list.d", "debian.sources"), []byte(
		"Types: deb deb-src\nURIs: mirror+file:///etc/apt/mirrors/debian.list\nSuites: trixie\n\n"+
			"Types: deb\nURIs: mirror+file:///etc/apt/mirrors/debian-security.list\nSuites: trixie-security\n"), 0o644)
	_ = os.WriteFile(filepath.Join(etc, "apt", "mirrors", "debian.list"), []byte(
		"# primary\nhttps://deb.debian.org/debian\tpriority:1\nhttp://ftp.example.org/debian\n"), 0o644)
	_ = os.WriteFile(filepath.Join(etc, "apt", "mirrors", "debian-security.list"), []byte("https://security.example.net/debian-security\n"), 0o644)
	_ = os.WriteFile(filepath.Join(etc, "apt", "sources.list"), []byte(
		"deb mirror+https://lists.example.com/ubuntu.txt noble main\n"+
			"deb mirror://mirrors.example.io/mirrors.txt noble main\n"+
			"deb mirror+file:///home/x/evil.list noble main\n"+
			"deb mirror+file:///etc/../home/x/evil.list noble main\n"), 0o644)
	// Where a reader without the /etc/ check would look for them.
	_ = os.MkdirAll(filepath.Join(etc, "home", "x"), 0o755)
	_ = os.WriteFile(filepath.Join(etc, "home", "x", "evil.list"), []byte("https://evil.example/\n"), 0o644)
	got := DiscoverSourceHosts(etc)
	for _, h := range []string{"deb.debian.org", "ftp.example.org", "security.example.net", "lists.example.com", "mirrors.example.io"} {
		if !got[h] {
			t.Errorf("host %s not discovered; got %v", h, got)
		}
	}
	if len(got) != 5 {
		t.Errorf("unexpected hosts (mirror lists outside /etc must not be read): %v", got)
	}
}

func TestDialContextBlocksInternalUnlessExplicit(t *testing.T) {
	ln, _ := net.Listen("tcp", "127.0.0.1:0")
	defer ln.Close()
	pol := NewPolicy(DefaultConfig(), nil)
	if _, err := pol.DialContext(context.Background(), "tcp", ln.Addr().String()); !errors.Is(err, ErrDenied) {
		t.Fatalf("non-explicit dial to loopback: got %v, want ErrDenied", err)
	}
	c, err := pol.DialContext(withDecision(context.Background(), Decision{Explicit: true}), "tcp", ln.Addr().String())
	if err != nil {
		t.Fatalf("explicit dial to loopback failed: %v", err)
	}
	c.Close()
}

func newTestPolicy(t *testing.T, ports ...int) *Policy {
	cfg := DefaultConfig()
	cfg.Mode = ModeAllowlist
	cfg.AllowedHosts = []string{"127.0.0.1"} // test upstreams live on loopback
	cfg.AllowedPorts = ports
	cfg.EtcRoot = t.TempDir()
	cfg.MaxBytes = 1 << 20
	return NewPolicy(cfg, nil)
}

func TestProxyForwardsAllowedGETAndRefusesOthers(t *testing.T) {
	upstream := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.WriteString(w, "pkgdata:"+r.Method)
	}))
	defer upstream.Close()
	tlsUp := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.WriteString(w, "tls-pkgdata")
	}))
	defer tlsUp.Close()

	px := NewProxy(newTestPolicy(t, portOf(t, upstream.URL), portOf(t, tlsUp.URL)))
	px.Logf = nil
	srv := httptest.NewServer(px)
	defer srv.Close()
	proxyURL, _ := url.Parse(srv.URL)
	client := &http.Client{Transport: &http.Transport{
		Proxy:           http.ProxyURL(proxyURL),
		TLSClientConfig: &tls.Config{InsecureSkipVerify: true}, // test certificate
	}}

	resp, err := client.Get(upstream.URL + "/pool/main/x.deb")
	if err != nil {
		t.Fatal(err)
	}
	body, _ := io.ReadAll(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != 200 || string(body) != "pkgdata:GET" {
		t.Fatalf("GET via proxy: %d %q", resp.StatusCode, body)
	}

	resp, err = client.Post(upstream.URL+"/upload", "text/plain", strings.NewReader("exfil"))
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusForbidden {
		t.Fatalf("POST via proxy: got %d, want 403", resp.StatusCode)
	}

	resp, err = client.Get(tlsUp.URL + "/core.db")
	if err != nil {
		t.Fatalf("CONNECT to allowed host failed: %v", err)
	}
	body, _ = io.ReadAll(resp.Body)
	resp.Body.Close()
	if string(body) != "tls-pkgdata" {
		t.Fatalf("CONNECT body %q", body)
	}

	// Port not in allowed_ports -> CONNECT refused.
	strict := NewProxy(newTestPolicy(t, 443))
	strict.Logf = nil
	srv2 := httptest.NewServer(strict)
	defer srv2.Close()
	p2, _ := url.Parse(srv2.URL)
	c2 := &http.Client{Transport: &http.Transport{Proxy: http.ProxyURL(p2), TLSClientConfig: &tls.Config{InsecureSkipVerify: true}}}
	if _, err := c2.Get(tlsUp.URL + "/core.db"); err == nil {
		t.Fatal("CONNECT to non-allowed port succeeded")
	}
}

func TestDownloadChecksRedirectsSizeAndName(t *testing.T) {
	var big = strings.Repeat("A", 2<<20)
	upstream := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/pkg.tar.gz":
			_, _ = io.WriteString(w, "tarball")
		case "/redir":
			http.Redirect(w, r, "https://evil.example/steal", http.StatusFound)
		case "/big":
			_, _ = io.WriteString(w, big)
		}
	}))
	defer upstream.Close()
	pol := newTestPolicy(t, portOf(t, upstream.URL))
	dir := t.TempDir()

	res, err := pol.Download(context.Background(), upstream.URL+"/pkg.tar.gz", dir, "")
	if err != nil {
		t.Fatal(err)
	}
	st, _ := os.Stat(res.Path)
	if res.Size != 7 || len(res.SHA256) != 64 || filepath.Base(res.Path) != "pkg.tar.gz" || st.Mode().Perm() != 0o644 {
		t.Fatalf("unexpected result %+v mode=%v", res, st.Mode())
	}
	if _, err := pol.Download(context.Background(), upstream.URL+"/redir", dir, "x"); !errors.Is(err, ErrDenied) {
		t.Fatalf("redirect to non-allowed host: got %v, want ErrDenied", err)
	}
	if _, err := pol.Download(context.Background(), upstream.URL+"/big", dir, "big"); !errors.Is(err, ErrDenied) {
		t.Fatalf("oversize download: got %v, want ErrDenied", err)
	}
	if _, err := os.Stat(filepath.Join(dir, "big")); err == nil {
		t.Fatal("oversize download left a file behind")
	}
	if _, err := pol.Download(context.Background(), upstream.URL+"/pkg.tar.gz", dir, "../escape"); !errors.Is(err, ErrDenied) {
		t.Fatalf("path traversal name: got %v", err)
	}
	if _, err := pol.Download(context.Background(), "https://evil.example/x", dir, ""); !errors.Is(err, ErrDenied) {
		t.Fatalf("non-allowed host: got %v", err)
	}
}

func TestShippedConfigParses(t *testing.T) {
	cfg, err := ParseConfigFile("../../configs/config.toml", DefaultConfig())
	if err != nil {
		t.Fatal(err)
	}
	if cfg.Mode != ModeSources || cfg.ProxyListen != "127.0.0.1:3142" || len(cfg.AllowedPorts) != 2 || !cfg.AllowPlainHTTP {
		t.Fatalf("shipped [fetch] config: %+v", cfg)
	}
}
