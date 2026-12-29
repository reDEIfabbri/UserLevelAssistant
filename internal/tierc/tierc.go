// Package tierc defines the Tier C (root helper) set and the wire protocol
// between ulad and ula-tierc-broker.
package tierc

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"strings"
	"time"

	"ula/internal/ipc"
)

// Helpers lists every Tier C helper. Only ula-tierc-broker runs these as root,
// and only on behalf of ulad; UID ula (the AI worker) can never invoke them.
var Helpers = map[string]bool{
	"ula-etc-snapshot": true,
	"ula-etc-patch":    true,
	"ula-pkg-install":  true,
	"ula-pkg-local":    true,
	"ula-fw-install":   true,
	"ula-cert-op":      true,
	"ula-fsck":         true,
	// Specified for Milestone 3, not built yet. Root is required (module
	// loading, mount(2)); ulad always asks the operator before ula-kmod.
	"ula-kmod":      true,
	"ula-mount-ctl": true,
}

// IsTierC reports whether tool (a bare helper name) is a Tier C helper.
func IsTierC(tool string) bool { return Helpers[tool] }

// Request is one Tier C job sent from ulad to the broker.
type Request struct {
	Tool       string   `json:"tool"`
	Args       []string `json:"args"`
	Env        []string `json:"env,omitempty"`
	TimeoutSec int      `json:"timeout_sec,omitempty"`
}

// Result is the broker's answer.
type Result struct {
	Output   string `json:"output"`
	ExitCode int    `json:"exit_code"`
}

// allowedEnv lists the only environment variables passed to root helpers.
// Everything else (LD_*, ULA_VAULT_PATH, ULA_TEST_*, ...) is dropped.
var allowedEnv = map[string]bool{
	"ULA_TASK_DIR": true,
	"LANG":         true,
	"LC_ALL":       true,
}

// SanitizeEnv builds the fixed root environment for a Tier C helper.
func SanitizeEnv(in []string) []string {
	out := []string{
		"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
		"HOME=/root",
		"DEBIAN_FRONTEND=noninteractive",
		"APT_LISTCHANGES_FRONTEND=none",
		"NEEDRESTART_MODE=a",
	}
	for _, kv := range in {
		k, _, ok := strings.Cut(kv, "=")
		if ok && allowedEnv[k] {
			out = append(out, kv)
		}
	}
	return out
}

// ProxyEnv returns the proxy variables that point apt, pacman (libcurl),
// git and curl at ulad's fetch proxy. proxyURL must be http://<loopback>:<port>;
// anything else yields no variables (package jobs then stay offline).
func ProxyEnv(proxyURL string) []string {
	u, err := url.Parse(strings.TrimSpace(proxyURL))
	if err != nil || u.Scheme != "http" || u.Port() == "" || u.Path != "" && u.Path != "/" || u.User != nil {
		return nil
	}
	if ip := net.ParseIP(u.Hostname()); ip == nil || !ip.IsLoopback() {
		return nil
	}
	p := "http://" + u.Host
	return []string{
		"http_proxy=" + p, "https_proxy=" + p, "HTTP_PROXY=" + p, "HTTPS_PROXY=" + p,
		"no_proxy=", "NO_PROXY=",
	}
}

// Client talks to ula-tierc-broker over its Unix socket.
type Client struct {
	http *http.Client
}

// NewClient returns a broker client for sockPath.
func NewClient(sockPath string) *Client {
	return &Client{http: ipc.NewUnixClient(sockPath)}
}

// Exec runs one Tier C job through the broker.
func (c *Client) Exec(req Request) (Result, error) {
	body, err := json.Marshal(req)
	if err != nil {
		return Result{}, err
	}
	timeout := time.Duration(req.TimeoutSec+10) * time.Second
	if req.TimeoutSec <= 0 {
		timeout = 70 * time.Second
	}
	httpReq, err := http.NewRequest(http.MethodPost, "http://unix/v1/exec", bytes.NewReader(body))
	if err != nil {
		return Result{}, err
	}
	httpReq.Header.Set("Content-Type", "application/json")
	client := *c.http
	client.Timeout = timeout
	resp, err := client.Do(httpReq)
	if err != nil {
		return Result{}, fmt.Errorf("tier C broker unreachable: %w", err)
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, 4<<20))
	if err != nil {
		return Result{}, err
	}
	if resp.StatusCode != http.StatusOK {
		return Result{}, fmt.Errorf("tier C broker HTTP %d: %s", resp.StatusCode, strings.TrimSpace(string(raw)))
	}
	var res Result
	if err := json.Unmarshal(raw, &res); err != nil {
		return Result{}, err
	}
	return res, nil
}
