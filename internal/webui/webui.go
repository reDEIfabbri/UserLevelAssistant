package webui

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"ula/internal/auth"
	"ula/internal/dlp"
	"ula/internal/helpers"
	"ula/internal/replay"
	"ula/internal/stream"
)

// TaskSnapshot represents scrubbed read-only task state rendered in the Web UI.
type TaskSnapshot struct {
	ID              string `json:"id"`
	Goal            string `json:"goal"`
	State           string `json:"state"`
	Backend         string `json:"backend"`
	Step            int    `json:"step"`
	LastTool        string `json:"last_tool,omitempty"`
	Summary         string `json:"summary,omitempty"`
	PendingApproval bool   `json:"pending_approval"`
	PendingCommand  string `json:"pending_command,omitempty"`
	// PendingTool is the helper waiting for approval (e.g. "ula-pkg-local").
	PendingTool string `json:"pending_tool,omitempty"`
	// ApprovalReason says why it waits: "always" (asks under every
	// approval_policy: local packages, firmware, kernel modules), "policy"
	// (the current approval_policy), or "requested" (the AI asked itself).
	ApprovalReason string `json:"approval_reason,omitempty"`
	PausedUntil    string `json:"paused_until,omitempty"`
	CanRollback    bool   `json:"can_rollback,omitempty"`
	ArtifactDir    string `json:"artifact_dir"`
}

// TaskDetail holds full scrubbed audit steps, session log, compiled reproduce.sh, and panel events.
type TaskDetail struct {
	Task        TaskSnapshot        `json:"task"`
	Steps       []replay.AuditEntry `json:"steps"`
	SessionLog  string              `json:"session_log"`
	ReproduceSh string              `json:"reproduce_sh"`
	PanelEvents string              `json:"panel_events,omitempty"`
}

// BrainConfig configures runtime LLM backend switching without ever exposing API keys in GET responses.
type BrainConfig struct {
	Backend        string          `json:"backend"`
	Provider       string          `json:"provider,omitempty"`
	BaseURL        string          `json:"base_url,omitempty"`
	Model          string          `json:"model,omitempty"`
	APIKey         string          `json:"api_key,omitempty"`
	HasAPIKey      bool            `json:"has_api_key"`
	ProviderKeys   map[string]bool `json:"provider_keys,omitempty"`
	CLIBinary      string          `json:"cli_binary,omitempty"`
	CLIArgs        []string        `json:"cli_args,omitempty"`
	StrictLocalLLM bool            `json:"strict_local_llm"`
}

// ModelInUse is part of the answer to "ula status".
type ModelInUse struct {
	Provider       string `json:"provider"`
	URL            string `json:"url,omitempty"`
	Model          string `json:"model,omitempty"`
	KeyName        string `json:"key_name,omitempty"`
	StrictLocal    bool   `json:"strict_local_llm"`
	ApprovalPolicy string `json:"approval_policy"`
}

// StateProvider exposes scrubbed daemon state and operator actions to the Web UI.
type StateProvider interface {
	Tasks() []TaskSnapshot
	Facts() map[string]string
	SecretNames() []string
	Prefs() map[string]string
	SubmitGoal(goal string) (TaskSnapshot, error)
	ApproveTask(taskID string, allow bool, reason string) error
	RollbackTask(taskID string) (TaskSnapshot, error)
	TaskDetail(taskID string) (TaskDetail, error)
	BrainStatus() BrainConfig
	ConfigureBrain(cfg BrainConfig) error
	SetSecret(name, value string) error
	RemoveSecret(name string) bool
	SecretBindings() []dlp.Binding
	InternalSecretNames() []string
	BindSecret(b dlp.Binding) (dlp.Binding, error)
	UnbindSecret(name, target string) (int, error)
	FetchLog() []FetchLogEntry
	FetchPolicy() FetchPolicyView
	Helpers() helpers.Catalog
	SetPref(key, value string) error
	ExportTaskBytes(taskID string) ([]byte, error)
	DirectGUIAction(tool string, args []string) (string, int, error)
}

// Server serves the embedded single-binary dashboard, REST JSON API, and live stream.
type Server struct {
	provider  StateProvider
	scrubber  *dlp.Scrubber
	streamer  *stream.Streamer
	mux       *http.ServeMux
	mu        sync.RWMutex
	authToken string

	// extraFeatures are FeatureIds added by optional routes (see capabilities.go).
	extraFeatures []string
	// eventInterval is how often /api/events checks for a changed snapshot.
	eventInterval time.Duration
}

