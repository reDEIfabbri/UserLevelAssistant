package auth

import (
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"time"
)

// ErrLoginExpired means that the provider no longer accepts the stored login.
var ErrLoginExpired = errors.New("login expired")

// Session holds what ulad needs to renew a login, apart from the tokens
// themselves, which are in the vault. Nothing in it is secret.
type Session struct {
	TokenURL  string    `json:"token_url"`
	ClientID  string    `json:"client_id"`
	ExpiresAt time.Time `json:"expires_at"` // zero: unknown
	LoginAt   time.Time `json:"login_at"`
}

// NewSession describes a login that was just made with cfg.
func NewSession(cfg DeviceConfig, tok TokenResponse, now time.Time) Session {
	return Session{TokenURL: cfg.TokenURL, ClientID: cfg.ClientID, ExpiresAt: expiry(tok, now), LoginAt: now.UTC()}
}

// Renewed is s after its access token was replaced by tok.
func (s Session) Renewed(tok TokenResponse, now time.Time) Session {
	s.ExpiresAt = expiry(tok, now)
	return s
}

func expiry(tok TokenResponse, now time.Time) time.Time {
	if tok.ExpiresIn <= 0 {
		return time.Time{}
	}
	return now.Add(time.Duration(tok.ExpiresIn) * time.Second).UTC()
}

// SessionsPath is the sessions file that belongs to a vault file.
func SessionsPath(vaultPath string) string {
	return filepath.Join(filepath.Dir(vaultPath), "oauth-sessions.json")
}

// LoadSessions returns the sessions by provider; a missing file is no error.
func LoadSessions(path string) (map[string]Session, error) {
	out := map[string]Session{}
	raw, err := os.ReadFile(path)
	if errors.Is(err, os.ErrNotExist) {
		return out, nil
	}
	if err != nil {
		return out, err
	}
	if err := json.Unmarshal(raw, &out); err != nil {
		return map[string]Session{}, fmt.Errorf("%s: %w", path, err)
	}
	return out, nil
}

// SaveSession adds or replaces the session of provider.
func SaveSession(path, provider string, s Session) error {
	provider = strings.ToLower(strings.TrimSpace(provider))
	if provider == "" {
		return errors.New("provider is required")
	}
	if err := ValidateTokenURL(s.TokenURL); err != nil {
		return err
	}
	all, err := LoadSessions(path)
	if err != nil {
		return err
	}
	all[provider] = s
	raw, err := json.MarshalIndent(all, "", "  ")
	if err != nil {
		return err
	}
	tmp, err := os.CreateTemp(filepath.Dir(path), ".oauth-*") // mode 0600
	if err != nil {
		return err
	}
	_, err = tmp.Write(append(raw, '\n'))
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err == nil {
		err = os.Rename(tmp.Name(), path)
	}
	if err != nil {
		os.Remove(tmp.Name())
	}
	return err
}

// LatestLogin is the provider with the most recent login, or "".
func LatestLogin(all map[string]Session) string {
	best := ""
	for p, s := range all {
		if best == "" || s.LoginAt.After(all[best].LoginAt) || s.LoginAt.Equal(all[best].LoginAt) && p < best {
			best = p
		}
	}
	return best
}

// ValidateTokenURL refuses addresses to which a refresh token must not be sent.
func ValidateTokenURL(raw string) error {
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" || u.User != nil {
		return errors.New("invalid token URL")
	}
	ip := net.ParseIP(u.Hostname())
	if u.Scheme == "https" || u.Scheme == "http" && (u.Hostname() == "localhost" || ip != nil && ip.IsLoopback()) {
		return nil
	}
	return errors.New("the token URL must use https")
}
