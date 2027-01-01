package fetch

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"time"
)

// Result describes a completed download.
type Result struct {
	Path   string
	Size   int64
	SHA256 string
	URL    string // final URL after redirects
}

var safeName = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$`)

// target parses and checks a download request without contacting anyone.
func (p *Policy) target(rawURL, name string) (u *url.URL, outName string, dec Decision, err error) {
	u, err = url.Parse(rawURL)
	if err != nil || !u.IsAbs() {
		return nil, "", dec, deny("invalid URL")
	}
	if u.User != nil {
		return nil, "", dec, deny("credentials in URLs are not allowed")
	}
	if name == "" {
		name = path.Base(u.Path)
	}
	if !safeName.MatchString(name) || name == "." || name == ".." {
		return nil, "", dec, deny("output name %q must match [A-Za-z0-9][A-Za-z0-9._+-]*", name)
	}
	dec, err = p.checkURL(u)
	return u, name, dec, err
}

func (p *Policy) checkURL(u *url.URL) (Decision, error) {
	scheme, host, port, err := URLTarget(u)
	if err != nil {
		return Decision{}, deny("%v", err)
	}
	return p.Check(scheme, host, port, u.String())
}

// signedByGitHub reports whether GitHub sends a release file's request on to
// its download servers. That address carries a short-lived token of GitHub's
// own, which looks like a leaked credential.
func signedByGitHub(from, to *url.URL) bool {
	target := func(u *url.URL, hosts ...string) bool {
		scheme, host, port, err := URLTarget(u)
		return err == nil && scheme == "https" && port == 443 && u.User == nil && slices.Contains(hosts, normalizeHost(host))
	}
	return target(from, "github.com") && target(to, "release-assets.githubusercontent.com", "objects.githubusercontent.com")
}

// checkRedirect is checkURL, except that an address signed by GitHub is
// searched for the operator's secrets only. The host must be allowed as ever.
func (p *Policy) checkRedirect(from, to *url.URL) (Decision, error) {
	if !signedByGitHub(from, to) {
		return p.checkURL(to)
	}
	if p.scrubber != nil && p.scrubber.ContainsSecret(to.String()) {
		return Decision{}, deny("URL contains a vault secret")
	}
	return p.Check("https", to.Hostname(), 443, "")
}

// asks reports whether a host needs the operator's approval (ask_unlisted).
func (p *Policy) asks(dec Decision) bool {
	return p.cfg.AskUnlisted && p.cfg.Mode == ModeAny && !dec.Explicit
}

// NeedsApproval reports whether the operator must approve this download, and
// from which host it is. A request that Download would refuse anyway is not
// worth a question: it returns false, and Download gives the reason.
func (p *Policy) NeedsApproval(rawURL, name string) (host string, ask bool) {
	u, _, dec, err := p.target(rawURL, name)
	if err != nil || !p.asks(dec) {
		return "", false
	}
	return normalizeHost(u.Hostname()), true
}

// Download fetches rawURL into destDir/name (name defaults to the last path
// segment). Every redirect hop is re-checked against the policy, the body is
// capped at max_bytes, and the file is written atomically with mode 0644 so
// the worker (UID ula) can read it.
//
// With ask_unlisted, the caller must have the operator's approval if
// NeedsApproval says so. That approval is for one host, so a redirect to
// another host that would need its own is refused.
func (p *Policy) Download(ctx context.Context, rawURL, destDir, name string) (Result, error) {
	u, name, dec, err := p.target(rawURL, name)
	if err != nil {
		return Result{}, err
	}
	reqCtx := withDecision(ctx, dec)
	host := normalizeHost(u.Hostname())
	source := "" // where the file came from, if the last address does not tell

	client := &http.Client{
		Timeout: 30 * time.Minute,
		Transport: &http.Transport{
			Proxy:                 nil,
			DialContext:           p.DialContext,
			ResponseHeaderTimeout: 60 * time.Second,
		},
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			if len(via) >= 5 {
				return deny("too many redirects")
			}
			from := via[len(via)-1].URL
			dec, err := p.checkRedirect(from, req.URL)
			if err != nil {
				return fmt.Errorf("redirect to %s: %w", req.URL.Host, err)
			}
			if to := normalizeHost(req.URL.Hostname()); to != host && p.asks(dec) {
				if signedByGitHub(from, req.URL) {
					return deny("redirect to %s, which the operator has not approved. Only the operator can allow it, in [fetch] allowed_hosts", to)
				}
				return deny("redirect to %s, which the operator has not approved. To ask for it, fetch this URL (with --out): %s", to, req.URL)
			}
			if signedByGitHub(from, req.URL) {
				source = from.String()
			}
			*req = *req.WithContext(withDecision(ctx, dec))
			return nil
		},
	}
	req, err := http.NewRequestWithContext(reqCtx, http.MethodGet, u.String(), nil)
	if err != nil {
		return Result{}, err
	}
	req.Header.Set("User-Agent", "ula-fetch/1")
	resp, err := client.Do(req)
	if err != nil {
		var ue *url.Error
		if errors.As(err, &ue) && errors.Is(ue.Err, ErrDenied) {
			return Result{}, ue.Err
		}
		return Result{}, err
	}
	defer resp.Body.Close()
	if resp.StatusCode < 200 || resp.StatusCode > 299 {
		return Result{}, fmt.Errorf("HTTP %d from %s", resp.StatusCode, resp.Request.URL.Host)
	}
	if resp.ContentLength > p.cfg.MaxBytes {
		return Result{}, deny("download is %d bytes, larger than [fetch] max_bytes (%d)", resp.ContentLength, p.cfg.MaxBytes)
	}

	if err := os.MkdirAll(destDir, 0o755); err != nil {
		return Result{}, err
	}
	tmp, err := os.CreateTemp(destDir, ".fetch-*")
	if err != nil {
		return Result{}, err
	}
	tmpPath := tmp.Name()
	defer os.Remove(tmpPath)
	h := sha256.New()
	n, err := io.Copy(io.MultiWriter(tmp, h), io.LimitReader(resp.Body, p.cfg.MaxBytes+1))
	if err == nil && n > p.cfg.MaxBytes {
		err = deny("download exceeds [fetch] max_bytes (%d)", p.cfg.MaxBytes)
	}
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		return Result{}, err
	}
	if err := os.Chmod(tmpPath, 0o644); err != nil {
		return Result{}, err
	}
	dest := filepath.Join(destDir, name)
	if err := os.Rename(tmpPath, dest); err != nil {
		return Result{}, err
	}
	if source == "" {
		source = resp.Request.URL.String()
	}
	return Result{Path: dest, Size: n, SHA256: hex.EncodeToString(h.Sum(nil)), URL: source}, nil
}
