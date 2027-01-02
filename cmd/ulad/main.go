package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"regexp"
	"slices"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
	"unicode/utf8"

	"ula/internal/auth"
	"ula/internal/brain"
	ulactx "ula/internal/context"
	"ula/internal/dlp"
	"ula/internal/docindex"
	"ula/internal/fetch"
	"ula/internal/helpers"
	"ula/internal/history"
	"ula/internal/ipc"
	"ula/internal/paths"
	"ula/internal/replay"
	"ula/internal/settings"
	"ula/internal/store"
	"ula/internal/stream"
	"ula/internal/tierc"
	"ula/internal/timehint"
	"ula/internal/webui"
)

type DaemonConfig struct {
	ConfigFile        string
	RunDir            string
	StateDir          string
	LogDir            string
	LibexecDir        string
	EtcRoot           string
	ListenAddr        string
	Backend           string
	LLMURL            string
	LLMModel          string
	LLMKey            string
	StrictLocalLLM    bool
	QuotaSleepEnabled bool
	QuotaShortMax     time.Duration
	WebTokenFile      string
	DisableWebAuth    bool
	ApprovalPolicy    string
	Display           string
	DmesgSample       string
	DocOffline        bool
	Connect           bool // ULA Connect: connect.sock for AI apps
}

type taskRecord struct {
	mu              sync.Mutex
	snap            webui.TaskSnapshot
	approvalCh      chan approval
	doneCh          chan struct{}
	closedDoneCh    bool
	history         []ulactx.TurnMessage
	lastTool        string
	lastExit        int
	lastOut         string
	guiMode         bool
	nextStep        int
	quotaPauses     int
	preSnapshotHash string
	patchedFiles    []string
	firmwareFiles   []string
	pausedUntil     *time.Time
}

func (tr *taskRecord) notifyStateChange() {
	tr.mu.Lock()
	defer tr.mu.Unlock()
	if !tr.closedDoneCh && (tr.snap.State == "done" || tr.snap.State == "failed" || tr.snap.State == "denied" ||
		tr.snap.State == "rolled_back" || tr.snap.State == "interrupted" || tr.snap.State == "awaiting_approval") {
		tr.closedDoneCh = true
		close(tr.doneCh)
	}
}

func (tr *taskRecord) reopenWaitLocked() chan struct{} {
	tr.doneCh = make(chan struct{})
	tr.closedDoneCh = false
	return tr.doneCh
}

const internalWebTokenSecretName = "ula_web_operator_token"

var snapshotHashRe = regexp.MustCompile(`\bhash=([0-9a-fA-F]{7,40})\b`)

type Daemon struct {
	cfg     DaemonConfig
	connect connectHub
	// bindMu serializes load-modify-save of secrets.bind.
	bindMu    sync.Mutex
	scrubber  *dlp.Scrubber
	store     *store.Store
	vaultPath string
	logins    *oauthTokens
	factsPath string
	prefsPath string
	webToken  string
	fetchPol  *fetch.Policy
	// histCfg says whether the prompts and answers of the AI model are kept;
	// hist is never nil, because old ones are also deleted while it is off.
	histCfg settings.History
	hist    *history.Store
	// fetchLedger maps the SHA-256 of every ula-fetch download to where it
	// came from, so approvals can show a file's provenance.
	ledgerMu    sync.Mutex
	fetchLedger map[string]string
	// ledgerEntries counts the ledger's lines; ledgerSince is the time of the
	// oldest one if older ones were pruned, else "".
	ledgerEntries int
	ledgerSince   string
	facts         *ulactx.FactSheet
	brain         brain.Backend
	brainCfg      webui.BrainConfig
	streamer      *stream.Streamer

	runCtx         context.Context
	resumableQuota []string

	mu    sync.RWMutex
	tasks map[string]*taskRecord
	order []string
	seq   int
	prefs map[string]string

	workerMu          sync.Mutex
	workerJobCh       chan workerExecRequest
	workerPending     map[string]chan workerExecResult
	workerLastSeen    time.Time
	workerPollers     int
	workerFactsSynced bool
	workerSeq         uint64
}

type workerExecRequest struct {
	ID         string   `json:"id"`
	Tool       string   `json:"tool"`
	Args       []string `json:"args"`
	Env        []string `json:"env,omitempty"`
	TimeoutSec int      `json:"timeout_sec"`
}

type workerExecResult struct {
	ID       string `json:"id"`
	Output   string `json:"output"`
	ExitCode int    `json:"exit_code"`
}

func main() {
	cfg := parseFlags()
	d, err := newDaemon(cfg)
	if err != nil {
		log.Fatalf("ulad init failed: %v", err)
	}

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	if err := d.Run(ctx); err != nil {
		log.Fatalf("ulad runtime error: %v", err)
	}
}

func parseFlags() DaemonConfig {
	defaultEtcRoot := "/etc"
	defaultStrictLocal := strings.EqualFold(envOr("ULA_BACKEND", "demo"), "local_lan")
	if v := os.Getenv("ULA_STRICT_LOCAL_LLM"); v != "" {
		defaultStrictLocal = v == "1" || strings.EqualFold(v, "true")
	}
	defaultQuotaSleep := true
	if v := os.Getenv("ULA_QUOTA_SLEEP"); v != "" {
		defaultQuotaSleep = v == "1" || strings.EqualFold(v, "true")
	}

	var cfg DaemonConfig
	flag.StringVar(&cfg.ConfigFile, "config", envOr("ULA_CONFIG", ""), "Optional path to /etc/ula/config.toml")
	flag.StringVar(&cfg.RunDir, "run-dir", envOr("ULA_RUN_DIR", paths.RunDir), "Runtime socket directory")
	flag.StringVar(&cfg.StateDir, "state-dir", envOr("ULA_STATE_DIR", paths.StateDir), "Persistent state directory")
	flag.StringVar(&cfg.LogDir, "log-dir", envOr("ULA_LOG_DIR", paths.LogDir), "Task log/replay directory")
	flag.StringVar(&cfg.LibexecDir, "libexec-dir", envOr("ULA_LIBEXEC_DIR", paths.LibexecDir), "Compiled C helper directory")
	flag.StringVar(&cfg.EtcRoot, "etc-root", envOr("ULA_TEST_ETC_ROOT", defaultEtcRoot), "Managed etc root for Tier C snapshots/patches")
	flag.StringVar(&cfg.ListenAddr, "listen", envOr("ULA_WEB_ADDR", "127.0.0.1:8420"), "Web UI HTTP bind address")
	flag.StringVar(&cfg.Backend, "backend", envOr("ULA_BACKEND", "demo"), "Brain backend: demo | http_api | local_lan | cli_bridge | oauth_device")
	flag.StringVar(&cfg.LLMURL, "llm-url", envOr("ULA_LLM_URL", ""), "OpenAI-compatible LLM base URL")
	flag.StringVar(&cfg.LLMModel, "llm-model", envOr("ULA_LLM_MODEL", "default"), "LLM model name")
	flag.StringVar(&cfg.LLMKey, "llm-key", envOr("ULA_LLM_KEY", ""), "Optional API bearer key")
	flag.BoolVar(&cfg.StrictLocalLLM, "strict-local-llm", defaultStrictLocal, "Restrict LLM endpoints strictly to loopback/RFC1918")
	flag.BoolVar(&cfg.QuotaSleepEnabled, "quota-sleep", defaultQuotaSleep, "Pause and resume tasks on sustained quota/429 limits")
	flag.DurationVar(&cfg.QuotaShortMax, "quota-short-max", 15*time.Second, "Max inline 429 backoff before task transitions to paused_quota")
	flag.StringVar(&cfg.WebTokenFile, "web-token-file", envOr("ULA_WEB_TOKEN_FILE", ""), "Operator Web UI token file (default <run-dir>/webui.token)")
	flag.BoolVar(&cfg.DisableWebAuth, "disable-web-auth", false, "Disable operator bearer/cookie auth on Web UI routes")
	flag.BoolVar(&cfg.DocOffline, "doc-offline", envOr("ULA_DOC_OFFLINE", "0") != "0" && !strings.EqualFold(os.Getenv("ULA_DOC_OFFLINE"), "false"), "Never contact documentation sites for ula-doc wiki")
	flag.StringVar(&cfg.Display, "display", envOr("DISPLAY", ":99"), "Virtual X11 display")
	flag.StringVar(&cfg.DmesgSample, "dmesg-sample", envOr("ULA_DMESG_INPUT", ""), "Optional dmesg sample file for non-root diagnostics")
	flag.Parse()

	explicit := make(map[string]bool)
	flag.Visit(func(f *flag.Flag) { explicit[f.Name] = true })
	if cfg.ConfigFile != "" {
		applyTOMLDefaults(&cfg, explicit)
	}
	return cfg
}

func applyTOMLDefaults(cfg *DaemonConfig, explicit map[string]bool) {
	data, err := os.ReadFile(cfg.ConfigFile)
	if err != nil {
		return
	}
	values, warnings := settings.Parse(string(data))
	for _, w := range warnings {
		log.Printf("%s: %s", cfg.ConfigFile, w)
	}
	isTrue := func(v string) bool { return strings.EqualFold(v, "true") || v == "1" }
	if v := values["daemon.listen_http"]; v != "" && !explicit["listen"] && os.Getenv("ULA_WEB_ADDR") == "" {
		cfg.ListenAddr = v
	}
	if v := values["daemon.approval_policy"]; v != "" {
		cfg.ApprovalPolicy = v
	}
	if v := values["display.display"]; v != "" && !explicit["display"] && os.Getenv("DISPLAY") == "" {
		cfg.Display = v
	}
	if v, ok := values["brain.strict_local_llm"]; ok && !explicit["strict-local-llm"] && os.Getenv("ULA_STRICT_LOCAL_LLM") == "" {
		cfg.StrictLocalLLM = isTrue(v)
	}
	if v, ok := values["brain.quota_sleep_enabled"]; ok && !explicit["quota-sleep"] && os.Getenv("ULA_QUOTA_SLEEP") == "" {
		cfg.QuotaSleepEnabled = isTrue(v)
	}
	if v, ok := values["doc_proxy.offline_only"]; ok && !explicit["doc-offline"] && os.Getenv("ULA_DOC_OFFLINE") == "" {
		// Anything but a clear "false" keeps ulad offline.
		cfg.DocOffline = !strings.EqualFold(v, "false") && v != "0"
	}
	cfg.Connect = values["connect.enabled"] == "true"
}

func envOr(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}

func newDaemon(cfg DaemonConfig) (*Daemon, error) {
	if cfg.Connect && cfg.StrictLocalLLM {
		return nil, errors.New("config: [connect] enabled = true sends what the helpers find to an AI provider, but strict_local_llm = true forbids that; change one of them")
	}
	if cfg.QuotaShortMax <= 0 {
		cfg.QuotaShortMax = 15 * time.Second
	}
	for _, dir := range []string{
		cfg.RunDir,
		cfg.StateDir,
		filepath.Join(cfg.StateDir, "context"),
		filepath.Join(cfg.StateDir, "tasks"),
		filepath.Join(cfg.StateDir, "workspace"),
		filepath.Join(cfg.StateDir, "etc-git"),
		filepath.Join(cfg.LogDir, "tasks"),
	} {
		if err := os.MkdirAll(dir, 0o750); err != nil {
			return nil, fmt.Errorf("mkdir %s: %w", dir, err)
		}
	}
	if cfg.EtcRoot != "" && filepath.Clean(cfg.EtcRoot) != "/etc" {
		if err := os.MkdirAll(cfg.EtcRoot, 0o750); err != nil {
			return nil, fmt.Errorf("mkdir %s: %w", cfg.EtcRoot, err)
		}
	}

	// Single source of truth for secrets: <state-dir>/secrets.vault
	// (/var/lib/ula/secrets.vault, 0600 ulad). ulad is its only writer (via
	// operator.sock, the Web UI and `ula auth login`); Tier C helpers read it
	// as root through ula-tierc-broker. The legacy /etc/ula/secrets.vault is
	// migrated into it by install.sh and no longer read.
	scrubber := dlp.NewScrubber()
	vaultPath := filepath.Join(cfg.StateDir, "secrets.vault")
	if err := scrubber.MergeVault(vaultPath); err != nil {
		return nil, fmt.Errorf("load vault: %w", err)
	}

	var webToken string
	if !cfg.DisableWebAuth {
		tokPath := cfg.WebTokenFile
		if tokPath == "" {
			tokPath = filepath.Join(cfg.RunDir, "webui.token")
		}
		tok, err := auth.LoadOrCreateOperatorToken(tokPath)
		if err != nil {
			return nil, fmt.Errorf("init operator web token: %w", err)
		}
		webToken = tok
		_ = scrubber.SetRuntimeSecret(internalWebTokenSecretName, webToken)
	}

	// tier_c_all: every mutating Tier C helper (including ula-etc-patch) waits
	// for the operator unless the operator opts into tier_c_pkg or auto.
	defPolicy := "tier_c_all"
	if cfg.ApprovalPolicy != "" {
		defPolicy = cfg.ApprovalPolicy
	}
	prefsPath := filepath.Join(cfg.StateDir, "prefs.json")
	prefs := map[string]string{
		"approval_policy": defPolicy,
		"backend":         cfg.Backend,
	}
	if data, err := os.ReadFile(prefsPath); err == nil {
		var loaded map[string]string
		if json.Unmarshal(data, &loaded) == nil {
			for k, v := range loaded {
				prefs[k] = v
			}
		}
	}

	factsPath := filepath.Join(cfg.StateDir, "context", "hw_facts.kv")
	rawKV := probeFacts(cfg.LibexecDir)
	facts, err := ulactx.LoadOrWriteFactSheet(factsPath, rawKV)
	if err != nil {
		facts, _ = ulactx.ParseFactKV("ARCH=unknown STATUS=DEGRADED")
	}

	logins := &oauthTokens{scrubber: scrubber, vaultPath: vaultPath}
	brCfg, initSecretName := normalizeBrainConfig(logins.choose(webui.BrainConfig{
		Backend:        strings.ToLower(cfg.Backend),
		BaseURL:        cfg.LLMURL,
		Model:          cfg.LLMModel,
		APIKey:         cfg.LLMKey,
		HasAPIKey:      cfg.LLMKey != "",
		StrictLocalLLM: cfg.StrictLocalLLM || strings.EqualFold(cfg.Backend, "local_lan"),
	}))
	if brCfg.APIKey != "" && initSecretName != "" {
		// A key from config/env is used and scrubbed but not copied into the
		// vault; keys entered via the Web UI or `ula secret set` are persisted.
		if hasVaultSecret(scrubber, initSecretName) {
			_ = scrubber.SetSecret(initSecretName, brCfg.APIKey)
		} else {
			_ = scrubber.SetRuntimeSecret(initSecretName, brCfg.APIKey)
		}
	}
	// What the operator chose while ulad was running wins over its options.
	choice, chosen, err := loadBackendChoice(backendChoicePath(cfg.StateDir))
	var backend brain.Backend
	if chosen {
		var saved webui.BrainConfig
		if err == nil {
			saved, err = choice.config(cfg)
		}
		if err == nil {
			saved, initSecretName = normalizeBrainConfig(logins.choose(saved))
			backend, err = buildBackendFromWebConfig(saved, scrubber, logins, cfg.QuotaShortMax)
		}
		brCfg = saved
		if err != nil {
			err = errors.New(scrubber.Scrub(err.Error()))
			log.Printf("the chosen AI model cannot be used: %v. Choose one with: ula pref set backend NAME", err)
			brCfg, initSecretName, backend = webui.BrainConfig{Backend: backendUnavailable}, "", unavailableBackend{err}
		} else {
			log.Printf("using the AI model chosen by the operator: %s", backendPref(brCfg))
		}
	} else {
		if old := prefs["backend"]; old != cfg.Backend && old != backendPref(brCfg) {
			log.Printf("backend %q was chosen with an older ula, which did not save its address; using %q. Choose again with: ula pref set backend NAME", scrubber.Scrub(old), backendPref(brCfg))
		}
		if backend, err = buildBackendFromWebConfig(brCfg, scrubber, logins, cfg.QuotaShortMax); err != nil {
			return nil, err
		}
	}
	prefs["backend"] = backendPref(brCfg)
	brCfg.APIKey = ""
	if initSecretName != "" {
		if _, _, err := scrubber.InjectTemplate("{{ULA_SECRET:" + initSecretName + "}}"); err == nil {
			brCfg.HasAPIKey = true
		}
	}

	if dispBytes, dispErr := os.ReadFile(filepath.Join(cfg.RunDir, "display")); dispErr == nil {
		if activeDisp := strings.TrimSpace(string(dispBytes)); activeDisp != "" {
			cfg.Display = activeDisp
		}
	}

	// Xvfb :99 requires an MIT-MAGIC-COOKIE (ula-x11-session writes <x11 run dir>/xauth
	// and grants ulad read access). ffmpeg inherits this for the live stream.
	// It wins over an inherited XAUTHORITY, which is the operator's own desktop
	// when ulad is started from a terminal there.
	xauth := filepath.Join(cfg.RunDir, "x11", "xauth")
	if _, err := os.Stat(filepath.Join(cfg.RunDir, "xauth")); err == nil {
		xauth = filepath.Join(cfg.RunDir, "xauth")
	}
	if _, err := os.Stat(xauth); err == nil || os.Getenv("XAUTHORITY") == "" {
		_ = os.Setenv("XAUTHORITY", xauth)
	}

	streamer := stream.NewStreamer(stream.Config{
		Display: cfg.Display,
		DisplayFiles: []string{
			filepath.Join(cfg.RunDir, "x11", "display"),
			filepath.Join(cfg.RunDir, "display"),
		},
		VideoSize: "1280x720",
		Framerate: 25,
	})

	stMgr := store.New(filepath.Join(cfg.StateDir, "tasks", "state.json"), scrubber)
	st, err := stMgr.Load()
	if err != nil {
		return nil, fmt.Errorf("load task store: %w", err)
	}
	resumableQuota := store.RecoverState(st, time.Now())

	fetchCfg := fetch.DefaultConfig()
	if cfg.ConfigFile != "" {
		parsed, err := fetch.ParseConfigFile(cfg.ConfigFile, fetchCfg)
		if err != nil {
			return nil, fmt.Errorf("config: %w", err)
		}
		fetchCfg = parsed
	}
	histCfg, err := loadHistoryConfig(cfg.ConfigFile)
	if err != nil {
		return nil, fmt.Errorf("config: %w", err)
	}
	if cfg.EtcRoot != "" {
		fetchCfg.EtcRoot = cfg.EtcRoot
	}
	if v, ok := os.LookupEnv("ULA_FETCH_PROXY_LISTEN"); ok {
		fetchCfg.ProxyListen = v // "" disables the proxy (tests, multiple instances)
	}

	d := &Daemon{
		cfg:            cfg,
		fetchPol:       fetch.NewPolicy(fetchCfg, scrubber),
		histCfg:        histCfg,
		hist:           history.New(filepath.Join(cfg.StateDir, "prompt-history"), scrubber.Scrub),
		scrubber:       scrubber,
		store:          stMgr,
		vaultPath:      vaultPath,
		logins:         logins,
		factsPath:      factsPath,
		prefsPath:      prefsPath,
		webToken:       webToken,
		facts:          facts,
		brain:          backend,
		brainCfg:       brCfg,
		streamer:       streamer,
		resumableQuota: resumableQuota,
		tasks:          make(map[string]*taskRecord, len(st.Tasks)),
		order:          append([]string(nil), st.Order...),
		seq:            st.Seq,
		prefs:          prefs,
		workerJobCh:    make(chan workerExecRequest, 16),
		workerPending:  make(map[string]chan workerExecResult),
	}
	d.loadFetchLedger()
	d.dropInternalBindings()
	for id, rec := range st.Tasks {
		if rec == nil {
			continue
		}
		tr := &taskRecord{
			snap:            rec.Snapshot,
			approvalCh:      make(chan approval, 1),
			doneCh:          make(chan struct{}),
			history:         append([]ulactx.TurnMessage(nil), rec.History...),
			lastTool:        rec.LastTool,
			lastExit:        rec.LastExit,
			lastOut:         rec.LastOut,
			guiMode:         rec.GUIMode,
			nextStep:        rec.NextStep,
			quotaPauses:     rec.QuotaPauses,
			preSnapshotHash: rec.PreSnapshotHash,
			patchedFiles:    append([]string(nil), rec.PatchedFiles...),
			firmwareFiles:   append([]string(nil), rec.FirmwareFiles...),
			pausedUntil:     rec.PausedUntil,
		}
		if tr.snap.State != "paused_quota" {
			tr.closedDoneCh = true
			close(tr.doneCh)
		}
		d.tasks[id] = tr
	}
	if len(st.Tasks) > 0 {
		d.persistTasks()
	}
	d.refreshContextFiles()
	return d, nil
}