func NewServer(provider StateProvider, scrubber *dlp.Scrubber, streamer *stream.Streamer) *Server {
	if scrubber == nil {
		scrubber = dlp.NewScrubber()
	}
	s := &Server{
		provider:      provider,
		scrubber:      scrubber,
		streamer:      streamer,
		mux:           http.NewServeMux(),
		eventInterval: time.Second,
		extraFeatures: []string{"events_sse"},
	}
	s.routes()
	return s
}

// SetAuthToken configures the operator bearer/cookie token required on every
// API and stream route (only "/" and /api/auth/* are public).
func (s *Server) SetAuthToken(token string) {
	s.mu.Lock()
	s.authToken = strings.TrimSpace(token)
	s.mu.Unlock()
}

// Handler returns the dashboard handler wrapped in a Host-header guard.
func (s *Server) Handler() http.Handler {
	return hostGuard(s.mux)
}

// hostGuard rejects requests whose Host header is a DNS name other than
// localhost. A DNS-rebinding page (evil.example resolving to 127.0.0.1)
// always sends its own name as Host, so only IP literals and localhost are
// accepted; this also covers LAN/container listeners reached by IP.
func hostGuard(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		setSecurityHeaders(w.Header())
		if !allowedHost(r.Host) {
			http.Error(w, "forbidden host", http.StatusForbidden)
			return
		}
		if !sameOriginWrite(r) {
			http.Error(w, "cross-origin request refused", http.StatusForbidden)
			return
		}
		next.ServeHTTP(w, r)
	})
}

// sameOriginWrite refuses state-changing requests a browser sent from another
// origin. SameSite=Strict does not help here: every port on localhost is the
// same site, so a page served by any other local program could otherwise
// POST /api/approve with the operator's cookie. Browsers always send Origin
// on cross-origin POSTs; the CLI and scripts send none and are unaffected.
func sameOriginWrite(r *http.Request) bool {
	switch r.Method {
	case http.MethodGet, http.MethodHead, http.MethodOptions:
		return true
	}
	origin := r.Header.Get("Origin")
	if origin == "" {
		return true
	}
	u, err := url.Parse(origin)
	if err != nil || (u.Scheme != "http" && u.Scheme != "https") {
		return false // includes "Origin: null" (sandboxed frames, file://)
	}
	return strings.EqualFold(u.Host, r.Host)
}

// setSecurityHeaders is applied to every response. The dashboard ships its
// own CSP as a <meta> tag, but browsers ignore frame-ancestors there, so
// framing (clickjacking of Approve / Rollback) is refused with real headers.
func setSecurityHeaders(h http.Header) {
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("X-Frame-Options", "DENY")
	h.Set("Content-Security-Policy", "frame-ancestors 'none'")
	h.Set("Referrer-Policy", "no-referrer")
}

func allowedHost(hostport string) bool {
	host := hostport
	if h, _, err := net.SplitHostPort(hostport); err == nil {
		host = h
	}
	host = strings.TrimSuffix(strings.TrimPrefix(host, "["), "]")
	if host == "" {
		return false
	}
	if strings.EqualFold(host, "localhost") {
		return true
	}
	return net.ParseIP(host) != nil
}

// requireStreamAuth is like requireOperatorAuth but also accepts ?token= so
// external players (VLC, ffplay) that cannot send cookies can open the stream.
func (s *Server) requireStreamAuth(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if tok := s.currentAuthToken(); tok != "" && !s.isAuthenticated(r) &&
			!auth.VerifyToken(tok, strings.TrimSpace(r.URL.Query().Get("token"))) {
			http.Error(w, "operator authentication required", http.StatusUnauthorized)
			return
		}
		next.ServeHTTP(w, r)
	})
}

func (s *Server) routes() {
	s.mux.HandleFunc("/", s.handleIndex)
	s.mux.HandleFunc("/api/capabilities", s.handleCapabilities)
	s.mux.HandleFunc("/api/events", s.handleEvents)
	s.mux.HandleFunc("/api/auth/status", s.handleAuthStatus)
	s.mux.HandleFunc("/api/auth/login", s.handleAuthLogin)
	s.mux.HandleFunc("/api/auth/logout", s.handleAuthLogout)
	s.mux.HandleFunc("/api/tasks", s.handleTasks)
	s.mux.HandleFunc("/api/task", s.handleTaskDetail)
	s.mux.HandleFunc("/api/ask", s.handleAsk)
	s.mux.HandleFunc("/api/approve", s.handleApprove)
	s.mux.HandleFunc("/api/rollback", s.handleRollback)
	s.mux.HandleFunc("/api/export", s.handleExport)
	s.mux.HandleFunc("/api/brain", s.handleBrain)
	s.mux.HandleFunc("/api/secret", s.handleSecret)
	s.mux.HandleFunc("/api/secret/rm", s.handleSecretRm)
	s.mux.HandleFunc("/api/secret/bind", s.handleSecretBind)
	s.mux.HandleFunc("/api/secret/unbind", s.handleSecretUnbind)
	s.mux.HandleFunc("/api/fetch-log", s.handleFetchLog)
	s.mux.HandleFunc("/api/fetch-policy", s.handleFetchPolicy)
	s.mux.HandleFunc("/api/helpers", s.handleHelpers)
	s.mux.HandleFunc("/api/pref", s.handlePref)
	s.mux.HandleFunc("/api/gui", s.handleGUI)
	if s.streamer != nil {
		s.mux.Handle("/stream.ts", s.requireStreamAuth(s.streamer))
		s.mux.Handle("/stream.mjpeg", s.requireStreamAuth(s.streamer))
	}
}

