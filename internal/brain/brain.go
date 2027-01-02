package brain

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"

	ulactx "ula/internal/context"
	"ula/internal/dlp"
	"ula/internal/history"
	"ula/internal/timehint"
)

// ErrQuotaExceeded indicates an HTTP 429 or local rolling-window quota hit.
type ErrQuotaExceeded struct {
	RetryAfter time.Duration
	Detail     string
}

func (e *ErrQuotaExceeded) Error() string {
	if e.RetryAfter > 0 {
		return fmt.Sprintf("quota exceeded (retry after %s): %s", e.RetryAfter, e.Detail)
	}
	return fmt.Sprintf("quota exceeded: %s", e.Detail)
}

// Decision is the structured single-action JSON contract returned by a BrainBackend.
type Decision struct {
	Thought       string   `json:"thought"`
	Tool          string   `json:"tool,omitempty"`
	Args          []string `json:"args,omitempty"`
	Done          bool     `json:"done"`
	Summary       string   `json:"summary,omitempty"`
	NeedsApproval bool     `json:"needs_approval,omitempty"`
	GUIMode       bool     `json:"gui,omitempty"`
}

// Request carries the sanitized turn context to a BrainBackend.
type Request struct {
	TaskID   string
	Goal     string
	Step     int
	Prompt   ulactx.AssembledPrompt
	LastTool string
	LastExit int
	LastOut  string
	// OnTime, if set, gets the time from each certificate-verified HTTPS
	// response of the backend.
	OnTime func(timehint.Hint)
	// Record, if set, stores each attempt before it is sent, and its answer.
	// If it fails, nothing is sent and no other backend is tried.
	Record history.Recorder
}

// record stores an attempt with req.Record, if set, and runs it.
func record(req Request, sent history.Sent, run func(*history.Answer) (Decision, error)) (Decision, error) {
	if req.Record == nil {
		return run(&history.Answer{})
	}
	finish, err := req.Record(sent)
	if err != nil {
		return Decision{}, err
	}
	a := history.Answer{Host: sent.Host}
	dec, err := run(&a)
	a.Err = err
	if werr := finish(a); werr != nil {
		return Decision{}, werr
	}
	return dec, err
}

// Backend selects the next single helper call or marks a task complete.
type Backend interface {
	Name() string
	Decide(ctx context.Context, req Request) (Decision, error)
}

// DemoBrain is an offline deterministic planner for POC demonstrations and automated testing.
type DemoBrain struct{}

func NewDemoBrain() *DemoBrain {
	return &DemoBrain{}
}

// demoFirmwareArgs parses "install firmware <abs-path> as <rel-name>".
func demoFirmwareArgs(goal string) (src, dest string) {
	f := strings.Fields(goal)
	for i, w := range f {
		if strings.HasPrefix(w, "/") && src == "" {
			src = w
		}
		if w == "as" && i+1 < len(f) {
			dest = f[i+1]
		}
	}
	return src, dest
}

// demoArchivePath returns the first absolute .deb / .pkg.tar.* path in goal.
func demoArchivePath(goal string) string {
	for _, f := range strings.Fields(goal) {
		f = strings.Trim(f, "\"'`,;")
		if strings.HasPrefix(f, "/") && (strings.HasSuffix(f, ".deb") || strings.Contains(f, ".pkg.tar")) {
			return f
		}
	}
	return ""
}

func (b *DemoBrain) Name() string {
	return "demo"
}

// Decide follows the scripted demo. The scripts end with a fixed success
// summary, so when the last helper failed the summary says that instead
// (found in the VM run: a failed ula-pkg-local install ended as "installed").
func (b *DemoBrain) Decide(ctx context.Context, req Request) (Decision, error) {
	dec, err := b.decide(ctx, req)
	if err == nil && dec.Done && req.LastExit != 0 && req.LastTool != "" && req.LastTool != "verifier" {
		dec.Summary = fmt.Sprintf("Stopped: the last step (%s) failed with exit code %d, so this was not completed; see the task log. The demo script does not retry.",
			req.LastTool, req.LastExit)
	}
	return dec, err
}

