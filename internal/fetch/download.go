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

// Download fetches rawURL into destDir/name (name defaults to the last path
// segment). Every redirect hop is re-checked against the policy, the body is
// capped at max_bytes, and the file is written atomically with mode 0644 so
// the worker (UID ula) can read it.
func (p *Policy) Download(ctx context.Context, rawURL, destDir, name string) (Result, error) {
	u, err := url.Parse(rawURL)
	if err != nil || !u.IsAbs() {
		return Result{}, deny("invalid URL")
	}
	if u.User != nil {
		return Result{}, deny("credentials in URLs are not allowed")
	}
	if name == "" {
		name = path.Base(u.Path)
	}
	if !safeName.MatchString(name) || name == "." || name == ".." {
		return Result{}, deny("output name %q must match [A-Za-z0-9][A-Za-z0-9._+-]*", name)
	}

	check := func(u *url.URL) (context.Context, error) {
		scheme, host, port, err := URLTarget(u)
		if err != nil {
			return nil, deny("%v", err)
		}
		dec, err := p.Check(scheme, host, port, u.String())
		if err != nil {
			return nil, err
		}
		return withDecision(ctx, dec), nil
	}
	reqCtx, err := check(u)
	if err != nil {
		return Result{}, err
	}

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
			c, err := check(req.URL)
			if err != nil {
				return fmt.Errorf("redirect to %s: %w", req.URL.Host, err)
			}
			*req = *req.WithContext(c)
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
	return Result{Path: dest, Size: n, SHA256: hex.EncodeToString(h.Sum(nil)), URL: resp.Request.URL.String()}, nil
}
