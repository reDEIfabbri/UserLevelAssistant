package auth

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"
	"time"
)

// DeviceConfig configures an RFC 8628 OAuth 2.0 Device Authorization Grant client.
type DeviceConfig struct {
	Provider      string
	ClientID      string
	Scope         string
	DeviceAuthURL string
	TokenURL      string
	Client        *http.Client
}

// DeviceCodeResponse holds the server's device authorization prompt metadata.
type DeviceCodeResponse struct {
	DeviceCode              string `json:"device_code"`
	UserCode                string `json:"user_code"`
	VerificationURI         string `json:"verification_uri"`
	VerificationURIComplete string `json:"verification_uri_complete,omitempty"`
	ExpiresIn               int    `json:"expires_in"`
	Interval                int    `json:"interval"`
}

// TokenResponse holds OAuth access/refresh credentials returned on authorization or refresh.
type TokenResponse struct {
	AccessToken  string `json:"access_token"`
	RefreshToken string `json:"refresh_token,omitempty"`
	TokenType    string `json:"token_type,omitempty"`
	ExpiresIn    int    `json:"expires_in,omitempty"`
	Scope        string `json:"scope,omitempty"`
}

// ProviderOAuthPreset returns known RFC 8628 endpoints for supported subscription/API providers.
func ProviderOAuthPreset(provider string) DeviceConfig {
	switch strings.ToLower(strings.TrimSpace(provider)) {
	case "github":
		return DeviceConfig{
			Provider:      "github",
			Scope:         "read:user",
			DeviceAuthURL: "https://github.com/login/device/code",
			TokenURL:      "https://github.com/login/oauth/access_token",
		}
	case "openai":
		return DeviceConfig{
			Provider:      "openai",
			Scope:         "openid profile email offline_access",
			DeviceAuthURL: "https://auth.openai.com/oauth/device/code",
			TokenURL:      "https://auth.openai.com/oauth/token",
		}
	case "gemini", "google":
		return DeviceConfig{
			Provider:      "gemini",
			Scope:         "openid email https://www.googleapis.com/auth/generative-language.retriever",
			DeviceAuthURL: "https://oauth2.googleapis.com/device/code",
			TokenURL:      "https://oauth2.googleapis.com/token",
		}
	case "openrouter":
		return DeviceConfig{
			Provider:      "openrouter",
			Scope:         "openid offline_access",
			DeviceAuthURL: "https://openrouter.ai/api/v1/auth/device/code",
			TokenURL:      "https://openrouter.ai/api/v1/auth/device/token",
		}
	default:
		return DeviceConfig{Provider: strings.ToLower(strings.TrimSpace(provider))}
	}
}

// VaultTokenKeys returns the vault key names used for a provider's OAuth tokens.
func VaultTokenKeys(provider string) (accessKey, refreshKey string) {
	p := strings.ToLower(strings.TrimSpace(provider))
	if p == "" {
		p = "default"
	}
	return p + "_oauth_access_token", p + "_oauth_refresh_token"
}

func httpClient(c *http.Client) *http.Client {
	if c != nil {
		return c
	}
	return &http.Client{Timeout: 15 * time.Second}
}

// RequestDeviceCode starts RFC 8628 device authorization against DeviceAuthURL.
func RequestDeviceCode(ctx context.Context, cfg DeviceConfig) (DeviceCodeResponse, error) {
	if strings.TrimSpace(cfg.DeviceAuthURL) == "" {
		return DeviceCodeResponse{}, errors.New("device_auth_url is required")
	}
	if strings.TrimSpace(cfg.ClientID) == "" {
		return DeviceCodeResponse{}, errors.New("client_id is required")
	}
	form := url.Values{}
	form.Set("client_id", cfg.ClientID)
	if cfg.Scope != "" {
		form.Set("scope", cfg.Scope)
	}

	req, err := http.NewRequestWithContext(ctx, http.MethodPost, cfg.DeviceAuthURL, strings.NewReader(form.Encode()))
	if err != nil {
		return DeviceCodeResponse{}, err
	}
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("Accept", "application/json")

	resp, err := httpClient(cfg.Client).Do(req)
	if err != nil {
		return DeviceCodeResponse{}, err
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, 256*1024))
	if err != nil {
		return DeviceCodeResponse{}, err
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		return DeviceCodeResponse{}, fmt.Errorf("device code request failed (HTTP %d): %s", resp.StatusCode, strings.TrimSpace(string(raw)))
	}
	var out DeviceCodeResponse
	if err := json.Unmarshal(raw, &out); err != nil {
		return DeviceCodeResponse{}, fmt.Errorf("parse device code response: %w", err)
	}
	if out.DeviceCode == "" || out.UserCode == "" {
		return DeviceCodeResponse{}, errors.New("device code response missing device_code or user_code")
	}
	if out.Interval <= 0 {
		out.Interval = 5
	}
	if out.ExpiresIn <= 0 {
		out.ExpiresIn = 600
	}
	return out, nil
}