func (b *DemoBrain) decide(_ context.Context, req Request) (Decision, error) {
	lower := strings.ToLower(req.Goal)

	// Full workstation inspection + :99 interactive GUI rescue workflow (8 steps).
	if strings.Contains(lower, "tour") || strings.Contains(lower, "workstation") ||
		strings.Contains(lower, "rescue") || strings.Contains(lower, "full") {
		switch req.Step {
		case 1:
			return Decision{Thought: "Capture host hardware/ISA/kernel FactSheet.", Tool: "ula-hw-probe", Args: []string{"--kv"}}, nil
		case 2:
			return Decision{Thought: "Inspect PCI bus devices and link widths.", Tool: "ula-pci-diag", Args: []string{"--all"}}, nil
		case 3:
			return Decision{Thought: "Check active network interfaces, routes, and DNS.", Tool: "ula-net-diag", Args: []string{"ifaces"}}, nil
		case 4:
			return Decision{Thought: "Inspect live X11 windows on virtual display :99.", Tool: "ula-see", Args: []string{"--tree"}, GUIMode: true}, nil
		case 5:
			return Decision{Thought: "Inspect accessible GUI control widgets on :99.", Tool: "ula-see", Args: []string{"--widgets"}, GUIMode: true}, nil
		case 6:
			return Decision{Thought: "Move with human kinematics to #3 Run Diagnostics and click.", Tool: "ula-gui", Args: []string{"--trace-kinematics", "click", "#3"}, GUIMode: true}, nil
		case 7:
			return Decision{Thought: "Move with human kinematics to #4 Restart Audio PipeWire and click.", Tool: "ula-gui", Args: []string{"--trace-kinematics", "click", "#4"}, GUIMode: true}, nil
		case 8:
			return Decision{Thought: "Move with human kinematics to #1 Apply and click.", Tool: "ula-gui", Args: []string{"--trace-kinematics", "click", "#1"}, GUIMode: true}, nil
		default:
			return Decision{
				Thought: "Full workstation diagnostic and :99 GUI action sequence completed.",
				Done:    true,
				Summary: fmt.Sprintf("Completed 8-step workstation rescue & live GUI sequence (last=%s rc=%d).", req.LastTool, req.LastExit),
				GUIMode: true,
			}, nil
		}
	}

	// Key generation on the root side: only public material comes back.
	if strings.Contains(lower, "wireguard key") {
		switch req.Step {
		case 1:
			return Decision{Thought: "Generate the WireGuard keypair as root; only the public key is returned.", Tool: "ula-cert-op", Args: []string{"wireguard-gen", "--iface", "wg0"}}, nil
		case 2:
			return Decision{Thought: "Read back the public key (no approval needed).", Tool: "ula-cert-op", Args: []string{"pubinfo", "--type", "wireguard", "--name", "wg0"}}, nil
		default:
			return Decision{
				Thought: "WireGuard key ready.",
				Done:    true,
				Summary: fmt.Sprintf("Generated the wg0 keypair via ula-cert-op; the private key stayed on the root side (rc=%d).", req.LastExit),
			}, nil
		}
	}

	// Firmware file: inspect it, then install it into <fw root>/updates/
	// (ulad re-inspects, shows provenance and pins the SHA-256).
	if strings.Contains(lower, "install firmware") {
		if src, dest := demoFirmwareArgs(req.Goal); src != "" && dest != "" {
			switch req.Step {
			case 1:
				return Decision{Thought: "Inspect the firmware file before asking to install it.", Tool: "ula-fw-install", Args: []string{"inspect", "--dest", dest, src}}, nil
			case 2:
				return Decision{Thought: "Install the inspected firmware (always needs operator approval).", Tool: "ula-fw-install", Args: []string{"install", "--dest", dest, src}}, nil
			default:
				return Decision{
					Thought: "Firmware install finished.",
					Done:    true,
					Summary: fmt.Sprintf("Inspected and installed the firmware via ula-fw-install (rc=%d).", req.LastExit),
				}, nil
			}
		}
	}

	// Locally built package: inspect it, then install it (ulad re-inspects,
	// pins the SHA-256 and shows the report in the approval request).
	if strings.Contains(lower, "local package") {
		if archive := demoArchivePath(req.Goal); archive != "" {
			switch req.Step {
			case 1:
				return Decision{Thought: "Inspect the locally built package before asking to install it.", Tool: "ula-pkg-local", Args: []string{"inspect", archive}}, nil
			case 2:
				return Decision{Thought: "Install the inspected package (always needs operator approval).", Tool: "ula-pkg-local", Args: []string{"install", archive}}, nil
			default:
				return Decision{
					Thought: "Local package install finished.",
					Done:    true,
					Summary: fmt.Sprintf("Inspected and installed the local package via ula-pkg-local (rc=%d).", req.LastExit),
				}, nil
			}
		}
	}

	// Boot settings: patch /etc/default/grub, then regenerate grub.cfg.
	if strings.Contains(lower, "grub") {
		switch req.Step {
		case 1:
			return Decision{Thought: "Snapshot /etc before changing boot settings.", Tool: "ula-etc-snapshot", Args: []string{"commit", "--reason", "pre-grub"}}, nil
		case 2:
			return Decision{Thought: "Write the new /etc/default/grub (validated line by line).", Tool: "ula-etc-patch",
				Args: []string{"--target", "default/grub", "--template", "grub_demo.tmpl", "--mode", "0644"}}, nil
		case 3:
			return Decision{Thought: "Regenerate grub.cfg so the change takes effect.", Tool: "ula-etc-patch", Args: []string{"--grub-rebuild"}}, nil
		default:
			return Decision{
				Thought: "Boot settings updated.",
				Done:    true,
				Summary: fmt.Sprintf("Patched /etc/default/grub and rebuilt grub.cfg via ula-etc-patch (rc=%d).", req.LastExit),
			}, nil
		}
	}

	// Interactive approval / Tier C demonstration workflow.
	if strings.Contains(lower, "install") || strings.Contains(lower, "package") || strings.Contains(lower, "approve") {
		switch req.Step {
		case 1:
			return Decision{
				Thought: "Probe host hardware and OS facts before evaluating package install.",
				Tool:    "ula-hw-probe",
				Args:    []string{"--kv"},
			}, nil
		case 2:
			return Decision{
				Thought:       "Stage Tier C package installation requiring explicit operator approval.",
				Tool:          "ula-pkg-install",
				Args:          []string{"install", "--dry-run", "--", "pipewire"},
				NeedsApproval: true,
			}, nil
		default:
			return Decision{
				Thought: "Approved package dry-run/install verified.",
				Done:    true,
				Summary: fmt.Sprintf("Verified host facts and executed ula-pkg-install (rc=%d).", req.LastExit),
			}, nil
		}
	}

	// Secret-safe Tier C template patch workflow.
	if strings.Contains(lower, "patch") || strings.Contains(lower, "wifi") || strings.Contains(lower, "secret") {
		switch req.Step {
		case 1:
			return Decision{
				Thought: "Snapshot baseline config state before applying template patch.",
				Tool:    "ula-etc-snapshot",
				Args:    []string{"commit", "--reason", "pre-wifi-patch"},
			}, nil
		case 2:
			return Decision{
				Thought: "Apply secret-substituted config template via ula-etc-patch without exposing plaintext.",
				Tool:    "ula-etc-patch",
				Args:    []string{"--target", "wpa_supplicant.conf", "--template", "wifi_demo.tmpl", "--mode", "0600"},
			}, nil
		default:
			return Decision{
				Thought: "Template patch succeeded without secret leakage.",
				Done:    true,
				Summary: fmt.Sprintf("Snapshotted and patched config via ula-etc-patch (rc=%d).", req.LastExit),
			}, nil
		}
	}

	// GUI accessibility + human-kinematics mouse arc workflow.
	if strings.Contains(lower, "gui") || strings.Contains(lower, "click") || strings.Contains(lower, "mouse") || strings.Contains(lower, "window") {
		switch req.Step {
		case 1:
			return Decision{
				Thought: "Inspect accessibility widgets on :99 via ula-see.",
				Tool:    "ula-see",
				Args:    []string{"--widgets"},
				GUIMode: true,
			}, nil
		case 2:
			return Decision{
				Thought: "Move and click target widget #1 using curved Fitts-law mouse arc.",
				Tool:    "ula-gui",
				Args:    []string{"--trace-kinematics", "click", "#1"},
				GUIMode: true,
			}, nil
		default:
			return Decision{
				Thought: "Widget inspection and human-kinematics GUI click completed.",
				Done:    true,
				Summary: fmt.Sprintf("Inspected GUI widgets via ula-see and clicked #1 via ula-gui (rc=%d).", req.LastExit),
				GUIMode: true,
			}, nil
		}
	}

	// Wiki/documentation proxy workflow.
	if strings.Contains(lower, "doc") || strings.Contains(lower, "wiki") {
		switch req.Step {
		case 1:
			return Decision{
				Thought: "Fetch section outline from curated doc proxy without exposing host network.",
				Tool:    "ula-doc",
				Args:    []string{"wiki", "arch", "PipeWire"},
			}, nil
		default:
			return Decision{
				Thought: "Documentation lookup complete.",
				Done:    true,
				Summary: fmt.Sprintf("Fetched curated documentation via ula-doc (rc=%d).", req.LastExit),
			}, nil
		}
	}

	// Network & socket audit workflow (4 steps).
	if strings.Contains(lower, "net") || strings.Contains(lower, "network") ||
		strings.Contains(lower, "socket") || strings.Contains(lower, "firewall") {
		switch req.Step {
		case 1:
			return Decision{Thought: "Inspect network interfaces, routes, and resolv.conf.", Tool: "ula-net-diag", Args: []string{"ifaces"}}, nil
		case 2:
			return Decision{Thought: "Inspect listening TCP and active UDP sockets.", Tool: "ula-net-diag", Args: []string{"sockets"}}, nil
		case 3:
			return Decision{Thought: "Inspect :99 control panel widgets.", Tool: "ula-see", Args: []string{"--widgets"}, GUIMode: true}, nil
		case 4:
			return Decision{Thought: "Click #5 Verify & Lock Firewall with curved kinematics.", Tool: "ula-gui", Args: []string{"--trace-kinematics", "click", "#5"}, GUIMode: true}, nil
		default:
			return Decision{
				Thought: "Network & socket audit and GUI verification complete.",
				Done:    true,
				Summary: fmt.Sprintf("Audited network interfaces/sockets and verified firewall panel (#5 rc=%d).", req.LastExit),
				GUIMode: true,
			}, nil
		}
	}

	// Default diagnostic slice: hw-probe -> dmesg -> done.
	switch req.Step {
	case 1:
		return Decision{
			Thought: "Capture compact hardware and OS fingerprint via ula-hw-probe.",
			Tool:    "ula-hw-probe",
			Args:    []string{"--kv"},
		}, nil
	case 2:
		return Decision{
			Thought: "Inspect recent kernel ring buffer diagnostics via ula-dmesg.",
			Tool:    "ula-dmesg",
			Args:    []string{"--tail", "40"},
		}, nil
	default:
		return Decision{
			Thought: "Hardware probe and kernel log checks completed.",
			Done:    true,
			Summary: fmt.Sprintf("Completed hardware probe and kernel diagnostic check (last=%s rc=%d).", req.LastTool, req.LastExit),
		}, nil
	}
}