func (s *Server) handleTasks(w http.ResponseWriter, r *http.Request) {
	if !s.requireOperatorAuth(w, r) {
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.snapshot(), s.scrubber)
}

// snapshot is the DaemonSnapshot served by /api/tasks and pushed by
// /api/events. Callers still scrub the encoded JSON as a whole.
func (s *Server) snapshot() map[string]any {
	tasks := s.provider.Tasks()
	for i := range tasks {
		tasks[i].Goal = s.scrubber.Scrub(tasks[i].Goal)
		tasks[i].Summary = s.scrubber.Scrub(tasks[i].Summary)
		tasks[i].PendingCommand = s.scrubber.Scrub(tasks[i].PendingCommand)
	}
	facts := make(map[string]string)
	for k, v := range s.provider.Facts() {
		facts[k] = s.scrubber.Scrub(v)
	}
	prefs := make(map[string]string)
	for k, v := range s.provider.Prefs() {
		prefs[k] = s.scrubber.Scrub(v)
	}
	br := s.provider.BrainStatus()
	br.APIKey = ""
	viewers := 0
	if s.streamer != nil {
		viewers = s.streamer.ActiveViewers()
	}
	return map[string]any{
		"tasks":           tasks,
		"facts":           facts,
		"secret_names":    s.provider.SecretNames(),
		"secret_bindings": s.provider.SecretBindings(),
		// Secrets ulad uses itself (LLM keys, OAuth tokens): never bound.
		"internal_secret_names": s.provider.InternalSecretNames(),
		"prefs":                 prefs,
		"brain":                 br,
		"active_viewers":        viewers,
	}
}

func (s *Server) handleTaskDetail(w http.ResponseWriter, r *http.Request) {
	if !s.requireOperatorAuth(w, r) {
		return
	}
	id := filepath.Base(strings.TrimSpace(r.URL.Query().Get("id")))
	if id == "" || id == "." {
		http.Error(w, "id query parameter is required", http.StatusBadRequest)
		return
	}
	detail, err := s.provider.TaskDetail(id)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusNotFound)
		return
	}
	detail.Task.Goal = s.scrubber.Scrub(detail.Task.Goal)
	detail.Task.Summary = s.scrubber.Scrub(detail.Task.Summary)
	detail.SessionLog = s.scrubber.Scrub(detail.SessionLog)
	detail.ReproduceSh = s.scrubber.Scrub(detail.ReproduceSh)
	detail.PanelEvents = s.scrubber.Scrub(detail.PanelEvents)
	writeScrubbedJSON(w, http.StatusOK, detail, s.scrubber)
}

func (s *Server) currentAuthToken() string {
	s.mu.RLock()
	tok := s.authToken
	s.mu.RUnlock()
	return tok
}

func (s *Server) isAuthenticated(r *http.Request) bool {
	tok := s.currentAuthToken()
	if tok == "" {
		return true
	}
	if ah := strings.TrimSpace(r.Header.Get("Authorization")); strings.HasPrefix(strings.ToLower(ah), "bearer ") {
		if auth.VerifyToken(tok, strings.TrimSpace(ah[7:])) {
			return true
		}
	}
	if xtok := strings.TrimSpace(r.Header.Get("X-ULA-Token")); xtok != "" {
		if auth.VerifyToken(tok, xtok) {
			return true
		}
	}
	if c, err := r.Cookie("ula_operator_token"); err == nil {
		if auth.VerifyToken(tok, strings.TrimSpace(c.Value)) {
			return true
		}
	}
	return false
}

func (s *Server) requireOperatorAuth(w http.ResponseWriter, r *http.Request) bool {
	if s.isAuthenticated(r) {
		return true
	}
	writeScrubbedJSON(w, http.StatusUnauthorized, map[string]any{"error": "operator authentication required"}, s.scrubber)
	return false
}