// PollDeviceToken polls TokenURL per RFC 8628 until an access token is returned, denied, or expired.
func PollDeviceToken(ctx context.Context, cfg DeviceConfig, deviceCode string, intervalSec, expiresInSec int) (TokenResponse, error) {
	if strings.TrimSpace(cfg.TokenURL) == "" {
		return TokenResponse{}, errors.New("token_url is required")
	}
	if strings.TrimSpace(deviceCode) == "" {
		return TokenResponse{}, errors.New("device_code is required")
	}
	if intervalSec <= 0 {
		intervalSec = 5
	}
	if expiresInSec <= 0 {
		expiresInSec = 600
	}
	interval := time.Duration(intervalSec) * time.Second
	deadline := time.Now().Add(time.Duration(expiresInSec) * time.Second)

	for {
		form := url.Values{}
		form.Set("client_id", cfg.ClientID)
		form.Set("device_code", deviceCode)
		form.Set("grant_type", "urn:ietf:params:oauth:grant-type:device_code")

		req, err := http.NewRequestWithContext(ctx, http.MethodPost, cfg.TokenURL, strings.NewReader(form.Encode()))
		if err != nil {
			return TokenResponse{}, err
		}
		req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
		req.Header.Set("Accept", "application/json")

		resp, err := httpClient(cfg.Client).Do(req)
		if err != nil {
			return TokenResponse{}, err
		}
		raw, readErr := io.ReadAll(io.LimitReader(resp.Body, 256*1024))
		resp.Body.Close()
		if readErr != nil {
			return TokenResponse{}, readErr
		}

		var body struct {
			TokenResponse
			Error            string `json:"error"`
			ErrorDescription string `json:"error_description"`
		}
		if err := json.Unmarshal(raw, &body); err != nil {
			return TokenResponse{}, fmt.Errorf("parse token response (HTTP %d): %w", resp.StatusCode, err)
		}

		if body.AccessToken != "" && body.Error == "" {
			return body.TokenResponse, nil
		}

		switch body.Error {
		case "authorization_pending":
		case "slow_down":
			interval += 5 * time.Second
		case "expired_token":
			return TokenResponse{}, errors.New("device authorization code expired")
		case "access_denied":
			return TokenResponse{}, errors.New("user denied device authorization")
		case "":
			if resp.StatusCode < 200 || resp.StatusCode >= 300 {
				return TokenResponse{}, fmt.Errorf("token poll failed (HTTP %d): %s", resp.StatusCode, strings.TrimSpace(string(raw)))
			}
			return TokenResponse{}, errors.New("token response missing access_token")
		default:
			if body.ErrorDescription != "" {
				return TokenResponse{}, fmt.Errorf("oauth error %s: %s", body.Error, body.ErrorDescription)
			}
			return TokenResponse{}, fmt.Errorf("oauth error: %s", body.Error)
		}

		if !time.Now().Add(interval).Before(deadline) {
			return TokenResponse{}, errors.New("device authorization timed out waiting for approval")
		}
		timer := time.NewTimer(interval)
		select {
		case <-ctx.Done():
			timer.Stop()
			return TokenResponse{}, ctx.Err()
		case <-timer.C:
		}
	}
}

// RefreshAccessToken exchanges an OAuth refresh_token for a new access_token.
// It returns ErrLoginExpired when the provider does not accept it any more.
func RefreshAccessToken(ctx context.Context, cfg DeviceConfig, refreshToken string) (TokenResponse, error) {
	if err := ValidateTokenURL(cfg.TokenURL); err != nil {
		return TokenResponse{}, err
	}
	if strings.TrimSpace(refreshToken) == "" {
		return TokenResponse{}, errors.New("refresh_token is required")
	}
	form := url.Values{}
	if cfg.ClientID != "" {
		form.Set("client_id", cfg.ClientID)
	}
	form.Set("grant_type", "refresh_token")
	form.Set("refresh_token", refreshToken)

	req, err := http.NewRequestWithContext(ctx, http.MethodPost, cfg.TokenURL, strings.NewReader(form.Encode()))
	if err != nil {
		return TokenResponse{}, err
	}
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	req.Header.Set("Accept", "application/json")

	// The refresh token must not follow a redirect to another host.
	client := *httpClient(cfg.Client)
	client.CheckRedirect = func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }
	resp, err := client.Do(req)
	if err != nil {
		return TokenResponse{}, err
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, 256*1024))
	if err != nil {
		return TokenResponse{}, err
	}
	var out struct {
		TokenResponse
		Error            string `json:"error"`
		ErrorDescription string `json:"error_description"`
	}
	if err := json.Unmarshal(raw, &out); err != nil {
		return TokenResponse{}, fmt.Errorf("parse refresh response (HTTP %d): %w", resp.StatusCode, err)
	}
	if out.Error == "invalid_grant" {
		return TokenResponse{}, ErrLoginExpired
	}
	if out.Error != "" {
		return TokenResponse{}, fmt.Errorf("refresh failed %s: %s", out.Error, out.ErrorDescription)
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 || out.AccessToken == "" {
		return TokenResponse{}, fmt.Errorf("refresh failed (HTTP %d): %s", resp.StatusCode, strings.TrimSpace(string(raw)))
	}
	return out.TokenResponse, nil
}