// HTTPConfig configures an OpenAI-compatible HTTP backend (http_api or local_lan).
type HTTPConfig struct {
	Name    string
	BaseURL string
	APIKey  string
	// Token replaces APIKey for a login whose token changes. It gets the token
	// that the provider has just refused, or "".
	Token          func(ctx context.Context, rejected string) (string, error)
	Model          string
	StrictLocalLLM bool
	MaxRPM         int
	RequestTimeout time.Duration
	Scrubber       *dlp.Scrubber
	Client         *http.Client
}

// HTTPBrain calls an OpenAI-compatible /v1/chat/completions endpoint with DLP checks and 429 handling.
type HTTPBrain struct {
	cfg    HTTPConfig
	mu     sync.Mutex
	stamps []time.Time
}

func NewHTTPBrain(cfg HTTPConfig) (*HTTPBrain, error) {
	if cfg.BaseURL == "" {
		return nil, fmt.Errorf("HTTPBrain requires BaseURL")
	}
	if cfg.Model == "" {
		cfg.Model = "default"
	}
	if cfg.RequestTimeout <= 0 {
		cfg.RequestTimeout = 30 * time.Second
	}
	if cfg.Client == nil {
		cfg.Client = &http.Client{Timeout: cfg.RequestTimeout}
	}
	if cfg.Scrubber == nil {
		cfg.Scrubber = dlp.NewScrubber()
	}
	if cfg.StrictLocalLLM {
		if err := ValidateLocalEndpoint(cfg.BaseURL); err != nil {
			return nil, fmt.Errorf("strict_local_llm blocked endpoint %q: %w", cfg.BaseURL, err)
		}
	}
	return &HTTPBrain{cfg: cfg}, nil
}