func probeFacts(libexecDir string) string {
	bin := filepath.Join(libexecDir, "ula-hw-probe")
	if _, err := os.Stat(bin); err != nil {
		return `ARCH=x86_64 OS="Linux" STATUS=PROBE_UNAVAILABLE`
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	out, err := exec.CommandContext(ctx, bin, "--kv").Output()
	if err != nil {
		return `ARCH=x86_64 OS="Linux" STATUS=PROBE_FALLBACK`
	}
	return strings.TrimSpace(string(out))
}

func probeFSMap(libexecDir, etcRoot, workspaceDir string) string {
	bin := filepath.Join(libexecDir, "ula-fs")
	if _, err := os.Stat(bin); err != nil {
		return ""
	}
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, bin, "map", "--kv")
	env := []string{
		"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
		"ULA_FS_WRITE_ROOT=" + workspaceDir,
	}
	if etcRoot != "" && filepath.Clean(etcRoot) != "/etc" {
		env = append(env, "ULA_ETC_ROOT="+etcRoot)
	}
	cmd.Env = env
	out, err := cmd.Output()
	if err != nil {
		return ""
	}
	return strings.TrimSpace(string(out))
}

func normalizeBrainConfig(cfg webui.BrainConfig) (webui.BrainConfig, string) {
	provider := strings.ToLower(strings.TrimSpace(cfg.Provider))
	backend := strings.ToLower(strings.TrimSpace(cfg.Backend))
	login := ""

	if backend == "oauth_device" { // also for a provider that has an API key
		login, provider = provider, backend
	}
	if provider == "" {
		switch backend {
		case "gemini", "openai", "openrouter", "local_lan", "cli_bridge", "demo":
			provider = backend
		case "http_api":
			u := strings.ToLower(cfg.BaseURL)
			switch {
			case strings.Contains(u, "generativelanguage.googleapis.com"):
				provider = "gemini"
			case strings.Contains(u, "api.openai.com"):
				provider = "openai"
			case strings.Contains(u, "openrouter.ai"):
				provider = "openrouter"
			}
		case "":
			provider = "demo"
		}
	}

	switch provider {
	case "gemini", "openai", "openrouter":
		defURL, defModel, secretName, strict := brain.ProviderDefaults(provider)
		cfg.Provider = provider
		cfg.Backend = "http_api"
		if strings.TrimSpace(cfg.BaseURL) == "" {
			cfg.BaseURL = defURL
		}
		if m := strings.TrimSpace(cfg.Model); m == "" || m == "default" { // the value of --llm-model when it is not given
			cfg.Model = defModel
		}
		cfg.StrictLocalLLM = cfg.StrictLocalLLM || strict
		return cfg, secretName
	case "local_lan":
		defURL, defModel, secretName, _ := brain.ProviderDefaults("local_lan")
		cfg.Provider = "local_lan"
		cfg.Backend = "local_lan"
		if strings.TrimSpace(cfg.BaseURL) == "" {
			cfg.BaseURL = defURL
		}
		if strings.TrimSpace(cfg.Model) == "" {
			cfg.Model = defModel
		}
		cfg.StrictLocalLLM = true
		return cfg, secretName
	case "cli_bridge":
		cfg.Provider = "cli_bridge"
		cfg.Backend = "cli_bridge"
		return cfg, "llm_api_key"
	case "oauth_device":
		oauthProv := login
		if oauthProv == "" || oauthProv == "oauth_device" {
			oauthProv = "openai"
		}
		defURL, defModel, _, strict := brain.ProviderDefaults(oauthProv)
		if strings.TrimSpace(cfg.BaseURL) == "" && defURL != "" {
			cfg.BaseURL = defURL
		}
		if m := strings.TrimSpace(cfg.Model); m == "" || m == "default" && defURL != "" {
			cfg.Model = defModel
		}
		cfg.Provider = oauthProv
		cfg.Backend = "oauth_device"
		cfg.StrictLocalLLM = cfg.StrictLocalLLM || strict
		ak, _ := auth.VaultTokenKeys(oauthProv)
		return cfg, ak
	case "demo":
		cfg.Provider = "demo"
		cfg.Backend = "demo"
		return cfg, "llm_api_key"
	default:
		if backend == "" {
			backend = "demo"
		}
		cfg.Backend = backend
		return cfg, "llm_api_key"
	}
}

func hasVaultSecret(scrubber *dlp.Scrubber, name string) bool {
	if scrubber == nil || name == "" {
		return false
	}
	_, _, err := scrubber.InjectTemplate("{{ULA_SECRET:" + name + "}}")
	return err == nil
}

func vaultSecretValue(scrubber *dlp.Scrubber, name string) string {
	if scrubber == nil || name == "" {
		return ""
	}
	inj, _, err := scrubber.InjectTemplate("{{ULA_SECRET:" + name + "}}")
	if err != nil {
		return ""
	}
	return inj
}

func appendProviderBuckets(backends *[]brain.Backend, provider, primaryModel, baseURL, apiKey string, token tokenSource, strict bool, scrubber *dlp.Scrubber) error {
	baseName := "http_api"
	if strict {
		baseName = "local_lan"
	} else if provider != "" && provider != "http_api" {
		baseName = "http_api:" + provider
	}
	models := brain.ProviderModelBuckets(provider, primaryModel)
	if len(models) == 0 {
		models = []string{primaryModel}
	}
	for _, m := range models {
		name := baseName
		if len(models) > 1 {
			name = baseName + ":" + m
		}
		hb, err := brain.NewHTTPBrain(brain.HTTPConfig{
			Name:           name,
			BaseURL:        baseURL,
			APIKey:         apiKey,
			Token:          token,
			Model:          m,
			StrictLocalLLM: strict,
			MaxRPM:         60,
			Scrubber:       scrubber,
		})
		if err != nil {
			return err
		}
		*backends = append(*backends, hb)
	}
	return nil
}

func buildBackendFromWebConfig(cfg webui.BrainConfig, scrubber *dlp.Scrubber, logins *oauthTokens, maxSleep429 time.Duration) (brain.Backend, error) {
	if maxSleep429 <= 0 {
		maxSleep429 = 15 * time.Second
	}
	cfg, secretName := normalizeBrainConfig(cfg)
	switch strings.ToLower(strings.TrimSpace(cfg.Backend)) {
	case "", "demo":
		return brain.NewDemoBrain(), nil
	case "http_api", "local_lan", "oauth_device":
		strict := cfg.StrictLocalLLM || strings.EqualFold(cfg.Backend, "local_lan")
		apiKey := cfg.APIKey
		if apiKey == "" && secretName != "" {
			apiKey = vaultSecretValue(scrubber, secretName)
		}
		var backends []brain.Backend
		var token tokenSource
		if strings.EqualFold(cfg.Backend, "oauth_device") {
			apiKey, token = "", logins.source(cfg.Provider)
		}
		if err := appendProviderBuckets(&backends, cfg.Provider, cfg.Model, cfg.BaseURL, apiKey, token, strict, scrubber); err != nil {
			return nil, err
		}
		if !strict {
			for _, alt := range []string{"gemini", "openrouter", "openai"} {
				if strings.EqualFold(alt, cfg.Provider) {
					continue
				}
				altURL, altModel, altSec, _ := brain.ProviderDefaults(alt)
				if altKey := vaultSecretValue(scrubber, altSec); altKey != "" {
					_ = appendProviderBuckets(&backends, alt, altModel, altURL, altKey, nil, false, scrubber)
				}
			}
		}
		// Never silently fall back to DemoBrain when an explicit HTTP/LAN/OAuth LLM is configured.
		return brain.NewFailoverBrain(maxSleep429, backends...), nil
	case "cli_bridge":
		cb, err := brain.NewCLIBridgeBrain(brain.CLIBridgeConfig{
			Name:     "cli_bridge",
			Binary:   cfg.CLIBinary,
			Args:     cfg.CLIArgs,
			Scrubber: scrubber,
		})
		if err != nil {
			return nil, err
		}
		backends := []brain.Backend{cb}
		if cfg.StrictLocalLLM {
			return brain.NewFailoverBrain(maxSleep429, backends...), nil
		}
		for _, alt := range []string{"gemini", "openrouter", "openai"} {
			altURL, altModel, altSec, _ := brain.ProviderDefaults(alt)
			if altKey := vaultSecretValue(scrubber, altSec); altKey != "" {
				_ = appendProviderBuckets(&backends, alt, altModel, altURL, altKey, nil, false, scrubber)
			}
		}
		return brain.NewFailoverBrain(maxSleep429, backends...), nil
	default:
		return nil, fmt.Errorf("unknown backend %q", cfg.Backend)
	}
}

// onlineDocs configures the documentation sites used by "ula-doc wiki".
func (d *Daemon) onlineDocs() *docindex.Online {
	o := &docindex.Online{
		CacheDir:    filepath.Join(d.cfg.StateDir, "docs-offline"),
		Offline:     d.docsOffline,
		DebianSuite: debianSuite("/etc/os-release"),
	}
	if d.fetchPol != nil {
		o.Dial = d.fetchPol.DialContext // refuses internal addresses
	}
	return o
}

// docsOffline returns why ulad must not contact a documentation host now, or
// "". It is asked before every request because the backend can change.
func (d *Daemon) docsOffline(host string) string {
	d.mu.RLock()
	brainCfg := d.brainCfg
	d.mu.RUnlock()
	brainCfg, _ = normalizeBrainConfig(brainCfg)
	switch {
	case d.cfg.DocOffline:
		return "[doc_proxy] offline_only is set"
	case d.cfg.StrictLocalLLM || brainCfg.StrictLocalLLM || strings.EqualFold(brainCfg.Backend, "local_lan"):
		return "ulad only uses the local network (strict_local_llm)"
	case d.fetchPol == nil || !d.fetchPol.Enabled():
		return "downloads are turned off ([fetch] mode)"
	case d.fetchPol.Config().Mode == fetch.ModeAllowlist:
		if _, err := d.fetchPol.Check("https", host, 443, "https://"+host+"/"); err != nil {
			return host + " is not in [fetch] allowed_hosts"
		}
	}
	return ""
}

var suiteName = regexp.MustCompile(`^[a-z]{1,20}$`)

// debianSuite returns the release name if this host runs Debian, so that
// debian-man shows the matching manual pages.
func debianSuite(osRelease string) string {
	data, err := os.ReadFile(osRelease)
	if err != nil {
		return ""
	}
	id, suite := "", ""
	for _, l := range strings.Split(string(data), "\n") {
		k, v, _ := strings.Cut(strings.TrimSpace(l), "=")
		switch v = strings.Trim(v, `"'`); k {
		case "ID":
			id = v
		case "VERSION_CODENAME":
			suite = v
		}
	}
	if id != "debian" || !suiteName.MatchString(suite) {
		return ""
	}
	return suite
}