func (s *Server) handleAuthStatus(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{
		"auth_required": s.currentAuthToken() != "",
		"authenticated": s.isAuthenticated(r),
	}, s.scrubber)
}

func (s *Server) handleAuthLogin(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	tok := s.currentAuthToken()
	if tok == "" {
		writeScrubbedJSON(w, http.StatusOK, map[string]any{"authenticated": true}, s.scrubber)
		return
	}
	var req struct {
		Token string `json:"token"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	if !auth.VerifyToken(tok, strings.TrimSpace(req.Token)) {
		writeScrubbedJSON(w, http.StatusUnauthorized, map[string]any{"error": "invalid operator token"}, s.scrubber)
		return
	}
	http.SetCookie(w, &http.Cookie{
		Name:     "ula_operator_token",
		Value:    tok,
		Path:     "/",
		HttpOnly: true,
		SameSite: http.SameSiteStrictMode,
	})
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"authenticated": true}, s.scrubber)
}

func (s *Server) handleAuthLogout(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	http.SetCookie(w, &http.Cookie{
		Name:     "ula_operator_token",
		Value:    "",
		Path:     "/",
		MaxAge:   -1,
		HttpOnly: true,
		SameSite: http.SameSiteStrictMode,
	})
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"authenticated": false}, s.scrubber)
}

func (s *Server) handleExport(w http.ResponseWriter, r *http.Request) {
	if !s.requireOperatorAuth(w, r) {
		return
	}
	id := filepath.Base(strings.TrimSpace(r.URL.Query().Get("task_id")))
	if id == "" || id == "." {
		http.Error(w, "task_id query parameter is required", http.StatusBadRequest)
		return
	}
	data, err := s.provider.ExportTaskBytes(id)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusNotFound)
		return
	}
	w.Header().Set("Content-Type", "application/gzip")
	w.Header().Set("Content-Disposition", fmt.Sprintf("attachment; filename=%q", id+"-bundle.tar.gz"))
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(data)
}

func (s *Server) handleBrain(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodGet {
		br := s.provider.BrainStatus()
		br.APIKey = ""
		writeScrubbedJSON(w, http.StatusOK, br, s.scrubber)
		return
	}
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var cfg BrainConfig
	if err := json.NewDecoder(r.Body).Decode(&cfg); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	if err := s.provider.ConfigureBrain(cfg); err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	br := s.provider.BrainStatus()
	br.APIKey = ""
	writeScrubbedJSON(w, http.StatusOK, br, s.scrubber)
}

func (s *Server) handleSecret(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Name  string `json:"name"`
		Value string `json:"value"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	err := s.provider.SetSecret(req.Name, req.Value)
	req.Value = ""
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "name": req.Name}, s.scrubber)
}