func (h *HTTPBrain) Name() string {
	if h.cfg.Name != "" {
		return h.cfg.Name
	}
	return "http_api"
}

// ValidateLocalEndpoint ensures strict_local_llm only talks to loopback, RFC1918, ULA, or Tailscale CGNAT.
func ValidateLocalEndpoint(rawURL string) error {
	u, err := url.Parse(rawURL)
	if err != nil {
		return err
	}
	host := u.Hostname()
	if host == "" {
		return fmt.Errorf("missing hostname")
	}
	if strings.EqualFold(host, "localhost") || strings.HasSuffix(strings.ToLower(host), ".local") {
		return nil
	}
	ip := net.ParseIP(host)
	if ip == nil {
		ips, err := net.LookupIP(host)
		if err != nil || len(ips) == 0 {
			return fmt.Errorf("host %q did not resolve to a local/RFC1918 address", host)
		}
		for _, resolved := range ips {
			if !isLocalOrPrivateIP(resolved) {
				return fmt.Errorf("resolved IP %s is not loopback or private", resolved.String())
			}
		}
		return nil
	}
	if !isLocalOrPrivateIP(ip) {
		return fmt.Errorf("IP %s is not loopback or private/RFC1918", ip.String())
	}
	return nil
}

func isLocalOrPrivateIP(ip net.IP) bool {
	if ip.IsLoopback() || ip.IsPrivate() || ip.IsLinkLocalUnicast() {
		return true
	}
	// Check Tailscale CGNAT 100.64.0.0/10.
	_, cgnat, _ := net.ParseCIDR("100.64.0.0/10")
	return cgnat.Contains(ip)
}

func (h *HTTPBrain) checkAndRecordRPM() (time.Duration, bool) {
	if h.cfg.MaxRPM <= 0 {
		return 0, true
	}
	h.mu.Lock()
	defer h.mu.Unlock()

	now := time.Now()
	cutoff := now.Add(-1 * time.Minute)
	kept := h.stamps[:0]
	for _, ts := range h.stamps {
		if ts.After(cutoff) {
			kept = append(kept, ts)
		}
	}
	h.stamps = kept
	if len(h.stamps) >= h.cfg.MaxRPM {
		wait := h.stamps[0].Add(time.Minute).Sub(now)
		if wait < time.Second {
			wait = time.Second
		}
		return wait, false
	}
	h.stamps = append(h.stamps, now)
	return 0, true
}

// ResolveChatCompletionsURL normalizes OpenAI-compatible provider base URLs
// (OpenAI /v1, Gemini /v1beta/openai, OpenRouter /api/v1, Ollama /v1 or root)
// into a concrete /chat/completions endpoint without duplicating version suffixes.
func ResolveChatCompletionsURL(baseURL string) string {
	endpoint := strings.TrimRight(strings.TrimSpace(baseURL), "/")
	if endpoint == "" {
		return ""
	}
	if strings.HasSuffix(endpoint, "/chat/completions") {
		return endpoint
	}
	if strings.HasSuffix(endpoint, "/v1") ||
		strings.HasSuffix(endpoint, "/api/v1") ||
		strings.HasSuffix(endpoint, "/v1beta/openai") {
		return endpoint + "/chat/completions"
	}
	return endpoint + "/v1/chat/completions"
}

// ProviderDefaults returns default base URL, default model, vault secret key name,
// and strict_local_llm enforcement for known LLM brain providers.
func ProviderDefaults(provider string) (baseURL, defaultModel, vaultSecretName string, strictLocal bool) {
	switch strings.ToLower(strings.TrimSpace(provider)) {
	case "gemini":
		return "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-3.8-flash", "gemini_api_key", false
	case "openai":
		return "https://api.openai.com/v1", "gpt-6-luna", "openai_api_key", false
	case "openrouter":
		return "https://openrouter.ai/api/v1", "~anthropic/claude-sonnet-latest", "openrouter_api_key", false
	case "local_lan":
		return "http://127.0.0.1:11434/v1", "qwen2.5-coder:7b", "llm_api_key", true
	default:
		return "", "gpt-6-luna", "llm_api_key", false
	}
}

// ProviderModelBuckets returns ordered unique model names for quota-bucket rotation.
// Providers such as Google AI Studio track rate/daily quotas separately per model family,
// so chaining buckets lets FailoverBrain rotate cleanly when one bucket hits HTTP 429.
func ProviderModelBuckets(provider, primaryModel string) []string {
	primaryModel = strings.TrimSpace(primaryModel)
	var defaults []string
	switch strings.ToLower(strings.TrimSpace(provider)) {
	case "gemini":
		defaults = []string{"gemini-3.8-flash", "gemini-3.5-flash-lite"}
	case "openrouter":
		// Providers of free models may log prompts or train on them, so a paid
		// model is never replaced by a free one, nor a free one by a paid one.
		if strings.HasSuffix(primaryModel, ":free") {
			defaults = []string{"~z-ai/glm-latest:free", "google/gemma-4-31b-it:free"}
		} else {
			defaults = []string{"~anthropic/claude-sonnet-latest", "~anthropic/claude-haiku-latest"}
		}
	}
	var out []string
	seen := make(map[string]bool)
	add := func(m string) {
		m = strings.TrimSpace(m)
		if m != "" && !seen[m] {
			seen[m] = true
			out = append(out, m)
		}
	}
	add(primaryModel)
	if primaryModel == "" {
		_, defModel, _, _ := ProviderDefaults(provider)
		add(defModel)
	}
	for _, m := range defaults {
		add(m)
	}
	return out
}