func (d *Daemon) Run(ctx context.Context) error {
	d.mu.Lock()
	d.runCtx = ctx
	resumable := append([]string(nil), d.resumableQuota...)
	d.resumableQuota = nil
	d.mu.Unlock()

	// Package-manager proxy for root jobs in ula-worker.slice (apt/pacman via
	// ula-tierc-broker). The egress firewall only lets non-ula processes in
	// the slice reach it.
	if d.fetchPol != nil && d.fetchPol.Enabled() && d.fetchPol.Config().ProxyListen != "" {
		px := fetch.NewProxy(d.fetchPol)
		px.Logf = func(format string, args ...any) { log.Print(d.scrubber.Scrub(fmt.Sprintf(format, args...))) }
		if addr, err := px.ListenAndServe(ctx, d.fetchPol.Config().ProxyListen); err != nil {
			log.Printf("fetch proxy disabled: %v", err)
		} else {
			log.Printf("fetch proxy listening on %s (mode=%s)", addr, d.fetchPol.Config().Mode)
		}
	}

	go d.cleanHistory(ctx)

	docs := docindex.New()
	docs.Online = d.onlineDocs()
	docProxy, err := ipc.StartDocProxyWithAuth(ctx, filepath.Join(d.cfg.RunDir, "doc-proxy.sock"), ipc.PeerAuthPolicy{
		AllowSelf:     true,
		AllowedUsers:  []string{"ula"},
		AllowedGroups: []string{"ula"},
	}, ipc.DocOptions{Engine: docs, Scrub: d.scrubber.Scrub})
	if err != nil {
		return fmt.Errorf("doc-proxy.sock: %w", err)
	}
	defer docProxy.Close()

	opSrv, err := ipc.StartUnixHTTPWithAuth(paths.OperatorSock(d.cfg.RunDir), 0o660, ipc.PeerAuthPolicy{
		AllowSelf:     true,
		AllowedGroups: []string{"ula-operator"},
	}, d.operatorHandler())
	if err != nil {
		return fmt.Errorf("operator.sock: %w", err)
	}
	defer func() {
		shutCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
		defer cancel()
		_ = opSrv.Close(shutCtx)
	}()

	wkSrv, err := ipc.StartUnixHTTPWithAuth(paths.WorkerSock(d.cfg.RunDir), 0o660, ipc.PeerAuthPolicy{
		AllowSelf:     true,
		AllowedUsers:  []string{"ula"},
		AllowedGroups: []string{"ula"},
	}, d.workerHandler())
	if err != nil {
		return fmt.Errorf("worker.sock: %w", err)
	}
	defer func() {
		shutCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
		defer cancel()
		_ = wkSrv.Close(shutCtx)
	}()

	if d.cfg.Connect {
		// Only the app's own user: an operator has operator.sock, and the
		// worker's user must not use ulad to run its own helpers.
		// A directory of its own: the app sees only this one, and finds the
		// new socket after a restart of ulad.
		sock := paths.ConnectSock(d.cfg.RunDir)
		if err := os.MkdirAll(filepath.Dir(sock), 0o755); err != nil {
			return fmt.Errorf("connect.sock: %w", err)
		}
		if err := os.Chmod(filepath.Dir(sock), 0o755); err != nil {
			return fmt.Errorf("connect.sock: %w", err)
		}
		cnSrv, err := ipc.StartUnixHTTPWithAuth(sock, 0o660, ipc.PeerAuthPolicy{
			AllowSelf:    true,
			AllowedUsers: []string{"ula-app"},
		}, d.connectHandler())
		if err != nil {
			return fmt.Errorf("connect.sock: %w", err)
		}
		defer func() {
			shutCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
			defer cancel()
			_ = cnSrv.Close(shutCtx)
		}()
		log.Printf("ULA Connect is on: %s", sock)
	}

	webLn, err := net.Listen("tcp", d.cfg.ListenAddr)
	if err != nil {
		return fmt.Errorf("web listen %s: %w", d.cfg.ListenAddr, err)
	}
	d.cfg.ListenAddr = webLn.Addr().String()
	web := webui.NewServer(d, d.scrubber, d.streamer)
	if d.webToken != "" {
		web.SetAuthToken(d.webToken)
	}
	httpSrv := &http.Server{
		Handler:           web.Handler(),
		ReadHeaderTimeout: 10 * time.Second,
		// Requests (notably the /api/events SSE stream) end when ulad stops.
		BaseContext: func(net.Listener) context.Context { return ctx },
	}
	go func() {
		if err := httpSrv.Serve(webLn); err != nil && !errors.Is(err, http.ErrServerClosed) {
			log.Printf("web server error: %v", err)
		}
	}()
	defer func() {
		d.streamer.StopNow()
		shutCtx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
		defer cancel()
		_ = httpSrv.Shutdown(shutCtx)
	}()

	sighupCh := make(chan os.Signal, 2)
	signal.Notify(sighupCh, syscall.SIGHUP)
	defer signal.Stop(sighupCh)
	go func() {
		for {
			select {
			case <-ctx.Done():
				return
			case <-sighupCh:
				n := d.ReloadVault()
				log.Printf("SIGHUP reloaded vault entries=%d", n)
			}
		}
	}()

	for _, id := range resumable {
		go d.resumeQuotaTask(id)
	}

	_, brName := d.getBrain()
	// Write runtime endpoint metadata (non-secret) for diagnostics and tests.
	metaPath := paths.DaemonMeta(d.cfg.RunDir)
	metaBytes, _ := json.MarshalIndent(map[string]any{
		"pid":      os.Getpid(),
		"web_addr": d.cfg.ListenAddr,
		"backend":  brName,
		"run_dir":  d.cfg.RunDir,
	}, "", "  ")
	_ = os.WriteFile(metaPath, metaBytes, 0o644)
	defer os.Remove(metaPath)

	log.Printf("ulad listening: web=http://%s operator_sock=%s worker_sock=%s doc_proxy=%s backend=%s",
		d.cfg.ListenAddr,
		paths.OperatorSock(d.cfg.RunDir),
		paths.WorkerSock(d.cfg.RunDir),
		filepath.Join(d.cfg.RunDir, "doc-proxy.sock"),
		brName,
	)

	<-ctx.Done()
	log.Printf("ulad shutting down")
	return nil
}

// Tasks implements webui.StateProvider.
func (d *Daemon) Tasks() []webui.TaskSnapshot {
	d.mu.RLock()
	recs := make([]*taskRecord, 0, len(d.order))
	for _, id := range d.order {
		if tr, ok := d.tasks[id]; ok {
			recs = append(recs, tr)
		}
	}
	d.mu.RUnlock()

	out := make([]webui.TaskSnapshot, 0, len(recs))
	for _, tr := range recs {
		tr.mu.Lock()
		snap := tr.snap
		tr.mu.Unlock()
		out = append(out, snap)
	}
	return out
}

func (d *Daemon) Facts() map[string]string {
	fs := d.getFactsSnapshot()
	if fs == nil {
		return map[string]string{}
	}
	return fs.Values
}

func (d *Daemon) getFactsSnapshot() *ulactx.FactSheet {
	d.mu.RLock()
	defer d.mu.RUnlock()
	if d.facts == nil {
		return nil
	}
	return d.facts.Clone()
}

// isInternalSecretName reports vault entries ulad uses itself: LLM provider
// API keys and OAuth device tokens. They never go into /etc, so they cannot
// be bound, and the AI is not told their names.
func isInternalSecretName(n string) bool {
	if n == internalWebTokenSecretName || strings.HasSuffix(n, "_oauth_access_token") || strings.HasSuffix(n, "_oauth_refresh_token") {
		return true
	}
	for _, p := range []string{"gemini", "openai", "openrouter", "local_lan", ""} {
		if _, _, key, _ := brain.ProviderDefaults(p); key == n {
			return true
		}
	}
	return false
}

// dropInternalBindings removes bindings of internal secrets made before
// binding them was refused, so ula-etc-patch can never inject an LLM key.
func (d *Daemon) dropInternalBindings() {
	for _, b := range d.SecretBindings() {
		if isInternalSecretName(b.Name) {
			if n, err := d.UnbindSecret(b.Name, b.Target); err == nil && n > 0 {
				log.Printf("removed binding of internal secret %s (target %s): LLM credentials are never written to /etc", b.Name, b.Target)
			}
		}
	}
}

// InternalSecretNames lists the stored secrets that ulad uses itself (see
// isInternalSecretName), for the dashboard's Vault page.
func (d *Daemon) InternalSecretNames() []string {
	out := []string{}
	for _, n := range d.userSecretNames() {
		if isInternalSecretName(n) {
			out = append(out, n)
		}
	}
	sort.Strings(out)
	return out
}

func (d *Daemon) userSecretNames() []string {
	raw := d.scrubber.ListNames()
	out := make([]string, 0, len(raw))
	for _, n := range raw {
		if n == internalWebTokenSecretName {
			continue
		}
		out = append(out, n)
	}
	return out
}

func (d *Daemon) refreshContextFiles() {
	fsMapRaw := probeFSMap(d.cfg.LibexecDir, d.cfg.EtcRoot, filepath.Join(d.cfg.StateDir, "workspace"))
	// The AI sees only the secrets it may place into /etc templates.
	secretNames := []string{}
	for _, n := range d.userSecretNames() {
		if !isInternalSecretName(n) {
			secretNames = append(secretNames, n)
		}
	}
	prefs := d.Prefs()
	d.mu.Lock()
	if d.facts != nil {
		trimmed := strings.TrimSpace(fsMapRaw)
		if strings.HasPrefix(trimmed, "FSMAP=") {
			val := strings.TrimPrefix(trimmed, "FSMAP=")
			if cleanMap, err := ulactx.SanitizeFactValue(val); err == nil && cleanMap != "" {
				d.facts.Values["FSMAP"] = cleanMap
			}
		}
		_ = d.facts.SaveThreeTierCache(filepath.Join(d.cfg.StateDir, "context"), secretNames, prefs, d.resolveDisplay())
	}
	d.mu.Unlock()
}

func (d *Daemon) SecretNames() []string {
	return d.userSecretNames()
}

func (d *Daemon) ReloadVault() int {
	if d.vaultPath != "" {
		if _, err := os.Stat(d.vaultPath); err == nil {
			_ = d.scrubber.LoadVault(d.vaultPath) // keeps runtime-only secrets
		}
	}
	if d.webToken != "" {
		_ = d.scrubber.SetRuntimeSecret(internalWebTokenSecretName, d.webToken)
	}
	d.rebuildBrainFromVault()
	d.refreshContextFiles()
	return len(d.userSecretNames())
}

func (d *Daemon) rebuildBrainFromVault() {
	d.mu.RLock()
	cfg := d.brainCfg
	d.mu.RUnlock()
	if strings.TrimSpace(cfg.Backend) == "" {
		return
	}
	if backend, err := buildBackendFromWebConfig(cfg, d.scrubber, d.logins, d.cfg.QuotaShortMax); err == nil {
		d.mu.Lock()
		d.brain = backend
		d.mu.Unlock()
	}
}

func (d *Daemon) persistTasks() {
	if d.store == nil {
		return
	}
	d.mu.RLock()
	st := &store.State{
		Seq:   d.seq,
		Order: append([]string(nil), d.order...),
		Tasks: make(map[string]*store.TaskRecord, len(d.order)),
	}
	recs := make([]*taskRecord, 0, len(d.order))
	ids := make([]string, 0, len(d.order))
	for _, id := range d.order {
		if tr, ok := d.tasks[id]; ok {
			recs = append(recs, tr)
			ids = append(ids, id)
		}
	}
	d.mu.RUnlock()

	now := time.Now().UTC()
	for i, tr := range recs {
		tr.mu.Lock()
		sr := &store.TaskRecord{
			Snapshot:        tr.snap,
			History:         append([]ulactx.TurnMessage(nil), tr.history...),
			LastTool:        tr.lastTool,
			LastExit:        tr.lastExit,
			LastOut:         tr.lastOut,
			GUIMode:         tr.guiMode,
			NextStep:        tr.nextStep,
			QuotaPauses:     tr.quotaPauses,
			PreSnapshotHash: tr.preSnapshotHash,
			PatchedFiles:    append([]string(nil), tr.patchedFiles...),
			FirmwareFiles:   append([]string(nil), tr.firmwareFiles...),
			UpdatedAt:       now,
		}
		if tr.pausedUntil != nil {
			pu := *tr.pausedUntil
			sr.PausedUntil = &pu
		}
		tr.mu.Unlock()
		st.Tasks[ids[i]] = sr
	}
	_ = d.store.Save(st)
}

func (d *Daemon) writeHUDStatus(snap webui.TaskSnapshot) {
	x11Dir := d.resolveX11RunDir()
	if err := os.MkdirAll(x11Dir, 0o755); err != nil {
		return
	}
	_, brName := d.getBrain()
	line := fmt.Sprintf("TASK=%s | STATE=%s | STEP=%d | BRAIN=%s", snap.ID, snap.State, snap.Step, brName)
	if snap.PausedUntil != "" {
		line += " | PAUSED_UNTIL=" + snap.PausedUntil
	}
	if snap.LastTool != "" {
		line += " | LAST=" + snap.LastTool
	}
	if snap.Summary != "" {
		line += " | " + singleLinePreview(d.scrubber.Scrub(snap.Summary), 100)
	}
	hudPath := filepath.Join(x11Dir, "hud-status.txt")
	if tmp, err := os.CreateTemp(x11Dir, ".hud-*"); err == nil {
		tmpName := tmp.Name()
		_, _ = tmp.WriteString(line + "\n")
		_ = tmp.Chmod(0o644)
		_ = tmp.Close()
		_ = os.Rename(tmpName, hudPath)
	}
}

func (d *Daemon) Prefs() map[string]string {
	d.mu.RLock()
	defer d.mu.RUnlock()
	out := make(map[string]string, len(d.prefs))
	for k, v := range d.prefs {
		out[k] = v
	}
	return out
}

func (d *Daemon) getBrain() (brain.Backend, string) {
	d.mu.RLock()
	defer d.mu.RUnlock()
	return d.brain, d.brain.Name()
}

func (d *Daemon) BrainStatus() webui.BrainConfig {
	d.mu.RLock()
	defer d.mu.RUnlock()
	out, secretName := normalizeBrainConfig(d.brainCfg)
	out.APIKey = ""
	out.ProviderKeys = map[string]bool{
		"gemini":     hasVaultSecret(d.scrubber, "gemini_api_key"),
		"openai":     hasVaultSecret(d.scrubber, "openai_api_key"),
		"openrouter": hasVaultSecret(d.scrubber, "openrouter_api_key"),
		"local_lan":  hasVaultSecret(d.scrubber, "llm_api_key"),
	}
	out.HasAPIKey = hasVaultSecret(d.scrubber, secretName)
	return out
}

func (d *Daemon) ConfigureBrain(cfg webui.BrainConfig) error {
	cfg.StrictLocalLLM = cfg.StrictLocalLLM || d.cfg.StrictLocalLLM
	cfg, secretName := normalizeBrainConfig(d.logins.choose(cfg))
	if cfg.APIKey != "" && secretName != "" {
		if err := d.SetSecret(secretName, cfg.APIKey); err != nil {
			return err
		}
		cfg.HasAPIKey = true
	} else {
		cfg.HasAPIKey = hasVaultSecret(d.scrubber, secretName)
	}
	backend, err := buildBackendFromWebConfig(cfg, d.scrubber, d.logins, d.cfg.QuotaShortMax)
	if err != nil {
		return err
	}
	cfg.APIKey = ""
	d.mu.Lock()
	if err := newBackendChoice(cfg, d.cfg, d.scrubber).save(backendChoicePath(d.cfg.StateDir)); err != nil {
		d.mu.Unlock()
		return fmt.Errorf("the choice could not be saved, so nothing was changed: %w", err)
	}
	d.brain = backend
	d.brainCfg = cfg
	d.prefs["backend"] = backendPref(cfg)
	_ = d.savePrefsLocked()
	d.mu.Unlock()
	d.refreshContextFiles()
	return nil
}

func (d *Daemon) SetSecret(name, value string) error {
	if name == internalWebTokenSecretName {
		return fmt.Errorf("reserved secret name %q", name)
	}
	if err := d.scrubber.SetSecret(name, value); err != nil {
		return err
	}
	if err := d.scrubber.SaveVault(d.vaultPath); err != nil {
		return err
	}
	d.rebuildBrainFromVault()
	d.refreshContextFiles()
	return nil
}

func (d *Daemon) RemoveSecret(name string) bool {
	if name == internalWebTokenSecretName {
		return false
	}
	removed := d.scrubber.RemoveSecret(name)
	if removed {
		_ = d.scrubber.SaveVault(d.vaultPath)
		_, _ = d.UnbindSecret(name, "")
		d.rebuildBrainFromVault()
		d.refreshContextFiles()
	}
	return removed
}

// SecretBindings lists the operator's secret bindings (names, targets, SSIDs
// and EAP domains; never values). Shared by the operator socket and Web UI.
func (d *Daemon) SecretBindings() []dlp.Binding {
	d.bindMu.Lock()
	defer d.bindMu.Unlock()
	bs, _ := dlp.LoadBindings(dlp.BindingsPath(d.vaultPath))
	if bs == nil {
		bs = []dlp.Binding{}
	}
	return bs
}

// BindSecret binds a stored secret to an /etc target glob and SSID. The
// secret must exist; dlp.NormalizeBinding checks every field.
func (d *Daemon) BindSecret(b dlp.Binding) (dlp.Binding, error) {
	if isInternalSecretName(b.Name) && b.Name != internalWebTokenSecretName {
		return b, fmt.Errorf("secret %q is used by ulad itself (LLM credentials) and cannot be bound to an /etc file", b.Name)
	}
	if !hasVaultSecret(d.scrubber, b.Name) || b.Name == internalWebTokenSecretName {
		return b, fmt.Errorf("%w: no secret named %q (set it first with: ula secret set %s --stdin)", webui.ErrUnknownSecret, b.Name, b.Name)
	}
	d.bindMu.Lock()
	defer d.bindMu.Unlock()
	return dlp.AddBinding(dlp.BindingsPath(d.vaultPath), b)
}