func (s *Server) handleSecretRm(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Name string `json:"name"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.Name == "" {
		http.Error(w, "name is required", http.StatusBadRequest)
		return
	}
	removed := s.provider.RemoveSecret(req.Name)
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"removed": removed, "name": req.Name}, s.scrubber)
}

// ErrUnknownSecret is returned by BindSecret when no secret has that name.
var ErrUnknownSecret = errors.New("unknown secret")

// handleSecretBind binds a stored secret to an /etc target glob and SSID
// (feature vault_bind). Same validation as `ula secret bind`. The EAP server
// domain may be sent as "domain" or "eap_domain".
func (s *Server) handleSecretBind(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Name      string `json:"name"`
		Target    string `json:"target"`
		SSID      string `json:"ssid"`
		Domain    string `json:"domain"`
		EAPDomain string `json:"eap_domain"`
	}
	if err := json.NewDecoder(io.LimitReader(r.Body, 8*1024)).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	domain := req.Domain
	if domain == "" {
		domain = req.EAPDomain
	} else if req.EAPDomain != "" && req.EAPDomain != req.Domain {
		http.Error(w, "domain and eap_domain differ; send one of them", http.StatusBadRequest)
		return
	}
	b, err := s.provider.BindSecret(dlp.Binding{Name: req.Name, Target: req.Target, SSID: req.SSID, Domain: domain})
	if errors.Is(err, ErrUnknownSecret) {
		http.Error(w, s.scrubber.Scrub(strings.TrimPrefix(err.Error(), ErrUnknownSecret.Error()+": ")), http.StatusNotFound)
		return
	}
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "binding": b}, s.scrubber)
}

// handleSecretUnbind removes a secret's bindings: the one for target, or all
// of them when target is empty.
func (s *Server) handleSecretUnbind(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Name   string `json:"name"`
		Target string `json:"target"`
	}
	if err := json.NewDecoder(io.LimitReader(r.Body, 8*1024)).Decode(&req); err != nil || req.Name == "" {
		http.Error(w, "name is required", http.StatusBadRequest)
		return
	}
	n, err := s.provider.UnbindSecret(req.Name, req.Target)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusInternalServerError)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"removed": n, "name": req.Name}, s.scrubber)
}

// FetchLogEntry is one ula-fetch download from ulad's fetch ledger. Task is
// empty for downloads recorded before the ledger kept task ids.
type FetchLogEntry struct {
	SHA256 string `json:"sha256"`
	URL    string `json:"url"`
	Time   string `json:"time"`
	Task   string `json:"task,omitempty"`
}

// FetchPolicyView is the read-only [fetch] policy. SourceHosts are the hosts
// found in the apt/pacman sources (filled only in mode "sources").
type FetchPolicyView struct {
	Mode           string   `json:"mode"`
	AllowedHosts   []string `json:"allowed_hosts"`
	AllowedPorts   []int    `json:"allowed_ports"`
	AllowPlainHTTP bool     `json:"allow_plain_http"`
	MaxBytes       int64    `json:"max_bytes"`
	PackageProxy   bool     `json:"package_proxy"`
	AskUnlisted    bool     `json:"ask_unlisted"` // mode "any": hosts outside allowed_hosts need approval
	SourceHosts    []string `json:"source_hosts"`
}

// handleFetchLog serves GET /api/fetch-log (feature fetch_log): ula-fetch
// downloads, newest first, capped by ulad.
func (s *Server) handleFetchLog(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.provider.FetchLog(), s.scrubber)
}

// handleHelpers serves GET /api/helpers (feature helpers_inventory): every
// helper and what waits for the operator, from the table that ulad itself uses.
func (s *Server) handleHelpers(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.provider.Helpers(), s.scrubber)
}

// handleFetchPolicy serves GET /api/fetch-policy (feature fetch_policy):
// what the AI may download. Read-only; the policy is set in config.toml.
func (s *Server) handleFetchPolicy(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.provider.FetchPolicy(), s.scrubber)
}

func (s *Server) handlePref(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Key   string `json:"key"`
		Value string `json:"value"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.Key == "" {
		http.Error(w, "key is required", http.StatusBadRequest)
		return
	}
	if err := s.provider.SetPref(req.Key, req.Value); err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, s.provider.Prefs(), s.scrubber)
}

func (s *Server) handleGUI(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Tool string   `json:"tool"`
		Args []string `json:"args"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	if req.Tool != "ula-see" && req.Tool != "ula-gui" {
		http.Error(w, "only ula-see or ula-gui permitted on /api/gui", http.StatusForbidden)
		return
	}
	out, rc, err := s.provider.DirectGUIAction(req.Tool, req.Args)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{
		"tool":      req.Tool,
		"args":      req.Args,
		"exit_code": rc,
		"output":    s.scrubber.Scrub(out),
	}, s.scrubber)
}

func (s *Server) handleAsk(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		Goal string `json:"goal"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.Goal == "" {
		http.Error(w, "goal is required", http.StatusBadRequest)
		return
	}
	task, err := s.provider.SubmitGoal(req.Goal)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	task.Goal = s.scrubber.Scrub(task.Goal)
	writeScrubbedJSON(w, http.StatusAccepted, task, s.scrubber)
}

func (s *Server) handleApprove(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		TaskID string `json:"task_id"`
		Allow  bool   `json:"allow"`
		Reason string `json:"reason"` // only with a denial: the task goes on with it
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.TaskID == "" {
		http.Error(w, "task_id is required", http.StatusBadRequest)
		return
	}
	if err := s.provider.ApproveTask(req.TaskID, req.Allow, req.Reason); err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusNotFound)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "task_id": req.TaskID, "allowed": req.Allow}, s.scrubber)
}

func (s *Server) handleRollback(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if !s.requireOperatorAuth(w, r) {
		return
	}
	var req struct {
		TaskID string `json:"task_id"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.TaskID == "" {
		http.Error(w, "task_id is required", http.StatusBadRequest)
		return
	}
	snap, err := s.provider.RollbackTask(req.TaskID)
	if err != nil {
		http.Error(w, s.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, snap, s.scrubber)
}

func writeScrubbedJSON(w http.ResponseWriter, code int, v any, scrubber *dlp.Scrubber) {
	b, err := json.Marshal(v)
	if err != nil {
		http.Error(w, "marshal error", http.StatusInternalServerError)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	_, _ = w.Write(scrubber.ScrubBytes(b))
}