func (h *HTTPBrain) Decide(ctx context.Context, req Request) (Decision, error) {
	if h.cfg.StrictLocalLLM {
		if err := ValidateLocalEndpoint(h.cfg.BaseURL); err != nil {
			return Decision{}, err
		}
	}
	if wait, ok := h.checkAndRecordRPM(); !ok {
		return Decision{}, &ErrQuotaExceeded{
			RetryAfter: wait,
			Detail:     fmt.Sprintf("local rolling window RPM=%d exceeded", h.cfg.MaxRPM),
		}
	}

	msgs := make([]ulactx.PromptMessage, len(req.Prompt.Messages))
	for i, m := range req.Prompt.Messages {
		msgs[i] = ulactx.PromptMessage{
			Role:    m.Role,
			Content: h.cfg.Scrubber.Scrub(m.Content),
		}
	}

	payload := map[string]any{
		"model":    h.cfg.Model,
		"messages": msgs,
	}
	// Current models of the cloud providers refuse a temperature; local ones
	// need a low one to keep to the answer format.
	if ValidateLocalEndpoint(h.cfg.BaseURL) == nil {
		payload["temperature"] = 0.1
	}
	body, err := json.Marshal(payload)
	if err != nil {
		return Decision{}, err
	}

	endpoint := ResolveChatCompletionsURL(h.cfg.BaseURL)
	sentTo, err := url.Parse(endpoint)
	if err != nil {
		return Decision{}, err
	}
	sent := history.Sent{Backend: h.Name(), Model: h.cfg.Model, Host: sentTo.Hostname(), Messages: msgs}
	return record(req, sent, func(a *history.Answer) (Decision, error) {
		return h.send(ctx, req, endpoint, sentTo.Hostname(), body, a)
	})
}

// send makes one attempt and notes in a what came back.
func (h *HTTPBrain) send(ctx context.Context, req Request, endpoint, host string, body []byte, a *history.Answer) (Decision, error) {
	resp, err := h.post(ctx, endpoint, body)
	if err != nil {
		return Decision{}, err
	}
	defer resp.Body.Close()
	a.Status = &resp.StatusCode
	if resp.Request != nil && resp.Request.URL != nil { // differs after a redirect
		a.Host = resp.Request.URL.Hostname()
	}
	if req.OnTime != nil { // before reading the body, which can take long
		if hint, ok := timehint.FromResponse(resp, host); ok {
			req.OnTime(hint)
		}
	}

	respBytes, err := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	a.Text = string(respBytes) // replaced below by the text of the model
	if err != nil {
		return Decision{}, err
	}

	if resp.StatusCode == http.StatusTooManyRequests {
		retryAfter := parseRetryAfterBody(resp.Header.Get("Retry-After"), respBytes)
		return Decision{}, &ErrQuotaExceeded{
			RetryAfter: retryAfter,
			Detail:     strings.TrimSpace(string(respBytes)),
		}
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		return Decision{}, fmt.Errorf("LLM HTTP %d: %s", resp.StatusCode, strings.TrimSpace(string(respBytes)))
	}

	var parsed struct {
		Choices []struct {
			Message struct {
				Content string `json:"content"`
			} `json:"message"`
		} `json:"choices"`
	}
	if err := json.Unmarshal(respBytes, &parsed); err != nil {
		return Decision{}, fmt.Errorf("invalid LLM JSON envelope: %w", err)
	}
	if len(parsed.Choices) == 0 {
		return Decision{}, errors.New("LLM response contained zero choices")
	}
	a.Text = parsed.Choices[0].Message.Content
	return ParseDecision(a.Text)
}

// post sends the request, and once more with a renewed token if the provider
// refuses the one of a login.
func (h *HTTPBrain) post(ctx context.Context, endpoint string, body []byte) (*http.Response, error) {
	key, rejected := h.cfg.APIKey, ""
	for {
		if h.cfg.Token != nil {
			var err error
			if key, err = h.cfg.Token(ctx, rejected); err != nil {
				return nil, err
			}
		}
		httpReq, err := http.NewRequestWithContext(ctx, http.MethodPost, endpoint, bytes.NewReader(body))
		if err != nil {
			return nil, err
		}
		httpReq.Header.Set("Content-Type", "application/json")
		if key != "" {
			httpReq.Header.Set("Authorization", "Bearer "+key)
		}
		resp, err := h.cfg.Client.Do(httpReq)
		if err != nil || resp.StatusCode != http.StatusUnauthorized || h.cfg.Token == nil || rejected != "" {
			return resp, err
		}
		resp.Body.Close()
		rejected = key
	}
}

func parseRetryAfter(hdr string) time.Duration {
	hdr = strings.TrimSpace(hdr)
	if hdr == "" {
		return 2 * time.Second
	}
	if secs, err := strconv.Atoi(hdr); err == nil && secs >= 0 {
		return time.Duration(secs) * time.Second
	}
	if d, err := time.ParseDuration(hdr); err == nil && d > 0 {
		return d
	}
	return 2 * time.Second
}

func parseRetryAfterBody(hdr string, body []byte) time.Duration {
	if strings.TrimSpace(hdr) != "" {
		return parseRetryAfter(hdr)
	}
	raw := string(body)
	if idx := strings.Index(raw, `"retryDelay"`); idx >= 0 {
		rest := raw[idx+len(`"retryDelay"`):]
		if q1 := strings.IndexByte(rest, '"'); q1 >= 0 {
			rest = rest[q1+1:]
			if q2 := strings.IndexByte(rest, '"'); q2 > 0 {
				if d, err := time.ParseDuration(strings.TrimSpace(rest[:q2])); err == nil && d > 0 {
					return d
				}
			}
		}
	}
	return 2 * time.Second
}

// ParseDecision extracts a JSON Decision, tolerating fenced ```json wrappers,
// CLI JSON envelopes ({"response":"..."} / {"result":"..."}),
// and both full schema fields and compact {"t":"...","cmd":[...],"done":false}.
func ParseDecision(raw string) (Decision, error) {
	return parseDecisionDepth(raw, 0)
}

