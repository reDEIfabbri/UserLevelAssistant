package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net/http"
	"strings"
	"sync"
	"time"

	"ula/internal/auth"
	"ula/internal/dlp"
	"ula/internal/webui"
)

// renewBefore is how long before its end an access token is replaced.
const renewBefore = 2 * time.Minute

const renewTimeout = 30 * time.Second

// tokenSource returns an access token. rejected is the one that the provider
// has just refused, or "".
type tokenSource = func(ctx context.Context, rejected string) (string, error)

// oauthTokens hands out the access tokens of "ula auth login" and renews them.
type oauthTokens struct {
	mu        sync.Mutex // one renewal at a time: providers accept a refresh token only once
	scrubber  *dlp.Scrubber
	vaultPath string
}

// source returns the function with which an HTTPBrain asks for its token.
func (o *oauthTokens) source(provider string) tokenSource {
	return func(ctx context.Context, rejected string) (string, error) {
		return o.token(ctx, provider, rejected)
	}
}

// choose fills in which login a configuration for "oauth_device" means, if it
// does not say so: the most recent one.
func (o *oauthTokens) choose(cfg webui.BrainConfig) webui.BrainConfig {
	p := strings.ToLower(strings.TrimSpace(cfg.Provider))
	if !strings.EqualFold(strings.TrimSpace(cfg.Backend), "oauth_device") || p != "" && p != "oauth_device" {
		return cfg
	}
	sessions, err := auth.LoadSessions(auth.SessionsPath(o.vaultPath))
	if err != nil {
		log.Printf("oauth: %v", err)
	}
	for p := range sessions { // a login can be removed with "ula secret rm"
		access, refresh := auth.VaultTokenKeys(p)
		if !hasVaultSecret(o.scrubber, access) && !hasVaultSecret(o.scrubber, refresh) {
			delete(sessions, p)
		}
	}
	cfg.Provider = auth.LatestLogin(sessions)
	return cfg
}

// store saves the tokens of a new login together, so that a renewal never mixes
// them with those of the login before.
func (o *oauthTokens) store(provider string, tok auth.TokenResponse, s auth.Session) error {
	o.mu.Lock()
	defer o.mu.Unlock()
	if provider == "" || tok.AccessToken == "" {
		return errors.New("provider and access token are required")
	}
	if err := auth.ValidateTokenURL(s.TokenURL); err != nil {
		return err
	}
	accessName, refreshName := auth.VaultTokenKeys(provider)
	if err := o.scrubber.SetSecret(accessName, tok.AccessToken); err != nil {
		return err
	}
	if tok.RefreshToken == "" {
		o.scrubber.RemoveSecret(refreshName)
	} else if err := o.scrubber.SetSecret(refreshName, tok.RefreshToken); err != nil {
		return err
	}
	if err := o.scrubber.SaveVault(o.vaultPath); err != nil {
		return err
	}
	return auth.SaveSession(auth.SessionsPath(o.vaultPath), provider, s)
}

// handleOpLogin takes the result of "ula auth login".
func (d *Daemon) handleOpLogin(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		Provider string             `json:"provider"`
		Token    auth.TokenResponse `json:"token"`
		Session  auth.Session       `json:"session"`
	}
	if err := json.NewDecoder(io.LimitReader(r.Body, 64*1024)).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	provider := strings.ToLower(strings.TrimSpace(req.Provider))
	if err := d.logins.store(provider, req.Token, req.Session); err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	d.rebuildBrainFromVault()
	d.refreshContextFiles()
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "provider": provider}, d.scrubber)
}

// token returns an access token for provider. rejected is a token that the
// provider has just refused, or "".
func (o *oauthTokens) token(ctx context.Context, provider, rejected string) (string, error) {
	o.mu.Lock()
	defer o.mu.Unlock()
	accessName, refreshName := auth.VaultTokenKeys(provider)
	access, refresh := vaultSecretValue(o.scrubber, accessName), vaultSecretValue(o.scrubber, refreshName)
	again := fmt.Sprintf("run: ula auth login %s", provider)
	if access == "" && refresh == "" {
		return "", fmt.Errorf("not logged in to %s; %s", provider, again)
	}
	path := auth.SessionsPath(o.vaultPath)
	sessions, err := auth.LoadSessions(path)
	if err != nil {
		log.Printf("oauth: %v", err)
	}
	s, known := sessions[provider]
	now := time.Now()
	refused := access == "" || access == rejected
	if !refused && (s.ExpiresAt.IsZero() || now.Add(renewBefore).Before(s.ExpiresAt)) {
		return access, nil // also when another request has renewed it meanwhile
	}
	if refresh == "" || !known {
		if !refused && now.Before(s.ExpiresAt) {
			return access, nil
		}
		return "", fmt.Errorf("%w: %s cannot be renewed; %s", auth.ErrLoginExpired, provider, again)
	}

	// A cancelled task must not stop this halfway: the provider may already have
	// replaced the refresh token.
	ctx, cancel := context.WithTimeout(context.WithoutCancel(ctx), renewTimeout)
	defer cancel()
	tok, err := auth.RefreshAccessToken(ctx, auth.DeviceConfig{Provider: provider, ClientID: s.ClientID, TokenURL: s.TokenURL}, refresh)
	if err != nil {
		if errors.Is(err, auth.ErrLoginExpired) {
			return "", fmt.Errorf("%s: %w; %s", provider, err, again)
		}
		if !refused && now.Before(s.ExpiresAt) {
			log.Printf("oauth: could not renew the login of %s yet: %s", provider, o.scrubber.Scrub(err.Error()))
			return access, nil
		}
		return "", fmt.Errorf("renew the login of %s: %w", provider, err)
	}
	// The old refresh token may be worthless now, so use the new ones even if
	// they cannot be written to the disk.
	err = o.scrubber.SetSecret(accessName, tok.AccessToken)
	if err == nil && tok.RefreshToken != "" {
		err = o.scrubber.SetSecret(refreshName, tok.RefreshToken)
	}
	if err != nil {
		return "", fmt.Errorf("renew the login of %s: %w", provider, err)
	}
	if err := o.scrubber.SaveVault(o.vaultPath); err != nil {
		log.Printf("oauth: the renewed login of %s is not saved: %v", provider, err)
	}
	if err := auth.SaveSession(path, provider, s.Renewed(tok, now)); err != nil {
		log.Printf("oauth: %v", err)
	}
	log.Printf("oauth: renewed the login of %s", provider)
	return tok.AccessToken, nil
}