// UnbindSecret removes the bindings of name (all of them when target is
// empty) and returns how many were removed.
func (d *Daemon) UnbindSecret(name, target string) (int, error) {
	d.bindMu.Lock()
	defer d.bindMu.Unlock()
	return dlp.RemoveBindings(dlp.BindingsPath(d.vaultPath), name, target)
}

// validPrefKey keeps keys rendered into the fact sheet's PREF=[k=v,...]
// list from breaking its format.
func validPrefKey(k string) bool {
	if k == "" || len(k) > 32 {
		return false
	}
	for i := 0; i < len(k); i++ {
		c := k[i]
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_') {
			return false
		}
	}
	return true
}

// selectBackend switches to another model provider by name. A named
// provider has its own URL, so the one from --llm-url is not used for it unless
// ulad was started with that provider.
func (d *Daemon) selectBackend(name string) error {
	name = strings.ToLower(strings.TrimSpace(name))
	switch name {
	case "demo", "gemini", "openai", "openrouter", "http_api", "local_lan", "cli_bridge", "oauth_device":
	default:
		return fmt.Errorf("unknown backend %q (demo, gemini, openai, openrouter, http_api, local_lan, cli_bridge or oauth_device)", name)
	}
	next := webui.BrainConfig{Backend: name, StrictLocalLLM: d.cfg.StrictLocalLLM}
	if name == "http_api" || name == "local_lan" || strings.EqualFold(d.cfg.Backend, name) {
		next.BaseURL, next.Model = d.cfg.LLMURL, d.cfg.LLMModel
	}
	if name == "oauth_device" {
		// Only for a provider without its own URL: the token of a login must not
		// go to the server of another backend.
		next = d.logins.choose(next)
		if url, _, _, _ := brain.ProviderDefaults(next.Provider); next.Provider != "" && url == "" {
			next.BaseURL, next.Model = d.cfg.LLMURL, d.cfg.LLMModel
		}
	}
	// Choosing the current one again keeps what was set in the Web UI.
	if cur := d.BrainStatus(); cur.Backend != "oauth_device" && (cur.Provider == name || cur.Provider == "" && cur.Backend == name) {
		next = cur
	}
	return d.ConfigureBrain(next)
}

// savePrefsLocked leaves out the backend, which is saved with its address and
// model in backend.json. The caller holds d.mu.
func (d *Daemon) savePrefsLocked() error {
	out := make(map[string]string, len(d.prefs))
	for k, v := range d.prefs {
		if k != "backend" {
			out[k] = v
		}
	}
	raw, _ := json.MarshalIndent(out, "", "  ")
	return os.WriteFile(d.prefsPath, raw, 0o644)
}

func (d *Daemon) SetPref(key, value string) error {
	if !validPrefKey(key) {
		return fmt.Errorf("invalid preference key %q (lowercase letters, digits and _ only)", key)
	}
	if strings.ContainsAny(value, ",[]\r\n") {
		return fmt.Errorf("preference value may not contain ',', '[', ']' or line breaks")
	}
	if key == "backend" {
		return d.selectBackend(value)
	}
	d.mu.Lock()
	d.prefs[key] = d.scrubber.Scrub(value)
	err := d.savePrefsLocked()
	d.mu.Unlock()
	if err == nil {
		d.refreshContextFiles()
	}
	return err
}

func (d *Daemon) TaskDetail(taskID string) (webui.TaskDetail, error) {
	cleanID := filepath.Base(strings.TrimSpace(taskID))
	d.mu.RLock()
	tr, ok := d.tasks[cleanID]
	d.mu.RUnlock()
	if !ok {
		return webui.TaskDetail{}, fmt.Errorf("task %q not found", taskID)
	}
	tr.mu.Lock()
	snap := tr.snap
	tr.mu.Unlock()

	taskDir := filepath.Join(d.cfg.LogDir, "tasks", cleanID)
	steps, _ := replay.ReadAudit(taskDir)
	for i := range steps {
		steps[i].Summary = d.scrubber.Scrub(steps[i].Summary)
	}
	sessBytes, _ := os.ReadFile(filepath.Join(taskDir, "session.log"))
	repBytes, _ := os.ReadFile(filepath.Join(taskDir, "reproduce.sh"))
	panelBytes, _ := os.ReadFile(filepath.Join(d.resolveX11RunDir(), "panel-events.log"))

	return webui.TaskDetail{
		Task:        snap,
		Steps:       steps,
		SessionLog:  d.scrubber.Scrub(string(sessBytes)),
		ReproduceSh: d.scrubber.Scrub(string(repBytes)),
		PanelEvents: d.scrubber.Scrub(string(panelBytes)),
	}, nil
}

func (d *Daemon) ExportTaskBytes(taskID string) ([]byte, error) {
	return d.exportTask(taskID)
}

// exportTask returns the support bundle of a task with extra files.
func (d *Daemon) exportTask(taskID string, extra ...replay.ExtraFile) ([]byte, error) {
	cleanID := filepath.Base(strings.TrimSpace(taskID))
	taskDir := filepath.Join(d.cfg.LogDir, "tasks", cleanID)
	if _, err := os.Stat(taskDir); err != nil {
		return nil, fmt.Errorf("task %q not found", cleanID)
	}
	return replay.ExportTarGzBytes(taskDir, d.scrubber, extra...)
}

func (d *Daemon) DirectGUIAction(tool string, args []string) (string, int, error) {
	base := filepath.Base(tool)
	if base != "ula-see" && base != "ula-gui" {
		return "", 3, fmt.Errorf("disallowed GUI helper %q", tool)
	}
	rawOut, rc := d.runHelper(base, args, d.cfg.LogDir)
	cleanOut := d.scrubber.Scrub(rawOut)
	d.narrateToTmux(fmt.Sprintf("[direct-gui] %s %s rc=%d", base, strings.Join(args, " "), rc))
	return cleanOut, rc, nil
}

func (d *Daemon) SubmitGoal(goal string) (webui.TaskSnapshot, error) {
	tr, _, err := d.enqueueTask(goal)
	if err != nil {
		return webui.TaskSnapshot{}, err
	}
	tr.mu.Lock()
	snap := tr.snap
	tr.mu.Unlock()
	return snap, nil
}

// approval is the operator's answer. A denial with a reason does not end the
// task: the AI gets the reason and makes another plan.
type approval struct {
	allow  bool
	reason string
}

// maxDenyReason limits the operator's text (runes) in the prompt.
const maxDenyReason = 500

func (d *Daemon) ApproveTask(taskID string, allow bool, reason string) error {
	_, err := d.approveTaskWait(taskID, allow, reason)
	return err
}

func (d *Daemon) approveTaskWait(taskID string, allow bool, reason string) (chan struct{}, error) {
	reason = strings.Join(strings.Fields(reason), " ")
	if allow && reason != "" {
		return nil, errors.New("a reason can only be given with a denial")
	}
	if utf8.RuneCountInString(reason) > maxDenyReason {
		return nil, fmt.Errorf("the reason is too long (at most %d characters)", maxDenyReason)
	}
	d.mu.RLock()
	tr, ok := d.tasks[taskID]
	d.mu.RUnlock()
	if !ok {
		return nil, fmt.Errorf("task %q not found", taskID)
	}
	tr.mu.Lock()
	if !tr.snap.PendingApproval {
		tr.mu.Unlock()
		return nil, fmt.Errorf("task %q is not awaiting approval", taskID)
	}
	tr.snap.PendingApproval = false
	tr.snap.PendingCommand = ""
	tr.snap.PendingTool = ""
	tr.snap.ApprovalReason = ""
	tr.snap.State = "running"
	waitCh := tr.reopenWaitLocked()
	ch := tr.approvalCh
	snap := tr.snap
	tr.mu.Unlock()

	d.persistTasks()
	d.writeHUDStatus(snap)

	select {
	case ch <- approval{allow, reason}:
		return waitCh, nil
	default:
		return nil, fmt.Errorf("approval already delivered for task %q", taskID)
	}
}

func (d *Daemon) RollbackTask(taskID string) (webui.TaskSnapshot, error) {
	cleanID := filepath.Base(strings.TrimSpace(taskID))
	d.mu.RLock()
	tr, ok := d.tasks[cleanID]
	d.mu.RUnlock()
	if !ok {
		return webui.TaskSnapshot{}, fmt.Errorf("task %q not found", taskID)
	}

	tr.mu.Lock()
	if tr.snap.State == "running" || tr.snap.State == "queued" || tr.snap.State == "awaiting_approval" {
		st := tr.snap.State
		tr.mu.Unlock()
		return webui.TaskSnapshot{}, fmt.Errorf("cannot rollback task %q while in state %q", cleanID, st)
	}
	preHash := tr.preSnapshotHash
	files := append([]string(nil), tr.patchedFiles...)
	fwFiles := append([]string(nil), tr.firmwareFiles...)
	artDir := tr.snap.ArtifactDir
	step := tr.snap.Step
	goal := tr.snap.Goal
	tr.mu.Unlock()

	if (preHash == "" || len(files) == 0) && len(fwFiles) == 0 {
		return webui.TaskSnapshot{}, fmt.Errorf("task %q has no recorded pre-mutation snapshot or patched files", cleanID)
	}
	if preHash == "" {
		files = nil
	}

	// Firmware first (newest first): remove what the task put in updates/.
	for i := len(fwFiles) - 1; i >= 0; i-- {
		dest, initramfs := strings.CutSuffix(fwFiles[i], "+initramfs")
		args := []string{"remove", "--dest", dest}
		if initramfs {
			args = append(args, "--rebuild-initramfs")
		}
		out, rc := d.runHelper("ula-fw-install", args, artDir)
		if rc != 0 {
			return webui.TaskSnapshot{}, fmt.Errorf("ula-fw-install remove --dest %s failed (rc=%d): %s",
				dest, rc, strings.TrimSpace(d.scrubber.Scrub(out)))
		}
	}

	for i := len(files) - 1; i >= 0; i-- {
		rel := files[i]
		out, rc := d.runHelper("ula-etc-snapshot", []string{"rollback", preHash, "--file", rel}, artDir)
		if rc != 0 {
			return webui.TaskSnapshot{}, fmt.Errorf("ula-etc-snapshot rollback %s --file %s failed (rc=%d): %s",
				preHash, rel, rc, strings.TrimSpace(d.scrubber.Scrub(out)))
		}
	}

	var parts []string
	if len(files) > 0 {
		parts = append(parts, fmt.Sprintf("Rolled back %d file(s) (%s) to snapshot %s", len(files), strings.Join(files, ", "), preHash))
	}
	// grub.cfg is generated from default/grub: rebuild it from the restored
	// file. A refusal (e.g. a distribution default with shell syntax) does
	// not undo the rollback; the operator is told to rebuild by hand.
	for _, f := range files {
		if f != "default/grub" {
			continue
		}
		out, rc := d.runHelper("ula-etc-patch", []string{"--grub-rebuild"}, artDir)
		if rc == 0 {
			parts = append(parts, "rebuilt grub.cfg")
		} else {
			parts = append(parts, fmt.Sprintf("grub.cfg NOT rebuilt (rc=%d: %s); run update-grub or grub-mkconfig by hand",
				rc, firstLine(strings.TrimSpace(d.scrubber.Scrub(out)))))
		}
	}
	if len(fwFiles) > 0 {
		names := make([]string, len(fwFiles))
		for i, f := range fwFiles {
			names[i], _ = strings.CutSuffix(f, "+initramfs")
		}
		parts = append(parts, fmt.Sprintf("Removed %d firmware file(s) (%s)", len(fwFiles), strings.Join(names, ", ")))
	}
	summary := strings.Join(parts, "; ")
	auditTool, auditArgs := "ula-etc-snapshot", []string{"rollback", preHash}
	if len(files) > 0 {
		auditArgs = append(auditArgs, "--file", files[0])
	} else {
		auditTool, auditArgs = "ula-fw-install", []string{"remove", "--dest", fwFiles[0]}
	}
	if rec, err := replay.NewRecorder(filepath.Join(d.cfg.LogDir, "tasks"), cleanID, goal, d.scrubber); err == nil {
		_ = rec.RecordStep(replay.AuditEntry{
			Step:         step + 1,
			Event:        "task_rollback",
			Tool:         auditTool,
			Args:         auditArgs,
			ExitCode:     0,
			SnapshotHash: preHash,
			Summary:      summary,
		})
		rec.Close()
	}

	tr.mu.Lock()
	tr.snap.State = "rolled_back"
	tr.snap.CanRollback = false
	tr.snap.Summary = summary
	snap := tr.snap
	tr.mu.Unlock()

	d.refreshContextFiles()
	d.persistTasks()
	d.writeHUDStatus(snap)
	d.narrateToTmux(fmt.Sprintf("[task %s] rolled_back: %s", cleanID, preHash))
	return snap, nil
}

func (d *Daemon) enqueueTask(goal string) (*taskRecord, chan struct{}, error) {
	cleanGoal := strings.TrimSpace(d.scrubber.Scrub(goal))
	if cleanGoal == "" {
		return nil, nil, errors.New("goal cannot be empty")
	}

	d.mu.RLock()
	brName := d.brain.Name()
	d.mu.RUnlock()
	tr := d.newTask(cleanGoal, brName)
	doneCh := tr.doneCh
	d.addTask(tr)
	go d.executeTask(tr, 1)
	return tr, doneCh, nil
}

func (d *Daemon) resumeQuotaTask(id string) {
	d.mu.RLock()
	tr, ok := d.tasks[id]
	ctx := d.runCtx
	d.mu.RUnlock()
	if !ok || tr == nil {
		return
	}
	if ctx == nil {
		ctx = context.Background()
	}

	tr.mu.Lock()
	pausedUntil := tr.pausedUntil
	startStep := tr.nextStep
	if startStep <= 0 {
		startStep = 1
	}
	goal := tr.snap.Goal
	tr.mu.Unlock()

	if pausedUntil != nil {
		if wait := time.Until(*pausedUntil); wait > 0 {
			timer := time.NewTimer(wait)
			select {
			case <-ctx.Done():
				timer.Stop()
				return
			case <-timer.C:
			}
		}
	}

	rec, err := replay.NewRecorder(filepath.Join(d.cfg.LogDir, "tasks"), id, goal, d.scrubber)
	if err != nil {
		return
	}
	_ = rec.RecordStep(replay.AuditEntry{
		Step:     startStep,
		Event:    "quota_resumed",
		ExitCode: 0,
		Summary:  "Resumed automatically after daemon restart / quota window",
	})
	tr.mu.Lock()
	tr.pausedUntil = nil
	tr.snap.PausedUntil = ""
	tr.snap.State = "running"
	tr.snap.Summary = fmt.Sprintf("Resumed at step %d", startStep)
	snap := tr.snap
	tr.mu.Unlock()

	d.persistTasks()
	d.writeHUDStatus(snap)
	d.runTaskLoop(ctx, tr, rec, startStep)
}

func (d *Daemon) executeTask(tr *taskRecord, startStep int) {
	d.mu.RLock()
	ctx := d.runCtx
	d.mu.RUnlock()
	if ctx == nil {
		ctx = context.Background()
	}
	tr.mu.Lock()
	id := tr.snap.ID
	goal := tr.snap.Goal
	tr.snap.State = "running"
	snap := tr.snap
	tr.mu.Unlock()
	d.persistTasks()
	d.writeHUDStatus(snap)

	rec, err := replay.NewRecorder(filepath.Join(d.cfg.LogDir, "tasks"), id, goal, d.scrubber)
	if err != nil {
		tr.mu.Lock()
		tr.snap.State = "failed"
		tr.snap.Summary = d.scrubber.Scrub(err.Error())
		failSnap := tr.snap
		tr.mu.Unlock()
		d.persistTasks()
		d.writeHUDStatus(failSnap)
		tr.notifyStateChange()
		return
	}
	d.narrateToTmux(fmt.Sprintf("[task %s] started: %s", id, goal))
	d.runTaskLoop(ctx, tr, rec, startStep)
}