type rawDecisionPayload struct {
	Decision
	T        string   `json:"t"`
	Cmd      []string `json:"cmd"`
	Response string   `json:"response"`
	Result   string   `json:"result"`
}

func extractJSONObjectCandidates(raw string) []string {
	var candidates []string
	seen := make(map[string]bool)
	add := func(s string) {
		s = strings.TrimSpace(s)
		if len(s) >= 2 && s[0] == '{' && s[len(s)-1] == '}' && !seen[s] {
			seen[s] = true
			candidates = append(candidates, s)
		}
	}

	// 1. Extract any fenced ```json ... ``` or ``` ... ``` blocks anywhere in the response.
	rem := raw
	for {
		idx := strings.Index(rem, "```")
		if idx < 0 {
			break
		}
		afterOpen := rem[idx+3:]
		if nl := strings.IndexByte(afterOpen, '\n'); nl >= 0 {
			afterOpen = afterOpen[nl+1:]
		}
		closeIdx := strings.Index(afterOpen, "```")
		if closeIdx < 0 {
			break
		}
		add(afterOpen[:closeIdx])
		rem = afterOpen[closeIdx+3:]
	}

	// 2. Scan for balanced top-level JSON objects while skipping {{...}} placeholders.
	inStr := false
	esc := false
	depth := 0
	objStart := -1
	for i := 0; i < len(raw); i++ {
		c := raw[i]
		if inStr {
			if esc {
				esc = false
				continue
			}
			if c == '\\' {
				esc = true
				continue
			}
			if c == '"' {
				inStr = false
			}
			continue
		}
		if depth == 0 && c == '{' && i+1 < len(raw) && raw[i+1] == '{' {
			if endPh := strings.Index(raw[i+2:], "}}"); endPh >= 0 {
				i += 2 + endPh + 1
				continue
			}
		}
		switch c {
		case '"':
			if depth > 0 {
				inStr = true
			}
		case '{':
			if depth == 0 {
				objStart = i
			}
			depth++
		case '}':
			if depth > 0 {
				depth--
				if depth == 0 && objStart >= 0 {
					add(raw[objStart : i+1])
					objStart = -1
				}
			}
		}
	}
	return candidates
}

// errNoAction makes FailoverBrain ask again, instead of ending the task with an
// empty tool name.
var errNoAction = errors.New("the answer names no tool and is not done")

func parseDecisionDepth(raw string, depth int) (Decision, error) {
	trimmed := strings.TrimSpace(raw)
	candidates := extractJSONObjectCandidates(trimmed)
	if len(candidates) == 0 && trimmed != "" {
		candidates = []string{trimmed}
	}

	// Some models send the thought and the action as two objects. Take the first
	// object that acts (a tool, or done); never more than one action per answer.
	var lastErr error
	var thought string
	for _, cand := range candidates {
		var payload rawDecisionPayload
		if err := json.Unmarshal([]byte(cand), &payload); err != nil {
			lastErr = err
			continue
		}
		if depth < 2 && payload.Tool == "" && !payload.Done && len(payload.Cmd) == 0 && payload.Thought == "" && payload.T == "" {
			for _, inner := range []string{strings.TrimSpace(payload.Response), strings.TrimSpace(payload.Result)} {
				if inner == "" {
					continue
				}
				dec, err := parseDecisionDepth(inner, depth+1)
				if err == nil {
					return dec, nil
				}
				lastErr = err
			}
			continue
		}
		d := payload.Decision
		if d.Thought == "" && payload.T != "" {
			d.Thought = payload.T
		}
		if d.Done && d.Summary == "" && payload.T != "" {
			d.Summary = payload.T
		}
		if d.Tool == "" && len(payload.Cmd) > 0 {
			d.Tool = payload.Cmd[0]
			if len(payload.Cmd) > 1 {
				d.Args = payload.Cmd[1:]
			}
		}
		if strings.TrimSpace(d.Tool) == "" && !d.Done {
			if d.Thought == "" && d.Summary == "" {
				lastErr = errors.New("JSON object contained no Decision fields")
				continue
			}
			if thought == "" {
				thought = d.Thought
			}
			lastErr = errNoAction
			continue
		}
		if d.Thought == "" {
			d.Thought = thought
		}
		return d, nil
	}
	if lastErr == nil {
		lastErr = errors.New("empty Decision response")
	}
	return Decision{}, fmt.Errorf("malformed Decision JSON: %w", lastErr)
}

func isAuthFailureError(err error) bool {
	if err == nil {
		return false
	}
	low := strings.ToLower(err.Error())
	return strings.Contains(low, "http 401") ||
		strings.Contains(low, "http 403") ||
		strings.Contains(low, "authentication required") ||
		strings.Contains(low, "please visit the url to log in") ||
		strings.Contains(low, "oauth2/auth") ||
		strings.Contains(low, "not logged in") ||
		strings.Contains(low, "invalid api key")
}

// FailoverBrain chains multiple BrainBackends, sleeping on short 429 windows or falling back on errors.
type FailoverBrain struct {
	mu           sync.Mutex
	Backends     []Backend
	MaxSleep429  time.Duration
	SleepFunc    func(ctx context.Context, d time.Duration) error
	LastBackend  string
	lastTaskID   string
	disabledAuth map[string]bool
}

func NewFailoverBrain(maxSleep429 time.Duration, backends ...Backend) *FailoverBrain {
	return &FailoverBrain{
		Backends:     backends,
		MaxSleep429:  maxSleep429,
		SleepFunc:    sleepWithContext,
		disabledAuth: make(map[string]bool),
	}
}

func (f *FailoverBrain) Name() string {
	return "failover"
}

