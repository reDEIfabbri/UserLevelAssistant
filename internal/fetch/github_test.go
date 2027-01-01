package fetch

import (
	"errors"
	"net/url"
	"strings"
	"testing"

	"ula/internal/dlp"
)

// GitHub signs the address of a release file with a token of its own. Only that
// redirect may carry one, and never one of the operator's secrets.
func TestGitHubReleaseRedirect(t *testing.T) {
	s := dlp.NewScrubber()
	if err := s.SetSecret("wifi", "correct-horse-battery"); err != nil {
		t.Fatal(err)
	}
	jwt := "jwt=eyJ" + strings.Repeat("a", 30) + ".eyJ" + strings.Repeat("b", 30) + "." + strings.Repeat("c", 43)
	hosts := []string{"github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com", "cdn.example"}
	pol := NewPolicy(Config{Mode: ModeAllowlist, AllowedHosts: hosts, AllowedPorts: []int{80, 443, 8443}, AllowPlainHTTP: true}, s)
	const from, to = "https://github.com/o/r/releases/download/v1/x.tar.gz", "https://release-assets.githubusercontent.com/a/b?"
	for _, c := range []struct {
		name, from, to string
		ok             bool
	}{
		{"GitHub's token", from, to + jwt, true},
		{"the older server", from, "https://objects.githubusercontent.com/a?" + jwt, true},
		{"no token, another host", from, "https://cdn.example/a", true},
		{"a stored secret", from, to + "x=correct-horse-battery&" + jwt, false},
		{"a stored secret in Base64", from, to + "x=Y29ycmVjdC1ob3JzZS1iYXR0ZXJ5", false},
		{"from another site", "https://cdn.example/x", to + jwt, false},
		{"from a subdomain", "https://gist.github.com/x", to + jwt, false},
		{"from plain http", "http://github.com/x", to + jwt, false},
		{"to another site", from, "https://cdn.example/a?" + jwt, false},
		{"back to GitHub", from, "https://github.com/a?" + jwt, false},
		{"to another GitHub host", from, "https://raw.githubusercontent.com/a?" + jwt, false},
		{"to a similar name", from, "https://release-assets.githubusercontent.com.cdn.example/a?" + jwt, false},
		{"to plain http", from, "http://release-assets.githubusercontent.com/a?" + jwt, false},
		{"to another port", from, "https://release-assets.githubusercontent.com:8443/a?" + jwt, false},
		{"with a login", from, "https://u:p@release-assets.githubusercontent.com/a?" + jwt, false},
	} {
		f, _ := url.Parse(c.from)
		u, _ := url.Parse(c.to)
		if _, err := pol.checkRedirect(f, u); (err == nil) != c.ok || (err != nil && !errors.Is(err, ErrDenied)) {
			t.Errorf("%s: %v", c.name, err)
		}
	}

	// Asked for directly, the token is refused, and the host must be allowed.
	if _, _, _, err := pol.target(to+jwt, "x"); !errors.Is(err, ErrDenied) {
		t.Errorf("entered address with a token: %v", err)
	}
	f, _ := url.Parse(from)
	u, _ := url.Parse(to + jwt)
	pol = NewPolicy(Config{Mode: ModeAllowlist, AllowedHosts: []string{"github.com"}, AllowedPorts: []int{443}}, s)
	if _, err := pol.checkRedirect(f, u); !errors.Is(err, ErrDenied) {
		t.Errorf("host that is not allowed: %v", err)
	}
}