func (d *Daemon) runTaskLoop(ctx context.Context, tr *taskRecord, rec *replay.Recorder, startStep int) {
	defer rec.Close()

	// Snapshot fact sheet once per task so Block 2 PrefixHash stays immutable across turns.
	factsSnap := d.getFactsSnapshot()

	tr.mu.Lock()
	id := tr.snap.ID
	goal := tr.snap.Goal
	history := append([]ulactx.TurnMessage(nil), tr.history...)
	lastTool := tr.lastTool
	lastExit := tr.lastExit
	lastOut := tr.lastOut
	guiMode := tr.guiMode
	denied := map[string]string{} // requests the operator refused with a reason -> answer
	quotaPauses := tr.quotaPauses
	tr.mu.Unlock()

	const maxSteps = 12
	for step := startStep; step <= maxSteps; step++ {
		if ctx.Err() != nil {
			return
		}
		prompt := ulactx.AssemblePrompt(ulactx.PromptRequest{
			Goal:    goal,
			Facts:   factsSnap,
			Step:    step,
			History: history,
			GUIMode: guiMode,
		})

		activeBrain, _ := d.getBrain()
		dec, err := activeBrain.Decide(ctx, brain.Request{
			TaskID:   id,
			Goal:     goal,
			Step:     step,
			Prompt:   prompt,
			LastTool: lastTool,
			LastExit: lastExit,
			LastOut:  lastOut,
			OnTime:   d.writeTimeHint,
			Record:   d.promptRecorder(id, step),
		})
		if err != nil {
			var qerr *brain.ErrQuotaExceeded
			if errors.As(err, &qerr) && d.cfg.QuotaSleepEnabled && quotaPauses < 6 {
				quotaPauses++
				wait := qerr.RetryAfter
				if wait <= 0 {
					wait = 2 * time.Second
				}
				if wait > 5*time.Hour {
					wait = 5 * time.Hour
				}
				resumeAt := time.Now().Add(wait).UTC()
				resumeStr := resumeAt.Format(time.RFC3339)
				pauseMsg := fmt.Sprintf("PAUSED — Quota reset at %s (%v)", resumeStr, wait)

				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "quota_paused",
					ExitCode: 0,
					Summary:  pauseMsg,
				})
				tr.mu.Lock()
				tr.snap.State = "paused_quota"
				tr.snap.Step = step
				tr.snap.PausedUntil = resumeStr
				tr.snap.Summary = pauseMsg
				tr.history = append([]ulactx.TurnMessage(nil), history...)
				tr.lastTool = lastTool
				tr.lastExit = lastExit
				tr.lastOut = lastOut
				tr.guiMode = guiMode
				tr.nextStep = step
				tr.quotaPauses = quotaPauses
				tr.pausedUntil = &resumeAt
				pauseSnap := tr.snap
				tr.mu.Unlock()

				d.persistTasks()
				d.writeHUDStatus(pauseSnap)
				d.narrateToTmux(fmt.Sprintf("[task %s] %s", id, pauseMsg))

				timer := time.NewTimer(wait)
				select {
				case <-ctx.Done():
					timer.Stop()
					return
				case <-timer.C:
				}

				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "quota_resumed",
					ExitCode: 0,
					Summary:  fmt.Sprintf("Resumed at step %d after quota cooldown", step),
				})
				tr.mu.Lock()
				tr.pausedUntil = nil
				tr.snap.PausedUntil = ""
				tr.snap.State = "running"
				tr.snap.Summary = fmt.Sprintf("Resumed step %d", step)
				runSnap := tr.snap
				tr.mu.Unlock()

				d.persistTasks()
				d.writeHUDStatus(runSnap)
				step--
				continue
			}

			summary := d.scrubber.Scrub(fmt.Sprintf("brain failure at step %d: %v", step, err))
			_ = rec.RecordStep(replay.AuditEntry{
				Step:     step,
				Event:    "brain_error",
				ExitCode: 1,
				Summary:  summary,
			})
			tr.mu.Lock()
			tr.snap.State = "failed"
			tr.snap.Step = step
			tr.snap.Summary = summary
			failSnap := tr.snap
			tr.mu.Unlock()
			d.persistTasks()
			d.writeHUDStatus(failSnap)
			tr.notifyStateChange()
			return
		}

		if dec.GUIMode {
			guiMode = true
		}

		toolBase := filepath.Base(strings.TrimSpace(dec.Tool))
		hasValidTool := strings.TrimSpace(dec.Tool) != "" && helpers.Known(toolBase)

		if dec.Done && !hasValidTool {
			if hint := d.unfinishedGoalHint(goal, history); hint != "" && step < maxSteps {
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "verification_retry",
					ExitCode: 0,
					Summary:  hint,
				})
				history = append(history, ulactx.TurnMessage{
					Step:    step,
					Action:  "verifier",
					Output:  hint,
					Summary: hint,
				})
				lastTool = "verifier"
				lastExit = 1
				lastOut = hint
				continue
			}
			d.completeTaskDone(tr, rec, id, step, dec.Summary, history)
			return
		}

		if !helpers.Known(toolBase) {
			msg := fmt.Sprintf("POLICY_DENY: disallowed tool %q", dec.Tool)
			_ = rec.RecordStep(replay.AuditEntry{
				Step:     step,
				Event:    "policy_deny",
				Tool:     dec.Tool,
				Args:     dec.Args,
				ExitCode: 3,
				Summary:  msg,
			})
			tr.mu.Lock()
			tr.snap.State = "failed"
			tr.snap.Step = step
			tr.snap.Summary = msg
			failSnap := tr.snap
			tr.mu.Unlock()
			d.persistTasks()
			d.writeHUDStatus(failSnap)
			tr.notifyStateChange()
			return
		}

		// ula-pkg-local / ula-fw-install install: ulad inspects the file
		// itself first, so the operator approves a report ulad produced (not
		// the AI's word), and pins the SHA-256 so a different file cannot be
		// installed after approval.
		preRC := -1
		preOut := ""
		approvalDetail := ""
		// ula-etc-patch: ulad previews the change itself (ula-etc-patch
		// --diff, run as root through the broker) so the operator approves
		// the actual diff, and pins the template's SHA-256 so the AI cannot
		// swap the template between approval and write. Done for every
		// patch, approved or not: the preview also keeps the template as
		// patches/<sha256>.tmpl for reproduce.sh.
		if toolBase == "ula-etc-patch" && !hasArg(dec.Args, "--diff") && !hasArg(dec.Args, "--grub-rebuild") {
			pinned, report, failOut, failRC := d.etcPatchPreflight(rec, dec.Args)
			if failRC != 0 {
				preOut, preRC = failOut, failRC
			} else {
				dec.Args = pinned
				approvalDetail = report
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "patch_preview",
					Tool:     toolBase,
					Args:     pinned,
					ExitCode: 0,
					Summary:  d.scrubber.Scrub(firstLineWithPrefix(report, "ETC_DIFF ")),
				})
			}
		} else if inspectedInstall[toolBase] && len(dec.Args) > 0 && dec.Args[0] == "install" {
			pinned, report, failOut, failRC := d.installPreflight(toolBase, dec.Args, rec.Dir())
			if failRC != 0 {
				preOut, preRC = failOut, failRC
			} else {
				dec.Args = pinned
				approvalDetail = report
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "install_inspect",
					Tool:     toolBase,
					Args:     pinned,
					ExitCode: 0,
					Summary:  d.scrubber.Scrub(inspectSummary(report)),
				})
			}
		} else if toolBase == "ula-pkg-install" && len(dec.Args) > 0 && dec.Args[0] == "install" && !isDryRun(dec.Args) {
			// The operator is asked only about packages that can be
			// installed, and sees source and size.
			report, failRC := d.pkgPreflight(dec.Args, rec.Dir())
			if failRC != 0 {
				preOut, preRC = report, failRC
			} else {
				approvalDetail = report
			}
		} else if toolBase == "ula-fsck" && len(dec.Args) > 0 && dec.Args[0] == "repair" && !isDryRun(dec.Args) {
			// The operator sees which file system it is and whether the
			// repair can be undone; a refused repair is not asked at all.
			report, failRC := d.runHelper("ula-fsck", append([]string{"repair", "--dry-run"}, dec.Args[1:]...), rec.Dir())
			if failRC != 0 {
				preOut, preRC = report, failRC
			} else {
				approvalDetail = report
			}
		} else if toolBase == "ula-kmod" && !isDryRun(dec.Args) && len(dec.Args) > 0 {
			// The operator sees every module that goes or comes and what it
			// cuts off; what is refused or changes nothing is not asked at all.
			report, failRC := d.runHelper("ula-kmod", append([]string{dec.Args[0], "--dry-run"}, dec.Args[1:]...), rec.Dir())
			if failRC != 0 || !strings.HasPrefix(report, "KMOD_PLAN ") {
				preOut, preRC = report, failRC
			} else {
				approvalDetail = report
			}
		} else if toolBase == "ula-mount-ctl" && len(dec.Args) > 0 && dec.Args[0] == "mount" && !isDryRun(dec.Args) {
			// The operator sees which file system it is; a refused source is
			// not asked at all.
			report, failRC := d.runHelper("ula-mount-ctl", append([]string{"mount", "--dry-run"}, dec.Args[1:]...), rec.Dir())
			if failRC != 0 || !strings.HasPrefix(report, "MOUNT_PLAN ") {
				preOut, preRC = report, failRC
			} else {
				approvalDetail = report
			}
		} else if toolBase == "ula-recover" && len(dec.Args) > 0 && !isDryRun(dec.Args) &&
			(dec.Args[0] == "image" || dec.Args[0] == "retry" || dec.Args[0] == "files") {
			// The operator sees which disk is copied and where to; what is
			// refused, still running or already finished is not asked at all.
			report, failRC := d.runHelper("ula-recover", append([]string{dec.Args[0], "--dry-run"}, dec.Args[1:]...), rec.Dir())
			if failRC != 0 || !strings.HasPrefix(report, "RECOVER_PLAN ") {
				preOut, preRC = report, failRC
			} else {
				approvalDetail = report
			}
		} else if host, ask := d.fetchAsks(toolBase, dec.Args); ask {
			// %+q: a host with look-alike letters must not pass for another.
			approvalDetail = fmt.Sprintf("FETCH_HOST %+q is not in allowed_hosts. Nothing has been sent to it yet.", host)
		}
		if out, ok := denied[toolBase+"\x00"+strings.Join(dec.Args, "\x00")]; ok && preRC < 0 {
			preOut, preRC = out, 3 // do not ask the same thing again
		}

		if reason := d.approvalReason(toolBase, dec.Args, dec.NeedsApproval); preRC < 0 && reason != "" {
			cmdStr := d.scrubber.Scrub(toolBase + " " + strings.Join(dec.Args, " "))
			_ = rec.RecordStep(replay.AuditEntry{
				Step:     step,
				Event:    "approval_requested",
				Tool:     toolBase,
				Args:     dec.Args,
				ExitCode: 0,
				Summary:  "Awaiting operator approval: " + cmdStr,
			})
			tr.mu.Lock()
			tr.snap.State = "awaiting_approval"
			tr.snap.Step = step
			tr.snap.PendingApproval = true
			tr.snap.PendingCommand = cmdStr
			tr.snap.PendingTool = toolBase
			tr.snap.ApprovalReason = reason
			if approvalDetail != "" {
				tr.snap.PendingCommand = cmdStr + "\n\n" + d.scrubber.Scrub(approvalDetail)
			}
			waitSnap := tr.snap
			tr.mu.Unlock()
			d.persistTasks()
			d.writeHUDStatus(waitSnap)
			tr.notifyStateChange()

			var ans approval
			select {
			case <-ctx.Done():
				return
			case ans = <-tr.approvalCh:
			}
			if !ans.allow && ans.reason != "" {
				preOut = "OPERATOR_DENIED reason: " + ans.reason + "\nDo not request this again. Take the reason into account and make another plan, or finish and say what is not possible.\n"
				preRC = 3
				denied[toolBase+"\x00"+strings.Join(dec.Args, "\x00")] = preOut
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "approval_denied",
					Tool:     toolBase,
					Args:     dec.Args,
					ExitCode: 3,
					Summary:  d.scrubber.Scrub("Denied by operator: " + ans.reason),
				})
			} else if !ans.allow {
				tr.mu.Lock()
				tr.snap.State = "denied"
				tr.snap.Summary = "Operator denied action: " + cmdStr
				denySnap := tr.snap
				tr.mu.Unlock()
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "approval_denied",
					Tool:     toolBase,
					Args:     dec.Args,
					ExitCode: 3,
					Summary:  "Denied by operator",
				})
				d.persistTasks()
				d.writeHUDStatus(denySnap)
				tr.notifyStateChange()
				return
			}
			if ans.allow {
				_ = rec.RecordStep(replay.AuditEntry{
					Step:     step,
					Event:    "approval_granted",
					Tool:     toolBase,
					Args:     dec.Args,
					ExitCode: 0,
					Summary:  "Approved by operator",
				})
			}
		}

		resolvedArgs, prepErr := d.prepareHelperArgs(rec, toolBase, dec.Args)
		if prepErr != nil {
			msg := d.scrubber.Scrub(prepErr.Error())
			tr.mu.Lock()
			tr.snap.State = "failed"
			tr.snap.Step = step
			tr.snap.Summary = msg
			failSnap := tr.snap
			tr.mu.Unlock()
			d.persistTasks()
			d.writeHUDStatus(failSnap)
			tr.notifyStateChange()
			return
		}

		isPkgLocalInstall := toolBase == "ula-pkg-local" && len(resolvedArgs) > 0 && resolvedArgs[0] == "install"
		if preRC < 0 && (toolBase == "ula-etc-patch" || toolBase == "ula-pkg-install" || isPkgLocalInstall) {
			d.ensurePreTaskSnapshot(tr, rec.Dir())
		}

		start := time.Now()
		var rawOut string
		var rc int
		if preRC >= 0 {
			rawOut, rc = preOut, preRC
		} else {
			rawOut, rc = d.runHelper(toolBase, resolvedArgs, rec.Dir())
		}
		durMs := time.Since(start).Milliseconds()

		scrubbedOut := d.scrubber.Scrub(rawOut)
		// Drop any raw secret copies aggressively after scrubbing.
		rawOut = ""
		d.narrateToTmux(fmt.Sprintf("[step %d] %s %s => rc=%d", step, toolBase, strings.Join(resolvedArgs, " "), rc))

		if toolBase == "ula-etc-snapshot" && rc == 0 && len(resolvedArgs) > 0 && resolvedArgs[0] == "commit" {
			if h := extractSnapshotHash(scrubbedOut); h != "" {
				tr.mu.Lock()
				if tr.preSnapshotHash == "" {
					tr.preSnapshotHash = h
				}
				tr.mu.Unlock()
			}
		}
		if toolBase == "ula-etc-patch" && rc == 0 {
			d.recordPatchedTargetAndPostSnapshot(tr, resolvedArgs, rec.Dir())
		}
		if toolBase == "ula-fw-install" && rc == 0 && preRC < 0 && len(resolvedArgs) > 0 && resolvedArgs[0] == "install" &&
			strings.Contains(rawOutForFW(scrubbedOut), "status=installed") {
			d.recordFirmwareInstall(tr, resolvedArgs)
		}

		windowOut, slicedLog, sliceErr := ulactx.SliceToolOutput(toolBase, rec.Dir(), step, scrubbedOut)
		if sliceErr != nil {
			windowOut = scrubbedOut
		}
		if slicedLog == "" && len(scrubbedOut) > 0 {
			slicedLog, _ = rec.WriteStepLog(step, scrubbedOut)
		}

		oneLine := singleLinePreview(windowOut, 180)
		_ = rec.RecordStep(replay.AuditEntry{
			Step:       step,
			Event:      "tool_exec",
			Tool:       toolBase,
			Args:       resolvedArgs,
			ExitCode:   rc,
			DurationMs: durMs,
			Summary:    oneLine,
			LogFile:    filepath.Base(slicedLog),
		})

		logBase := ""
		if slicedLog != "" {
			logBase = filepath.Base(slicedLog)
		}
		history = append(history, ulactx.TurnMessage{
			Step:    step,
			Action:  toolBase,
			Output:  windowOut,
			Summary: ulactx.SummarizeToolTurn(toolBase, rc, windowOut, oneLine),
			LogFile: logBase,
		})

		lastTool = toolBase
		lastExit = rc
		lastOut = windowOut

		tr.mu.Lock()
		tr.snap.Step = step
		tr.snap.LastTool = toolBase
		tr.snap.Summary = oneLine
		tr.history = append([]ulactx.TurnMessage(nil), history...)
		tr.lastTool = lastTool
		tr.lastExit = lastExit
		tr.lastOut = lastOut
		tr.guiMode = guiMode
		tr.nextStep = step + 1
		stepSnap := tr.snap
		tr.mu.Unlock()
		d.persistTasks()
		d.writeHUDStatus(stepSnap)

		if dec.Done && rc == 0 && d.unfinishedGoalHint(goal, history) == "" {
			d.completeTaskDone(tr, rec, id, step, dec.Summary, history)
			return
		}
	}

	_, _ = rec.CompileReproduceScript()
	d.refreshContextFiles()
	tr.mu.Lock()
	tr.snap.State = "done"
	tr.snap.Summary = "Reached max step budget cleanly."
	doneSnap := tr.snap
	tr.mu.Unlock()
	d.persistTasks()
	d.writeHUDStatus(doneSnap)
	tr.notifyStateChange()
}