func (f *FailoverBrain) Decide(ctx context.Context, req Request) (Decision, error) {
	if len(f.Backends) == 0 {
		return Decision{}, errors.New("no brain backends configured")
	}
	sleepFn := f.SleepFunc
	if sleepFn == nil {
		sleepFn = sleepWithContext
	}

	f.mu.Lock()
	if req.TaskID != "" && req.TaskID != f.lastTaskID {
		f.lastTaskID = req.TaskID
		f.disabledAuth = make(map[string]bool)
	}
	active := make([]Backend, 0, len(f.Backends))
	for _, b := range f.Backends {
		if !f.disabledAuth[b.Name()] {
			active = append(active, b)
		}
	}
	if len(active) == 0 {
		active = append(active, f.Backends...)
	}
	f.mu.Unlock()

	var primaryErr error
	var firstQuotaErr *ErrQuotaExceeded
	var lastErr error
	for idx, b := range active {
		maxAttempts := 1
		if len(active) == 1 {
			maxAttempts = 4
		}
		for attempt := 0; attempt < maxAttempts; attempt++ {
			dec, err := b.Decide(ctx, req)
			if err == nil {
				f.mu.Lock()
				f.LastBackend = b.Name()
				f.mu.Unlock()
				return dec, nil
			}
			lastErr = err
			if idx == 0 {
				primaryErr = err
			}
			var werr *history.WriteError
			if errors.As(err, &werr) {
				return Decision{}, err
			}
			var qerr *ErrQuotaExceeded
			if errors.As(err, &qerr) && firstQuotaErr == nil {
				firstQuotaErr = qerr
			}
			if isAuthFailureError(err) && len(f.Backends) > 1 {
				f.mu.Lock()
				if f.disabledAuth == nil {
					f.disabledAuth = make(map[string]bool)
				}
				f.disabledAuth[b.Name()] = true
				f.mu.Unlock()
			}
			if len(active) > 1 {
				break
			}
			if qerr != nil {
				wait := qerr.RetryAfter
				if wait <= 0 {
					wait = 2 * time.Second
				}
				if f.MaxSleep429 > 0 && wait > f.MaxSleep429 {
					break
				}
				if sErr := sleepFn(ctx, wait); sErr != nil {
					return Decision{}, sErr
				}
				continue
			}
			if attempt == 0 {
				if sErr := sleepFn(ctx, 500*time.Millisecond); sErr != nil {
					return Decision{}, sErr
				}
				continue
			}
			break
		}
	}
	if firstQuotaErr != nil {
		var lq *ErrQuotaExceeded
		if !errors.As(lastErr, &lq) {
			return Decision{}, fmt.Errorf("all brain backends failed (fallback error: %v): %w", lastErr, firstQuotaErr)
		}
	}
	if primaryErr != nil && lastErr != primaryErr {
		return Decision{}, fmt.Errorf("all brain backends failed (primary %s: %v): %w", active[0].Name(), primaryErr, lastErr)
	}
	return Decision{}, fmt.Errorf("all brain backends failed: %w", lastErr)
}

// CLIBridgeConfig configures an external local CLI LLM bridge (e.g. ollama, gemini, claude).
type CLIBridgeConfig struct {
	Name     string
	Binary   string
	Args     []string
	Timeout  time.Duration
	Scrubber *dlp.Scrubber
}

// CLIBridgeBrain executes a local CLI tool with scrubbed prompt stdin and parses JSON Decision output.
type CLIBridgeBrain struct {
	cfg CLIBridgeConfig
}

func NewCLIBridgeBrain(cfg CLIBridgeConfig) (*CLIBridgeBrain, error) {
	bin := strings.TrimSpace(cfg.Binary)
	if bin == "" {
		return nil, fmt.Errorf("cli_bridge requires a binary path or name")
	}
	base := strings.ToLower(filepath.Base(bin))
	switch base {
	case "sh", "bash", "dash", "zsh", "ash", "ksh", "csh":
		return nil, fmt.Errorf("cli_bridge blocks interactive shell interpreter %q", base)
	}
	if cfg.Timeout <= 0 {
		cfg.Timeout = 45 * time.Second
	}
	if cfg.Scrubber == nil {
		cfg.Scrubber = dlp.NewScrubber()
	}
	return &CLIBridgeBrain{cfg: cfg}, nil
}

func (c *CLIBridgeBrain) Name() string {
	if c.cfg.Name != "" {
		return c.cfg.Name
	}
	return "cli_bridge"
}

// NormalizeCLIBridgeArgs ensures headless non-interactive flags are present when
// invoking known subscription CLIs (agy, claude, codex, ollama, legacy gemini) via cli_bridge.
func NormalizeCLIBridgeArgs(binary string, args []string) []string {
	base := strings.ToLower(strings.TrimSpace(filepath.Base(binary)))
	hasFlag := func(slice []string, flags ...string) bool {
		for _, a := range slice {
			for _, f := range flags {
				if a == f || strings.HasPrefix(a, f+"=") {
					return true
				}
			}
		}
		return false
	}
	out := append([]string(nil), args...)
	switch base {
	case "agy", "antigravity":
		if !hasFlag(out, "--sandbox") {
			out = append([]string{"--sandbox"}, out...)
		}
		foundPromptFlag := false
		for i := 0; i < len(out); i++ {
			if out[i] == "-p" || out[i] == "--print" || out[i] == "--prompt" {
				if i == len(out)-1 {
					out = append(out, "{{PROMPT}}")
				} else if out[i+1] == "" {
					out[i+1] = "{{PROMPT}}"
				}
				foundPromptFlag = true
				break
			}
			for _, f := range []string{"-p=", "--print=", "--prompt="} {
				if strings.HasPrefix(out[i], f) {
					if len(out[i]) == len(f) {
						out[i] = f + "{{PROMPT}}"
					}
					foundPromptFlag = true
					break
				}
			}
			if foundPromptFlag {
				break
			}
		}
		if !foundPromptFlag {
			out = append(out, "-p", "{{PROMPT}}")
		}
	case "gemini":
		if !hasFlag(out, "-p", "--prompt") {
			out = append([]string{"-p", ""}, out...)
		}
	case "claude":
		if !hasFlag(out, "--tools") {
			out = append(out, "--tools", "")
		}
		if !hasFlag(out, "--output-format") {
			out = append(out, "--output-format", "json")
		}
		if !hasFlag(out, "-p", "--print") {
			out = append([]string{"-p"}, out...)
		}
	case "codex":
		if len(out) == 0 {
			out = []string{"exec", "-"}
		} else if !hasFlag(out, "exec", "e") && out[0] != "exec" && out[0] != "-" {
			out = append([]string{"exec"}, out...)
		}
	case "ollama":
		if len(out) == 0 {
			out = []string{"run", "qwen2.5-coder:7b"}
		}
	}
	return out
}

func filterCLIBridgeEnv(environ []string) []string {
	filtered := make([]string, 0, len(environ))
	for _, entry := range environ {
		if strings.HasPrefix(entry, "GEMINI_API_KEY=") ||
			strings.HasPrefix(entry, "GOOGLE_API_KEY=") ||
			strings.HasPrefix(entry, "DBUS_SESSION_BUS_ADDRESS=") {
			continue
		}
		filtered = append(filtered, entry)
	}
	return filtered
}

func isCLIQuotaError(msg string) bool {
	low := strings.ToLower(msg)
	return strings.Contains(low, "429") ||
		strings.Contains(low, "rate limit") ||
		strings.Contains(low, "rate_limit") ||
		strings.Contains(low, "quota") ||
		strings.Contains(low, "resourceexhausted") ||
		strings.Contains(low, "resource_exhausted") ||
		strings.Contains(low, "too many requests")
}

func (c *CLIBridgeBrain) Decide(ctx context.Context, req Request) (Decision, error) {
	msgs := make([]ulactx.PromptMessage, len(req.Prompt.Messages))
	for i, m := range req.Prompt.Messages {
		msgs[i] = ulactx.PromptMessage{Role: m.Role, Content: c.cfg.Scrubber.Scrub(m.Content)}
	}
	sent := history.Sent{Backend: c.Name(), Program: filepath.Base(c.cfg.Binary), Messages: msgs}
	return record(req, sent, func(a *history.Answer) (Decision, error) { return c.run(ctx, msgs, a) })
}

// run makes one attempt and notes in a what came back.
func (c *CLIBridgeBrain) run(ctx context.Context, msgs []ulactx.PromptMessage, a *history.Answer) (Decision, error) {
	callCtx, cancel := context.WithTimeout(ctx, c.cfg.Timeout)
	defer cancel()

	var promptBuf strings.Builder
	for _, m := range msgs {
		promptBuf.WriteString("[")
		promptBuf.WriteString(strings.ToUpper(m.Role))
		promptBuf.WriteString("]\n")
		promptBuf.WriteString(m.Content)
		promptBuf.WriteString("\n\n")
	}

	promptStr := promptBuf.String()
	normArgs := NormalizeCLIBridgeArgs(c.cfg.Binary, c.cfg.Args)
	runArgs := make([]string, len(normArgs))
	usedArgPrompt := false
	for i, a := range normArgs {
		if strings.Contains(a, "{{PROMPT}}") {
			usedArgPrompt = true
			runArgs[i] = strings.ReplaceAll(a, "{{PROMPT}}", promptStr)
		} else {
			runArgs[i] = a
		}
	}

	cmd := exec.CommandContext(callCtx, c.cfg.Binary, runArgs...)
	cmd.Env = filterCLIBridgeEnv(os.Environ())
	if !usedArgPrompt {
		cmd.Stdin = strings.NewReader(promptStr)
	}
	var stdoutBuf, stderrBuf bytes.Buffer
	cmd.Stdout = &stdoutBuf
	cmd.Stderr = &stderrBuf
	err := cmd.Run()

	stdoutStr := stdoutBuf.String()
	a.Text = stdoutStr
	if cmd.ProcessState != nil {
		code := cmd.ProcessState.ExitCode()
		a.Status = &code
	}
	combined := strings.TrimSpace(stdoutStr + "\n" + stderrBuf.String())
	scrubbedCombined := c.cfg.Scrubber.Scrub(combined)
	if err != nil {
		if isCLIQuotaError(scrubbedCombined + " " + err.Error()) {
			return Decision{}, &ErrQuotaExceeded{
				RetryAfter: 2 * time.Second,
				Detail:     scrubbedCombined,
			}
		}
		return Decision{}, fmt.Errorf("cli_bridge %s failed: %w (%s)", c.cfg.Binary, err, scrubbedCombined)
	}
	dec, pErr := ParseDecision(stdoutStr)
	if pErr != nil && strings.TrimSpace(stderrBuf.String()) != "" {
		if dec2, pErr2 := ParseDecision(combined); pErr2 == nil {
			a.Text = combined
			return dec2, nil
		}
	}
	if pErr != nil && isCLIQuotaError(scrubbedCombined) {
		return Decision{}, &ErrQuotaExceeded{
			RetryAfter: 2 * time.Second,
			Detail:     scrubbedCombined,
		}
	}
	if pErr != nil {
		return Decision{}, fmt.Errorf("cli_bridge %s non-JSON response (%w): %s", c.cfg.Binary, pErr, scrubbedCombined)
	}
	return dec, nil
}

func sleepWithContext(ctx context.Context, d time.Duration) error {
	timer := time.NewTimer(d)
	defer timer.Stop()
	select {
	case <-ctx.Done():
		return ctx.Err()
	case <-timer.C:
		return nil
	}
}