// writeTimeHint saves the LLM server's time for ula-time-ctl.
func (d *Daemon) writeTimeHint(h timehint.Hint) {
	if err := timehint.Write(paths.TimeHint(d.cfg.RunDir), h); err != nil {
		log.Printf("time hint: %v", err)
	}
}

func (d *Daemon) completeTaskDone(tr *taskRecord, rec *replay.Recorder, id string, step int, rawSummary string, history []ulactx.TurnMessage) {
	summary := d.scrubber.Scrub(rawSummary)
	if summary == "" {
		summary = "Task completed."
	}
	_ = rec.RecordStep(replay.AuditEntry{
		Step:     step,
		Event:    "task_done",
		ExitCode: 0,
		Summary:  summary,
	})
	_, _ = rec.CompileReproduceScript()
	d.refreshContextFiles()
	tr.mu.Lock()
	tr.snap.State = "done"
	tr.snap.Step = step
	tr.snap.Summary = summary
	tr.history = append([]ulactx.TurnMessage(nil), history...)
	tr.nextStep = step
	doneSnap := tr.snap
	tr.mu.Unlock()
	d.persistTasks()
	d.writeHUDStatus(doneSnap)
	d.narrateToTmux(fmt.Sprintf("[task %s] done: %s", id, summary))
	tr.notifyStateChange()
}

func (d *Daemon) unfinishedGoalHint(goal string, history []ulactx.TurnMessage) string {
	lowGoal := strings.ToLower(goal)
	ranPatch := false
	ranSnapshot := false
	wroteWorkspaceFile := ""
	for _, h := range history {
		if h.Action == "ula-etc-patch" && strings.HasPrefix(h.Summary, "rc=0 ") {
			ranPatch = true
		}
		if h.Action == "ula-etc-snapshot" && strings.HasPrefix(h.Summary, "rc=0 ") {
			ranSnapshot = true
		}
		if h.Action == "ula-fs" && strings.Contains(h.Output, "FS_OK action=write path=") {
			if idx := strings.Index(h.Output, "path="); idx >= 0 {
				rest := h.Output[idx+len("path="):]
				if fields := strings.Fields(rest); len(fields) > 0 {
					wroteWorkspaceFile = fields[0]
				}
			}
		}
	}
	if !ranSnapshot && strings.Contains(lowGoal, "snapshot") && strings.Contains(lowGoal, "/etc") {
		return "INCOMPLETE_TASK: Goal requires an /etc snapshot, but ula-etc-snapshot has not been executed yet. Call tool=\"ula-etc-snapshot\" with args=[\"commit\", \"--reason\", \"...\"] before setting done=true."
	}
	needsPatch := (strings.Contains(lowGoal, "patch") && (strings.Contains(lowGoal, "/etc/") || strings.Contains(lowGoal, "config") || strings.Contains(lowGoal, ".conf"))) ||
		(wroteWorkspaceFile != "" && (strings.Contains(lowGoal, "/etc/") || strings.Contains(lowGoal, "patch")))
	if !ranPatch && needsPatch {
		tmplHint := "<template-file>"
		if wroteWorkspaceFile != "" {
			tmplHint = wroteWorkspaceFile
		}
		targetHint := "</etc/target.conf>"
		for _, tok := range strings.Fields(goal) {
			cleanTok := strings.Trim(tok, ",.;:\"'`()")
			if strings.HasPrefix(cleanTok, "/etc/") {
				targetHint = cleanTok
				break
			}
		}
		return fmt.Sprintf("INCOMPLETE_TASK: You have not executed ula-etc-patch yet. Call tool=\"ula-etc-patch\" with args=[\"--target\", %q, \"--template\", %q] before setting done=true.", targetHint, tmplHint)
	}
	return ""
}

func extractSnapshotHash(out string) string {
	m := snapshotHashRe.FindStringSubmatch(out)
	if len(m) >= 2 {
		return m[1]
	}
	return ""
}

func safeSnapshotSlug(id string) string {
	var b strings.Builder
	for i := 0; i < len(id); i++ {
		c := id[i]
		if (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' {
			b.WriteByte(c)
		}
	}
	if b.Len() == 0 {
		return "task"
	}
	return b.String()
}

func (d *Daemon) ensurePreTaskSnapshot(tr *taskRecord, taskDir string) {
	tr.mu.Lock()
	already := tr.preSnapshotHash != ""
	id := tr.snap.ID
	tr.mu.Unlock()
	if already {
		return
	}
	out, rc := d.runHelper("ula-etc-snapshot", []string{"commit", "--reason", "pre-" + safeSnapshotSlug(id)}, taskDir)
	if rc == 0 {
		if h := extractSnapshotHash(out); h != "" {
			tr.mu.Lock()
			if tr.preSnapshotHash == "" {
				tr.preSnapshotHash = h
			}
			tr.mu.Unlock()
		}
	}
}

func (d *Daemon) recordPatchedTargetAndPostSnapshot(tr *taskRecord, resolvedArgs []string, taskDir string) {
	var targetPath string
	for i := 0; i+1 < len(resolvedArgs); i++ {
		if resolvedArgs[i] == "--target" {
			targetPath = resolvedArgs[i+1]
			break
		}
	}
	if targetPath != "" {
		rel := targetPath
		cleanTarget := filepath.Clean(targetPath)
		if d.cfg.EtcRoot != "" {
			cleanRoot := filepath.Clean(d.cfg.EtcRoot)
			if r, err := filepath.Rel(cleanRoot, cleanTarget); err == nil && !strings.HasPrefix(r, "..") && r != "." {
				rel = r
			} else if strings.HasPrefix(cleanTarget, "/etc/") {
				rel = strings.TrimPrefix(cleanTarget, "/etc/")
			} else if strings.HasPrefix(cleanTarget, "/") {
				rel = filepath.Base(cleanTarget)
			}
		} else if strings.HasPrefix(cleanTarget, "/etc/") {
			rel = strings.TrimPrefix(cleanTarget, "/etc/")
		}
		tr.mu.Lock()
		exists := false
		for _, p := range tr.patchedFiles {
			if p == rel {
				exists = true
				break
			}
		}
		if !exists {
			tr.patchedFiles = append(tr.patchedFiles, rel)
		}
		if tr.preSnapshotHash != "" && len(tr.patchedFiles) > 0 {
			tr.snap.CanRollback = true
		}
		id := tr.snap.ID
		tr.mu.Unlock()

		_, _ = d.runHelper("ula-etc-snapshot", []string{"commit", "--reason", "post-" + safeSnapshotSlug(id)}, taskDir)
	}
}

// inspectedInstall lists helpers whose "install" ulad inspects first.
var inspectedInstall = map[string]bool{"ula-pkg-local": true, "ula-fw-install": true}

// pkgPreflight runs "ula-pkg-install check" for the packages of an install
// request. It returns the report for the approval request, or, with a non-zero
// exit code, the result to give the AI instead of asking the operator.
func (d *Daemon) pkgPreflight(args []string, taskDir string) (string, int) {
	for i, a := range args {
		if a == "--" && i+1 < len(args) {
			return d.runHelper("ula-pkg-install", append([]string{"check"}, args[i:]...), taskDir)
		}
	}
	return "usage: ula-pkg-install install -- <pkg...>", 2
}

// installPreflight runs "<tool> inspect" for an install request and returns
// the install args with --sha256 pinned to the file ulad just inspected,
// plus the inspect report (with the file's provenance) for the approval
// request. If inspection fails, or the AI passed a different --sha256, it
// returns the output and exit code to report as the step's result instead
// (no approval is asked).
func (d *Daemon) installPreflight(tool string, args []string, taskDir string) (pinned []string, report, failOut string, failRC int) {
	usage := "usage: " + tool + " install [--sha256 <hex>] " + map[string]string{
		"ula-pkg-local":  "<archive>",
		"ula-fw-install": "--dest <rel-path> [--rebuild-initramfs] <file>",
	}[tool]
	var src, wantSHA, dest string
	initramfs := false
	for i := 1; i < len(args); i++ {
		switch {
		case args[i] == "--sha256" && i+1 < len(args):
			wantSHA = strings.ToLower(args[i+1])
			i++
		case tool == "ula-fw-install" && args[i] == "--dest" && i+1 < len(args):
			dest = args[i+1]
			i++
		case tool == "ula-fw-install" && args[i] == "--rebuild-initramfs":
			initramfs = true
		case !strings.HasPrefix(args[i], "-") && src == "":
			src = args[i]
		default:
			return nil, "", usage, 2
		}
	}
	if src == "" || (tool == "ula-fw-install" && dest == "") {
		return nil, "", usage, 2
	}
	inspectArgs := []string{"inspect", src}
	okPrefix := "PKG_LOCAL_INSPECT_OK "
	if tool == "ula-fw-install" {
		inspectArgs = []string{"inspect", "--dest", dest, src}
		okPrefix = "FW_INSPECT_OK "
	}
	out, rc := d.runHelper(tool, inspectArgs, taskDir)
	if rc != 0 {
		return nil, "", out, rc
	}
	sha := ""
	for _, line := range strings.Split(out, "\n") {
		if strings.HasPrefix(line, okPrefix) {
			for _, f := range strings.Fields(line) {
				if v, ok := strings.CutPrefix(f, "sha256="); ok && len(v) == 64 {
					sha = v
				}
			}
		}
	}
	if sha == "" {
		return nil, "", tool + " inspect did not report a SHA-256\n" + out, 1
	}
	if wantSHA != "" && wantSHA != sha {
		return nil, "", fmt.Sprintf("SECURITY_DENY: file changed since inspection (sha256 %s, requested %s)\n", sha, wantSHA), 3
	}
	report = "PROVENANCE " + d.provenance(sha) + "\n" + out
	if tool == "ula-fw-install" {
		pinned = []string{"install", "--sha256", sha, "--dest", dest}
		if initramfs {
			pinned = append(pinned, "--rebuild-initramfs")
		}
		return append(pinned, src), report, "", 0
	}
	return []string{"install", "--sha256", sha, src}, report, "", 0
}

// etcPatchPreflight runs "ula-etc-patch --diff" for a patch request. It
// returns the patch args (paths resolved as for the real run) with --sha256
// pinned to the template ulad just previewed, and the diff for the approval
// request. If the preview fails (the real write would fail the same way), or
// the AI passed a different --sha256, it returns the output and exit code to
// report as the step's result instead; no approval is asked.
func (d *Daemon) etcPatchPreflight(rec *replay.Recorder, args []string) (pinned []string, report, failOut string, failRC int) {
	resolved, err := d.prepareHelperArgs(rec, "ula-etc-patch", args)
	if err != nil {
		return nil, "", err.Error(), 1
	}
	var wantSHA string
	base := make([]string, 0, len(resolved)+2)
	for i := 0; i < len(resolved); i++ {
		if resolved[i] == "--sha256" && i+1 < len(resolved) {
			wantSHA = strings.ToLower(resolved[i+1])
			i++
			continue
		}
		base = append(base, resolved[i])
	}
	out, rc := d.runHelper("ula-etc-patch", append([]string{"--diff"}, base...), rec.Dir())
	if rc != 0 {
		return nil, "", out, rc
	}
	sha := ""
	for _, f := range strings.Fields(firstLineWithPrefix(out, "ETC_DIFF ")) {
		if v, ok := strings.CutPrefix(f, "sha256="); ok && len(v) == 64 {
			sha = v
		}
	}
	if sha == "" {
		return nil, "", "ula-etc-patch --diff did not report a SHA-256\n" + out, 1
	}
	if wantSHA != "" && wantSHA != sha {
		return nil, "", fmt.Sprintf("SECURITY_DENY: template changed since preview (sha256 %s, requested %s)\n", sha, wantSHA), 3
	}
	return append(base, "--sha256", sha), out, "", 0
}

// isDryRun reports whether a helper reads --dry-run as an option.
func isDryRun(args []string) bool { return helpers.HasOption(args, "--dry-run") }

func hasArg(args []string, want string) bool {
	for _, a := range args {
		if a == want {
			return true
		}
	}
	return false
}

// firstLine returns text up to its first newline.
func firstLine(text string) string {
	line, _, _ := strings.Cut(text, "\n")
	return line
}

func firstLineWithPrefix(text, prefix string) string {
	for _, line := range strings.Split(text, "\n") {
		if strings.HasPrefix(line, prefix) {
			return line
		}
	}
	return ""
}

// inspectSummary keeps the one-line facts of an inspect report.
func inspectSummary(report string) string {
	var keep []string
	for _, line := range strings.Split(report, "\n") {
		for _, p := range []string{"PROVENANCE ", "PACKAGE ", "DEPENDS ", "FILES ", "SCRIPTS ", "FW_INSPECT ", "FW_TARGET "} {
			if strings.HasPrefix(line, p) {
				keep = append(keep, line)
			}
		}
	}
	return strings.Join(keep, " | ")
}

// rawOutForFW returns the FW_OK line of ula-fw-install output.
func rawOutForFW(out string) string {
	for _, line := range strings.Split(out, "\n") {
		if strings.HasPrefix(line, "FW_OK ") {
			return line
		}
	}
	return ""
}

// recordFirmwareInstall remembers a firmware file for "ula rollback".
func (d *Daemon) recordFirmwareInstall(tr *taskRecord, args []string) {
	dest, initramfs := "", false
	for i := 0; i < len(args); i++ {
		if args[i] == "--dest" && i+1 < len(args) {
			dest = args[i+1]
		}
		if args[i] == "--rebuild-initramfs" {
			initramfs = true
		}
	}
	if dest == "" {
		return
	}
	if initramfs {
		dest += "+initramfs"
	}
	tr.mu.Lock()
	tr.firmwareFiles = append(tr.firmwareFiles, dest)
	tr.snap.CanRollback = true
	tr.mu.Unlock()
}

// ledgerTaskID keeps only characters a task id can have, so the ledger
// stays one tab-separated line per download.
func ledgerTaskID(task string) string {
	return strings.Map(func(r rune) rune {
		if r == '-' || r == '_' || (r >= '0' && r <= '9') || (r >= 'a' && r <= 'z') || (r >= 'A' && r <= 'Z') {
			return r
		}
		return -1
	}, task)
}

func (d *Daemon) recordFetch(sha, url, task string) {
	d.ledgerMu.Lock()
	defer d.ledgerMu.Unlock()
	if d.fetchLedger == nil {
		d.fetchLedger = map[string]string{}
	}
	now := time.Now().UTC().Format(time.RFC3339)
	url = strings.ReplaceAll(strings.ReplaceAll(url, "\t", "%09"), "\n", "%0A")
	d.fetchLedger[sha] = url + " at " + now
	f, err := os.OpenFile(d.ledgerPath(), os.O_APPEND|os.O_CREATE|os.O_WRONLY, 0o600)
	if err != nil {
		return
	}
	defer f.Close()
	fmt.Fprintf(f, "%s\t%s\t%s\t%s\n", sha, url, now, ledgerTaskID(task))
	d.ledgerEntries++
	st, err := f.Stat()
	if d.ledgerEntries > ledgerMaxEntries || (err == nil && st.Size() > ledgerMaxBytes) {
		d.loadFetchLedgerLocked() // prunes
	}
}

// fetchLogMax caps GET /api/fetch-log and `ula fetch-log`.
const fetchLogMax = 500

// FetchLog lists ula-fetch downloads from the ledger, newest first, at most
// fetchLogMax entries. URLs were scrubbed when recorded; the Web UI scrubs
// the response again.
func (d *Daemon) FetchLog() []webui.FetchLogEntry {
	d.ledgerMu.Lock()
	defer d.ledgerMu.Unlock()
	out := []webui.FetchLogEntry{}
	lines, _, err := d.readLedgerTail()
	if err != nil {
		return out
	}
	for i := len(lines) - 1; i >= 0 && len(out) < fetchLogMax; i-- {
		if e, ok := parseLedgerLine(lines[i]); ok {
			out = append(out, e)
		}
	}
	return out
}

// Helpers is the helper table shown by the Web UI, with what is installed.
func (d *Daemon) Helpers() helpers.Catalog {
	c := helpers.Describe()
	for i := range c.Helpers {
		h := &c.Helpers[i]
		if h.Tier == helpers.Daemon {
			continue
		}
		_, err := os.Stat(filepath.Join(d.cfg.LibexecDir, h.Name))
		if err == nil || errors.Is(err, os.ErrNotExist) {
			ok := err == nil
			h.Installed = &ok
		}
	}
	return c
}

// FetchPolicy is the read-only [fetch] policy shown by the Web UI.
func (d *Daemon) FetchPolicy() webui.FetchPolicyView {
	if d.fetchPol == nil {
		return webui.FetchPolicyView{Mode: fetch.ModeOff, AllowedHosts: []string{}, AllowedPorts: []int{}, SourceHosts: []string{}}
	}
	c := d.fetchPol.Config()
	v := webui.FetchPolicyView{
		Mode:           c.Mode,
		AllowedHosts:   append([]string{}, c.AllowedHosts...),
		AllowedPorts:   append([]int{}, c.AllowedPorts...),
		AllowPlainHTTP: c.AllowPlainHTTP,
		MaxBytes:       c.MaxBytes,
		PackageProxy:   c.ProxyListen != "",
		AskUnlisted:    c.AskUnlisted,
		SourceHosts:    []string{},
	}
	if c.Mode == fetch.ModeSources {
		v.SourceHosts = d.fetchPol.SourceHosts()
	}
	return v
}

// provenance says where a file with this SHA-256 came from.
func (d *Daemon) provenance(sha string) string {
	d.ledgerMu.Lock()
	src, ok := d.fetchLedger[sha]
	since := d.ledgerSince
	d.ledgerMu.Unlock()
	if ok {
		return "downloaded by ula-fetch from " + src
	}
	if since != "" {
		return "NOT downloaded by ula-fetch since " + since + " (older records were removed): built, edited or copied by the AI, or downloaded before that. Check where it came from before approving"
	}
	return "NOT downloaded by ula-fetch: built, edited or copied by the AI. Check where it came from before approving"
}

// approvalReason says why a step must wait for the operator: "always"
// (helpers.Always or [fetch] ask_unlisted, under every policy), "policy" (approval_policy), or
// "requested" (the AI asked for approval itself); "" means it runs now.
func (d *Daemon) approvalReason(toolBase string, args []string, requested bool) string {
	if _, ask := d.fetchAsks(toolBase, args); ask {
		return "always"
	}
	if d.requiresApproval(toolBase, args) {
		if helpers.AskFor(toolBase, args) == helpers.Always {
			return "always"
		}
		return "policy"
	}
	if requested {
		return "requested"
	}
	return ""
}

// fetchAsks: with [fetch] ask_unlisted, ula-fetch waits for the operator
// before anything is sent to a host that is not in allowed_hosts.
func (d *Daemon) fetchAsks(toolBase string, args []string) (host string, ask bool) {
	if toolBase != "ula-fetch" || d.fetchPol == nil {
		return "", false
	}
	rawURL, name, ok := parseFetchArgs(args)
	if !ok {
		return "", false // runFetchTool answers with the usage
	}
	return d.fetchPol.NeedsApproval(rawURL, name)
}

// requiresApproval applies approval_policy to the table in internal/helpers.
func (d *Daemon) requiresApproval(toolBase string, args []string) bool {
	d.mu.RLock()
	policy := d.prefs["approval_policy"]
	d.mu.RUnlock()
	return helpers.AskFor(toolBase, args).Under(policy)
}

func (d *Daemon) prepareHelperArgs(rec *replay.Recorder, toolBase string, args []string) ([]string, error) {
	out := append([]string(nil), args...)

	if toolBase == "ula-dmesg" && d.cfg.DmesgSample != "" {
		hasInput := false
		for _, a := range out {
			if a == "--input-file" {
				hasInput = true
				break
			}
		}
		if !hasInput {
			out = append(out, "--input-file", d.cfg.DmesgSample)
		}
	}

	if toolBase == "ula-etc-patch" {
		for i := 0; i+1 < len(out); i++ {
			// A relative target is relative to the etc root
			// ("default/grub", "NetworkManager/system-connections/x");
			// ula-etc-patch refuses traversal and non-allowlisted paths.
			if out[i] == "--target" && !strings.HasPrefix(out[i+1], "/") {
				if rel := filepath.Clean(out[i+1]); rel != ".." && !strings.HasPrefix(rel, "../") {
					out[i+1] = filepath.Join(d.cfg.EtcRoot, rel)
				}
			}
			if out[i] == "--template" && !strings.HasPrefix(out[i+1], "/") {
				tmplPath, err := d.resolveTemplate(rec, out[i+1])
				if err != nil {
					return nil, err
				}
				out[i+1] = tmplPath
			}
		}
	}

	return out, nil
}

// resolveTemplate finds a relative --template: in the task's patches/, else in
// the workspace, where the AI writes files. A missing file is reported by
// ula-etc-patch. Only the demo backend, which writes no files, gets its two
// templates made here.
func (d *Daemon) resolveTemplate(rec *replay.Recorder, name string) (string, error) {
	base := filepath.Base(name)
	kept := filepath.Join(rec.Dir(), "patches", base)
	if _, err := os.Stat(kept); err == nil {
		return kept, nil
	}
	d.mu.RLock()
	demo := d.brainCfg.Backend == "demo"
	d.mu.RUnlock()
	if demo && base == "grub_demo.tmpl" {
		return rec.SavePatch(base, "GRUB_DEFAULT=0\nGRUB_TIMEOUT=3\nGRUB_CMDLINE_LINUX_DEFAULT=\"quiet\"\nGRUB_CMDLINE_LINUX=\"\"\n")
	}
	if demo && base == "wifi_demo.tmpl" {
		secretName := "wifi_psk"
		if names := d.scrubber.ListNames(); len(names) > 0 && !slices.Contains(names, secretName) {
			secretName = names[0]
		}
		return rec.SavePatch(base, fmt.Sprintf("network={\n  ssid=\"ULA-POC\"\n  psk=\"{{ULA_SECRET:%s}}\"\n}\n", secretName))
	}
	if !filepath.IsLocal(name) {
		name = base
	}
	return filepath.Join(d.cfg.StateDir, "workspace", name), nil
}

func (d *Daemon) resolveX11RunDir() string {
	sub := filepath.Join(d.cfg.RunDir, "x11")
	for _, marker := range []string{"display", "tmux.sock", "panel-events.log", "ula-see-cache.json"} {
		if _, err := os.Stat(filepath.Join(sub, marker)); err == nil {
			return sub
		}
	}
	if _, err := os.Stat(filepath.Join(d.cfg.RunDir, "display")); err == nil {
		return d.cfg.RunDir
	}
	if info, err := os.Stat(sub); err == nil && info.IsDir() {
		return sub
	}
	return d.cfg.RunDir
}

func (d *Daemon) resolveDisplay() string {
	for _, p := range []string{
		filepath.Join(d.cfg.RunDir, "x11", "display"),
		filepath.Join(d.cfg.RunDir, "display"),
	} {
		if b, err := os.ReadFile(p); err == nil {
			if disp := strings.TrimSpace(string(b)); disp != "" {
				return disp
			}
		}
	}
	return d.cfg.Display
}

func (d *Daemon) hasActiveWorker() bool {
	d.workerMu.Lock()
	defer d.workerMu.Unlock()
	if d.workerPollers > 0 {
		return true
	}
	return !d.workerLastSeen.IsZero() && time.Since(d.workerLastSeen) < 35*time.Second
}

func (d *Daemon) needsWorkerFactSync() bool {
	d.mu.RLock()
	defer d.mu.RUnlock()
	if d.facts == nil {
		return true
	}
	st := d.facts.Values["STATUS"]
	if st == "PROBE_FALLBACK" || st == "PROBE_UNAVAILABLE" {
		return true
	}
	return strings.TrimSpace(d.facts.Values["FSMAP"]) == ""
}

func (d *Daemon) syncFactsFromWorker() {
	if !d.hasActiveWorker() {
		return
	}
	hwEnv := []string{
		"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
	}
	if hwRaw, rc := d.dispatchToWorker("ula-hw-probe", []string{"--kv"}, hwEnv, 10); rc == 0 && strings.TrimSpace(hwRaw) != "" {
		if parsed, err := ulactx.ParseFactKV(hwRaw); err == nil {
			d.mu.Lock()
			if d.facts != nil {
				if parsed.Values["STATUS"] == "" {
					delete(d.facts.Values, "STATUS")
				}
				for k, v := range parsed.Values {
					d.facts.Values[k] = v
				}
			} else {
				d.facts = parsed
			}
			d.mu.Unlock()
		}
	}

	fsEnv := []string{
		"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
		"ULA_FS_WRITE_ROOT=" + filepath.Join(d.cfg.StateDir, "workspace"),
	}
	if d.cfg.EtcRoot != "" && filepath.Clean(d.cfg.EtcRoot) != "/etc" {
		fsEnv = append(fsEnv, "ULA_ETC_ROOT="+d.cfg.EtcRoot)
	}
	if fsRaw, rc := d.dispatchToWorker("ula-fs", []string{"map", "--kv"}, fsEnv, 10); rc == 0 {
		trimmed := strings.TrimSpace(fsRaw)
		if strings.HasPrefix(trimmed, "FSMAP=") {
			val := strings.TrimPrefix(trimmed, "FSMAP=")
			if cleanMap, err := ulactx.SanitizeFactValue(val); err == nil && cleanMap != "" {
				d.mu.Lock()
				if d.facts != nil {
					d.facts.Values["FSMAP"] = cleanMap
				}
				d.mu.Unlock()
			}
		}
	}

	secretNames := d.scrubber.ListNames()
	prefs := d.Prefs()
	d.mu.Lock()
	if d.facts != nil {
		_ = d.facts.Save(d.factsPath)
		_ = d.facts.SaveThreeTierCache(filepath.Join(d.cfg.StateDir, "context"), secretNames, prefs, d.resolveDisplay())
	}
	d.mu.Unlock()
}

func (d *Daemon) dispatchToWorker(toolBase string, args, env []string, timeoutSec int) (string, int) {
	if timeoutSec <= 0 {
		timeoutSec = 20
	}
	d.workerMu.Lock()
	d.workerSeq++
	jobID := fmt.Sprintf("job-%d-%d", time.Now().UnixNano(), d.workerSeq)
	resCh := make(chan workerExecResult, 1)
	d.workerPending[jobID] = resCh
	d.workerMu.Unlock()

	defer func() {
		d.workerMu.Lock()
		delete(d.workerPending, jobID)
		d.workerMu.Unlock()
	}()

	req := workerExecRequest{
		ID:         jobID,
		Tool:       toolBase,
		Args:       args,
		Env:        env,
		TimeoutSec: timeoutSec,
	}

	enqueueTimer := time.NewTimer(3 * time.Second)
	defer enqueueTimer.Stop()
	select {
	case d.workerJobCh <- req:
	case <-enqueueTimer.C:
		return fmt.Sprintf("worker queue full dispatching %s", toolBase), 1
	}

	waitTimer := time.NewTimer(time.Duration(timeoutSec+5) * time.Second)
	defer waitTimer.Stop()
	select {
	case res := <-resCh:
		return res.Output, res.ExitCode
	case <-waitTimer.C:
		return fmt.Sprintf("worker execution timeout for %s", toolBase), 1
	}
}

// tierCBrokerSock returns the ula-tierc-broker socket path, or "" when no
// broker is running (development, Docker, and test setups run Tier C helpers
// in-process or unprivileged through the worker instead).
func (d *Daemon) tierCBrokerSock() string {
	sock := os.Getenv("ULA_TIERC_SOCK")
	if sock == "" {
		sock = filepath.Join(d.cfg.RunDir, "tierc.sock")
	}
	if st, err := os.Stat(sock); err == nil && st.Mode()&os.ModeSocket != 0 {
		return sock
	}
	return ""
}

func (d *Daemon) runHelper(toolBase string, args []string, taskDir string) (string, int) {
	if toolBase == "ula-fetch" {
		return d.runFetchTool(args, filepath.Base(taskDir))
	}
	x11Dir := d.resolveX11RunDir()
	env := []string{
		"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
		"DISPLAY=" + d.resolveDisplay(),
		"XAUTHORITY=" + filepath.Join(x11Dir, "xauth"),
		"ULA_TASK_DIR=" + taskDir,
		"ULA_SEE_CACHE=" + filepath.Join(x11Dir, "ula-see-cache.json"),
		"ULA_TMUX_PANE_FILE=" + filepath.Join(x11Dir, "tmux-pane.txt"),
		"ULA_PANEL_EVENTS=" + filepath.Join(x11Dir, "panel-events.log"),
		"ULA_DOC_PROXY_SOCK=" + filepath.Join(d.cfg.RunDir, "doc-proxy.sock"),
		"ULA_GIT_DIR=" + filepath.Join(d.cfg.StateDir, "etc-git"),
		"ULA_FS_WRITE_ROOT=" + filepath.Join(d.cfg.StateDir, "workspace"),
	}
	if d.cfg.EtcRoot != "" && filepath.Clean(d.cfg.EtcRoot) != "/etc" {
		env = append(env,
			"ULA_ETC_ROOT="+d.cfg.EtcRoot,
			"ULA_TEST_ETC_ROOT="+d.cfg.EtcRoot,
		)
	}
	if mockPkg := os.Getenv("ULA_MOCK_DRYRUN_OUTPUT"); mockPkg != "" {
		env = append(env, "ULA_MOCK_DRYRUN_OUTPUT="+mockPkg)
	}
	// Unprivileged test runs only: the broker drops every ULA_TEST_* variable,
	// and ula-pkg-local ignores them when it runs as root.
	for _, k := range []string{"ULA_TEST_PKG_LOCAL_ROOT", "ULA_TEST_PKG_LOCAL_STAGE", "ULA_TEST_PKG_BIN_DIR",
		"ULA_TEST_FW_SRC_ROOT", "ULA_TEST_FW_STAGE", "ULA_TEST_FW_ROOT", "ULA_TEST_FW_INITRAMFS", "ULA_TEST_CERT_ETC",
		"ULA_TEST_BOOT_ROOT", "ULA_TEST_GRUB_MKCONFIG"} {
		if v := os.Getenv(k); v != "" {
			env = append(env, k+"="+v)
		}
	}

	// Tier C (root) helpers go through ula-tierc-broker, which only accepts
	// jobs from UID ulad. The worker (UID ula) has no sudo rights, so ulad's
	// approval gate cannot be bypassed from the AI side.
	if helpers.IsTierC(toolBase) {
		if sock := d.tierCBrokerSock(); sock != "" {
			timeout := 120
			if strings.HasPrefix(toolBase, "ula-pkg-") || toolBase == "ula-fw-install" || toolBase == "ula-fsck" || toolBase == "ula-recover" {
				timeout = 900
			}
			res, err := tierc.NewClient(sock).Exec(tierc.Request{Tool: toolBase, Args: args, Env: env, TimeoutSec: timeout})
			if err != nil {
				return d.scrubber.Scrub(err.Error()), 1
			}
			return res.Output, res.ExitCode
		}
	}

	timeoutSec := helperTimeoutSec(toolBase, args)
	if d.hasActiveWorker() {
		return d.dispatchToWorker(toolBase, args, env, timeoutSec)
	}

	env = append(env, "ULA_VAULT_PATH="+d.vaultPath)

	binPath := filepath.Join(d.cfg.LibexecDir, toolBase)
	ctx, cancel := context.WithTimeout(context.Background(), time.Duration(timeoutSec)*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, binPath, args...)
	cmd.Env = env

	outBytes, err := cmd.CombinedOutput()
	rc := 0
	if err != nil {
		var exitErr *exec.ExitError
		if errors.As(err, &exitErr) {
			rc = exitErr.ExitCode()
		} else {
			rc = 1
			if len(outBytes) == 0 {
				return fmt.Sprintf("exec %s failed: %v", binPath, err), rc
			}
		}
	}
	return string(outBytes), rc
}

// helperTimeoutSec is how long a Tier A/B helper may run. 20 s, except
// `ula-net-diag lldp`, which listens up to its --timeout (default 31 s,
// LLDP is sent every 30 s) and gets 10 s on top, and `ula-net-diag pmtud`
// (at most 20 s of probing) with 30 s. The worker caps at 600 s.
func helperTimeoutSec(toolBase string, args []string) int {
	if toolBase == "ula-net-diag" && len(args) > 0 && args[0] == "lldp" {
		listen := 31
		for i := 1; i+1 < len(args); i++ {
			if args[i] == "--timeout" {
				if n, err := strconv.Atoi(args[i+1]); err == nil && n >= 5 && n <= 65 {
					listen = n
				}
			}
		}
		return listen + 10
	}
	if toolBase == "ula-net-diag" && len(args) > 0 && args[0] == "pmtud" {
		return 30
	}
	switch toolBase { // slow, and they stop at least 20 s earlier themselves
	case "ula-pkg-verify", "ula-aur":
		return 600
	case "ula-sec-audit", "ula-stress":
		return 300
	}
	return 20
}

func singleLinePreview(s string, maxLen int) string {
	s = strings.TrimSpace(strings.ReplaceAll(strings.ReplaceAll(s, "\r", ""), "\n", " | "))
	if len(s) > maxLen {
		return s[:maxLen] + "..."
	}
	return s
}

func (d *Daemon) narrateToTmux(line string) {
	x11Dir := d.resolveX11RunDir()
	tmuxSock := filepath.Join(x11Dir, "tmux.sock")
	if _, err := os.Stat(tmuxSock); err != nil {
		return
	}
	clean := d.scrubber.Scrub(line)
	var b strings.Builder
	for i := 0; i < len(clean) && i < 160; i++ {
		c := clean[i]
		isSafe := (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
			c == ' ' || c == '.' || c == ',' || c == ':' || c == '_' || c == '=' || c == '#' ||
			c == '/' || c == '-' || c == '[' || c == ']' || c == '(' || c == ')' || c == '+'
		if isSafe {
			b.WriteByte(c)
		} else {
			b.WriteByte(' ')
		}
	}
	safeText := strings.TrimSpace(b.String())
	if safeText == "" {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	_ = exec.CommandContext(ctx, "tmux", "-S", tmuxSock, "send-keys", "-t", "ula", "echo '"+safeText+"'", "C-m").Run()
	if paneOut, err := exec.CommandContext(ctx, "tmux", "-S", tmuxSock, "capture-pane", "-p", "-t", "ula").Output(); err == nil {
		paneFile := filepath.Join(x11Dir, "tmux-pane.txt")
		_ = os.WriteFile(paneFile, d.scrubber.ScrubBytes(paneOut), 0o644)
	}
}

func (d *Daemon) operatorHandler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("/v1/ask", d.handleOpAsk)
	mux.HandleFunc("/v1/status", d.handleOpStatus)
	mux.HandleFunc("/v1/logs", d.handleOpLogs)
	mux.HandleFunc("/v1/fetch-log", d.handleOpFetchLog)
	mux.HandleFunc("/v1/approve", d.handleOpApprove)
	mux.HandleFunc("/v1/rollback", d.handleOpRollback)
	mux.HandleFunc("/v1/export", d.handleOpExport)
	mux.HandleFunc("/v1/prompts", d.handleOpPrompts)
	mux.HandleFunc("/v1/pref", d.handleOpPref)
	mux.HandleFunc("/v1/auth/token", d.handleOpToken)
	mux.HandleFunc("/v1/auth/login", d.handleOpLogin)
	mux.HandleFunc("/v1/secret/set", d.handleOpSecretSet)
	mux.HandleFunc("/v1/secret/list", d.handleOpSecretList)
	mux.HandleFunc("/v1/secret/rm", d.handleOpSecretRm)
	mux.HandleFunc("/v1/reload", d.handleOpReload)
	mux.HandleFunc("/v1/secret/bind", d.handleOpSecretBind)
	mux.HandleFunc("/v1/secret/unbind", d.handleOpSecretUnbind)
	return mux
}

func (d *Daemon) workerHandler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("/v1/health", func(w http.ResponseWriter, r *http.Request) {
		writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "role": "worker"}, d.scrubber)
	})
	mux.HandleFunc("/v1/facts", func(w http.ResponseWriter, r *http.Request) {
		writeScrubbedJSON(w, http.StatusOK, d.Facts(), d.scrubber)
	})
	mux.HandleFunc("/v1/jobs/next", d.handleWorkerNextJob)
	mux.HandleFunc("/v1/jobs/result", d.handleWorkerJobResult)
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		http.Error(w, "forbidden on worker socket", http.StatusForbidden)
	})
	return mux
}

func (d *Daemon) handleWorkerNextJob(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	d.workerMu.Lock()
	d.workerPollers++
	d.workerLastSeen = time.Now()
	triggerSync := !d.workerFactsSynced && d.needsWorkerFactSync()
	if triggerSync {
		d.workerFactsSynced = true
	}
	d.workerMu.Unlock()

	if triggerSync {
		go d.syncFactsFromWorker()
	}

	defer func() {
		d.workerMu.Lock()
		if d.workerPollers > 0 {
			d.workerPollers--
		}
		d.workerLastSeen = time.Now()
		d.workerMu.Unlock()
	}()

	timer := time.NewTimer(25 * time.Second)
	defer timer.Stop()
	select {
	case job := <-d.workerJobCh:
		writeScrubbedJSON(w, http.StatusOK, job, d.scrubber)
	case <-timer.C:
		w.WriteHeader(http.StatusNoContent)
	case <-r.Context().Done():
	}
}

func (d *Daemon) handleWorkerJobResult(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var res workerExecResult
	if err := json.NewDecoder(io.LimitReader(r.Body, 4<<20)).Decode(&res); err != nil || res.ID == "" {
		http.Error(w, "invalid job result", http.StatusBadRequest)
		return
	}
	d.workerMu.Lock()
	d.workerLastSeen = time.Now()
	ch := d.workerPending[res.ID]
	d.workerMu.Unlock()

	if ch != nil {
		select {
		case ch <- res:
		default:
		}
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true}, d.scrubber)
}

func (d *Daemon) handleOpAsk(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		Goal string `json:"goal"`
		Wait bool   `json:"wait"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	tr, waitCh, err := d.enqueueTask(req.Goal)
	if err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	if req.Wait {
		select {
		case <-waitCh:
		case <-time.After(30 * time.Second):
		case <-r.Context().Done():
		}
	}
	tr.mu.Lock()
	snap := tr.snap
	tr.mu.Unlock()
	writeScrubbedJSON(w, http.StatusOK, snap, d.scrubber)
}

// modelInUse names the AI model for the operator and for ula-rescue-profile,
// which builds the same choice into a rescue image. KeyName is the vault entry
// with its API key, never the key.
func (d *Daemon) modelInUse() webui.ModelInUse {
	d.mu.RLock()
	cfg, keyName := normalizeBrainConfig(d.brainCfg)
	policy := d.prefs["approval_policy"]
	d.mu.RUnlock()
	return webui.ModelInUse{Provider: backendPref(cfg), URL: cfg.BaseURL, Model: cfg.Model, KeyName: keyName,
		StrictLocal: cfg.StrictLocalLLM || d.cfg.StrictLocalLLM, ApprovalPolicy: policy}
}

func (d *Daemon) handleOpStatus(w http.ResponseWriter, r *http.Request) {
	_, brName := d.getBrain()
	writeScrubbedJSON(w, http.StatusOK, map[string]any{
		"pid":              os.Getpid(),
		"backend":          brName,
		"web_addr":         d.cfg.ListenAddr,
		"run_dir":          d.cfg.RunDir,
		"worker_connected": d.hasActiveWorker(),
		"active_viewers":   d.streamer.ActiveViewers(),
		"facts":            d.Facts(),
		"prefs":            d.Prefs(),
		"prompt_history":   d.histCfg.Prompts,
		"model":            d.modelInUse(),
		"tasks":            d.Tasks(),
	}, d.scrubber)
}

func (d *Daemon) handleOpLogs(w http.ResponseWriter, r *http.Request) {
	taskID := filepath.Base(strings.TrimSpace(r.URL.Query().Get("task_id")))
	if taskID == "" || taskID == "." {
		http.Error(w, "task_id required", http.StatusBadRequest)
		return
	}
	sessPath := filepath.Join(d.cfg.LogDir, "tasks", taskID, "session.log")
	data, err := os.ReadFile(sessPath)
	if err != nil {
		http.Error(w, "task logs not found", http.StatusNotFound)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{
		"task_id": taskID,
		"log":     d.scrubber.Scrub(string(data)),
	}, d.scrubber)
}

func (d *Daemon) handleOpApprove(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		TaskID string `json:"task_id"`
		Allow  bool   `json:"allow"`
		Reason string `json:"reason"` // only with a denial
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	waitCh, err := d.approveTaskWait(req.TaskID, req.Allow, req.Reason)
	if err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	select {
	case <-waitCh:
	case <-time.After(20 * time.Second):
	case <-r.Context().Done():
	}
	d.mu.RLock()
	tr := d.tasks[req.TaskID]
	d.mu.RUnlock()
	if tr != nil {
		tr.mu.Lock()
		snap := tr.snap
		tr.mu.Unlock()
		writeScrubbedJSON(w, http.StatusOK, snap, d.scrubber)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true}, d.scrubber)
}

// handleOpExport streams a task's sanitized support bundle (.tar.gz) to the
// operator CLI, which writes it on the operator's side. ulad never writes the
// bundle to a caller-chosen path: it runs sandboxed (PrivateTmp, ProtectHome),
// and a path chosen by the caller could overwrite ulad's own state.
func (d *Daemon) handleOpExport(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed (GET /v1/export?task_id=…)", http.StatusMethodNotAllowed)
		return
	}
	taskID := filepath.Base(strings.TrimSpace(r.URL.Query().Get("task_id")))
	if taskID == "" || taskID == "." || taskID == "/" {
		http.Error(w, "task_id is required", http.StatusBadRequest)
		return
	}
	// A bundle is made for sharing, so the prompt history needs a request.
	prompts, _, herr := d.hist.Read(taskID)
	var extra []replay.ExtraFile
	if r.URL.Query().Get("prompts") == "1" {
		if herr != nil {
			d.historyError(w, taskID, herr)
			return
		}
		lines, err := history.Lines(prompts)
		if err != nil {
			http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusInternalServerError)
			return
		}
		extra = append(extra, replay.ExtraFile{Name: "prompts.jsonl", Data: lines})
	} else if !errors.Is(herr, history.ErrNone) {
		w.Header().Set(webui.PromptsLeftOutHeader, "1")
	}
	data, err := d.exportTask(taskID, extra...)
	if err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusNotFound)
		return
	}
	w.Header().Set("Content-Type", "application/gzip")
	w.Header().Set("Content-Length", strconv.Itoa(len(data)))
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(data)
}

func (d *Daemon) handleOpPref(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodGet {
		writeScrubbedJSON(w, http.StatusOK, d.Prefs(), d.scrubber)
		return
	}
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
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
	if err := d.SetPref(req.Key, req.Value); err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, d.Prefs(), d.scrubber)
}

func (d *Daemon) handleOpSecretSet(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		Name  string `json:"name"`
		Value string `json:"value"`
	}
	dec := json.NewDecoder(io.LimitReader(r.Body, 64*1024))
	if err := dec.Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	err := d.SetSecret(req.Name, req.Value)
	// Never retain req.Value beyond SetSecret.
	req.Value = ""
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{
		"ok":   true,
		"name": req.Name,
	}, d.scrubber)
}

func (d *Daemon) handleOpSecretList(w http.ResponseWriter, r *http.Request) {
	names := d.scrubber.ListNames()
	sort.Strings(names)
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"names": names, "bindings": d.SecretBindings()}, d.scrubber)
}

// handleOpSecretBind lets the operator bind a secret to an /etc target glob
// and Wi-Fi SSID. ula-etc-patch refuses secrets without a matching binding.
func (d *Daemon) handleOpSecretBind(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req dlp.Binding
	if err := json.NewDecoder(io.LimitReader(r.Body, 8*1024)).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	b, err := d.BindSecret(req)
	if errors.Is(err, webui.ErrUnknownSecret) {
		http.Error(w, strings.TrimPrefix(err.Error(), webui.ErrUnknownSecret.Error()+": "), http.StatusNotFound)
		return
	}
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "binding": b}, d.scrubber)
}

func (d *Daemon) handleOpSecretUnbind(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		Name   string `json:"name"`
		Target string `json:"target"`
	}
	if err := json.NewDecoder(io.LimitReader(r.Body, 8*1024)).Decode(&req); err != nil || req.Name == "" {
		http.Error(w, "name required", http.StatusBadRequest)
		return
	}
	n, err := d.UnbindSecret(req.Name, req.Target)
	if err != nil {
		http.Error(w, err.Error(), http.StatusInternalServerError)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"removed": n, "name": req.Name}, d.scrubber)
}

func (d *Daemon) handleOpSecretRm(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		Name string `json:"name"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.Name == "" {
		http.Error(w, "name required", http.StatusBadRequest)
		return
	}
	removed := d.RemoveSecret(req.Name)
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"removed": removed, "name": req.Name}, d.scrubber)
}

// handleOpReload is the IPC form of SIGHUP: reload the vault and rebuild
// the DLP scrubber and brain. Windows has no SIGHUP, so this is the portable
// path (plans/CROSS_PLATFORM_PLAN.md §6.2); `ula secret` tries it first.
func (d *Daemon) handleOpReload(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	n := d.ReloadVault()
	log.Printf("reload verb: reloaded vault entries=%d", n)
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"ok": true, "entries": n}, d.scrubber)
}

// handleOpFetchLog is GET /api/fetch-log for the CLI.
func (d *Daemon) handleOpFetchLog(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, d.FetchLog(), d.scrubber)
}

func (d *Daemon) handleOpRollback(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req struct {
		TaskID string `json:"task_id"`
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || strings.TrimSpace(req.TaskID) == "" {
		http.Error(w, "task_id required", http.StatusBadRequest)
		return
	}
	snap, err := d.RollbackTask(req.TaskID)
	if err != nil {
		http.Error(w, d.scrubber.Scrub(err.Error()), http.StatusBadRequest)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, snap, d.scrubber)
}

func (d *Daemon) handleOpToken(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	if d.webToken == "" {
		http.Error(w, "web operator auth is disabled", http.StatusNotFound)
		return
	}
	// Bypass scrubber strictly on SO_PEERCRED-protected operator.sock for operator token retrieval.
	b, _ := json.Marshal(map[string]string{"token": d.webToken})
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(b)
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

func parseFetchArgs(args []string) (rawURL, name string, ok bool) {
	for i := 0; i < len(args); i++ {
		switch {
		case args[i] == "--out" && i+1 < len(args):
			name = args[i+1]
			i++
		case rawURL == "" && !strings.HasPrefix(args[i], "-"):
			rawURL = args[i]
		default:
			return "", "", false
		}
	}
	return rawURL, name, rawURL != ""
}

// runFetchTool implements `ula-fetch <url> [--out <name>]`. ulad performs the
// download itself (the worker has no egress) under the [fetch] policy and
// stores the file in the worker workspace's downloads/ directory.
func (d *Daemon) runFetchTool(args []string, taskID string) (string, int) {
	if d.fetchPol == nil || !d.fetchPol.Enabled() {
		return "FETCH_DENY: downloads are disabled ([fetch] mode = off)", 3
	}
	rawURL, name, ok := parseFetchArgs(args)
	if !ok {
		return "usage: ula-fetch <http(s)-url> [--out <name>]", 2
	}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Minute)
	defer cancel()
	destDir := filepath.Join(d.cfg.StateDir, "workspace", "downloads")
	res, err := d.fetchPol.Download(ctx, rawURL, destDir, name)
	if err != nil {
		if errors.Is(err, fetch.ErrDenied) {
			return d.scrubber.Scrub(err.Error()), 3
		}
		return d.scrubber.Scrub("FETCH_ERROR: " + err.Error()), 1
	}
	log.Print(d.scrubber.Scrub(fmt.Sprintf("ula-fetch OK %s -> %s (%d bytes)", res.URL, res.Path, res.Size)))
	d.recordFetch(res.SHA256, d.scrubber.Scrub(res.URL), taskID)
	return d.scrubber.Scrub(fmt.Sprintf("FETCH_OK path=%s size=%d sha256=%s url=%s", res.Path, res.Size, res.SHA256, res.URL)), 0
}
