package webui

import (
	"encoding/json"
	"fmt"
	"html/template"
	"net"
	"net/http"
	"path/filepath"
	"strings"
	"sync"

	"ula/internal/auth"
	"ula/internal/dlp"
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
	PausedUntil     string `json:"paused_until,omitempty"`
	CanRollback     bool   `json:"can_rollback,omitempty"`
	ArtifactDir     string `json:"artifact_dir"`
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

// StateProvider exposes scrubbed daemon state and operator actions to the Web UI.
type StateProvider interface {
	Tasks() []TaskSnapshot
	Facts() map[string]string
	SecretNames() []string
	Prefs() map[string]string
	SubmitGoal(goal string) (TaskSnapshot, error)
	ApproveTask(taskID string, allow bool) error
	RollbackTask(taskID string) (TaskSnapshot, error)
	TaskDetail(taskID string) (TaskDetail, error)
	BrainStatus() BrainConfig
	ConfigureBrain(cfg BrainConfig) error
	SetSecret(name, value string) error
	RemoveSecret(name string) bool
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
}

const indexHTML = `<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <title>UserLevelAssistant (ulad) Control Plane</title>
  <style>
    :root { --bg:#0f1419; --card:#161b22; --line:#30363d; --text:#e6edf3; --muted:#8b949e; --blue:#58a6ff; --green:#238636; --red:#da3633; --purple:#8957e5; }
    * { box-sizing: border-box; }
    body { font-family: system-ui, -apple-system, sans-serif; background: var(--bg); color: var(--text); margin: 20px; }
    header { display:flex; align-items:center; justify-content:space-between; flex-wrap:wrap; gap:10px; margin-bottom:16px; border-bottom:1px solid var(--line); padding-bottom:10px; }
    h1 { color: var(--blue); margin:0; font-size:22px; }
    h2 { color: var(--blue); margin:0 0 10px 0; font-size:15px; }
    .status-strip { display:flex; gap:8px; flex-wrap:wrap; font-size:12px; }
    .pill { background:#1f6feb22; border:1px solid #388bfd66; color:#a5d6ff; padding:4px 10px; border-radius:999px; }
    .grid { display: grid; grid-template-columns: 1.2fr 1fr; gap: 18px; align-items:start; }
    @media (max-width: 1050px) { .grid { grid-template-columns: 1fr; } }
    .card { background: var(--card); border: 1px solid var(--line); border-radius: 8px; padding: 14px; margin-bottom: 16px; }
    .row { display:flex; gap:8px; flex-wrap:wrap; align-items:center; }
    input[type=text], input[type=password], select { padding: 7px 10px; border-radius: 6px; border: 1px solid var(--line); background: #0d1117; color: var(--text); font-size:13px; }
    input.grow { flex:1; min-width:200px; }
    button { background: var(--green); color: #fff; border: 0; border-radius: 6px; padding: 7px 11px; cursor: pointer; font-size:12px; font-weight:600; }
    button.sec { background: #1f6feb; }
    button.alt { background: #30363d; }
    button.purp { background: var(--purple); }
    button.deny { background: var(--red); }
    button:hover { opacity: 0.9; }
    .presets { display:flex; gap:6px; flex-wrap:wrap; margin-top:10px; }
    table { width: 100%; border-collapse: collapse; font-size: 12px; }
    th, td { text-align: left; padding: 7px 6px; border-bottom: 1px solid #21262d; vertical-align:top; }
    tr.clickable { cursor:pointer; }
    tr.clickable:hover { background:#1f6feb1a; }
    .badge { padding: 2px 7px; border-radius: 10px; font-size: 11px; background: #1f6feb; color: #fff; display:inline-block; }
    .badge.done { background:#238636; }
    .badge.awaiting_approval, .badge.paused_quota { background:#9e6a03; }
    .badge.rolled_back { background:#6e7681; }
    .badge.interrupted { background:#8957e5; }
    .badge.failed, .badge.denied { background:#da3633; }
    .tabs { display:flex; gap:6px; border-bottom:1px solid var(--line); margin-bottom:12px; padding-bottom:8px; flex-wrap:wrap; }
    .tab-btn { background:#21262d; color:var(--muted); }
    .tab-btn.active { background:#1f6feb; color:#fff; }
    .subtabs { display:flex; gap:6px; flex-wrap:wrap; margin-bottom:10px; padding:6px; background:#0d1117; border:1px solid var(--line); border-radius:6px; }
    .subtab-btn { background:#21262d; color:var(--muted); padding:5px 10px; font-size:12px; }
    .subtab-btn.active { background:var(--purple); color:#fff; }
    .provider-card { background:#0d1117; border:1px solid var(--line); border-radius:6px; padding:12px; }
    .provider-card h3 { margin:0 0 8px 0; font-size:14px; color:var(--text); display:flex; align-items:center; justify-content:space-between; flex-wrap:wrap; gap:8px; }
    .key-pill { font-size:11px; padding:2px 8px; border-radius:999px; border:1px solid var(--line); }
    .key-pill.ok { background:#23863633; border-color:#2ea043; color:#7ee787; }
    .key-pill.missing { background:#30363d55; border-color:var(--line); color:var(--muted); }
    .field-label { color:var(--muted); font-size:12px; min-width:86px; }
    .hidden { display:none !important; }
    pre { background: #0d1117; border:1px solid #21262d; padding: 10px; border-radius: 6px; overflow: auto; font-size: 12px; max-height: 280px; white-space: pre-wrap; word-break: break-word; }
    .muted { color: var(--muted); font-size:12px; }
    img.screen, canvas.screen { width:100%; border-radius:6px; border:1px solid var(--line); min-height:240px; background:#000; display:block; }
  </style>
</head>
<body>
  <header>
    <h1>UserLevelAssistant (ulad) Control Plane</h1>
    <div class="status-strip">
      <span class="pill" id="pillBackend">Backend: ...</span>
      <span class="pill" id="pillPolicy">Policy: ...</span>
      <span class="pill" id="pillViewers">Stream Viewers: 0</span>
      <span class="pill" id="authStatusPill">Auth: checking...</span>
    </div>
  </header>
  <div id="authBar" class="card hidden" style="margin-bottom:14px;padding:10px 14px">
    <div class="row">
      <span class="muted">Operator Token (<code>ula token</code>):</span>
      <input id="authTokenInput" class="grow" type="password" placeholder="Paste operator token to unlock task submit, approve, rollback, vault & brain writes">
      <button type="button" class="sec" onclick="authLogin()">Unlock</button>
      <button type="button" class="alt" onclick="authLogout()">Lock</button>
      <span id="authMsg" class="muted"></span>
    </div>
  </div>

  <div class="grid">
    <div>
      <div class="card">
        <h2>Submit Task &amp; Scenario Presets</h2>
        <form class="row" onsubmit="submitGoal(event)">
          <input id="goalInput" class="grow" type="text" placeholder="Describe task (e.g. Full Workstation Rescue, Network &amp; Socket Audit, gui click...)" required>
          <button type="submit">Run Task</button>
        </form>
        <div class="presets">
          <button type="button" class="purp" onclick="runPreset('Full Workstation Rescue: probe hardware, PCI, net, GUI widgets, and execute curved-mouse fixes on :99')">Full Workstation Rescue</button>
          <button type="button" class="sec" onclick="runPreset('gui click apply widget')">Curved Mouse GUI Click</button>
          <button type="button" class="sec" onclick="runPreset('Network &amp; Socket Audit: inspect interfaces, listening sockets, and lock firewall')">Network &amp; Socket Audit</button>
          <button type="button" class="alt" onclick="runPreset('patch wifi config using secret')">Blind Secret Wi-Fi Patch</button>
          <button type="button" class="alt" onclick="runPreset('install package pipewire')">Tier C Package Approval</button>
          <button type="button" class="alt" onclick="runPreset('lookup Arch wiki doc PipeWire')">ArchWiki PipeWire Lookup</button>
        </div>
      </div>

      <div class="card">
        <h2>Tasks &amp; Approval Queue <span class="muted">(click row to inspect steps, logs &amp; reproduce.sh)</span></h2>
        <div id="tasksBox">Loading...</div>
      </div>

      <div class="card">
        <div class="tabs">
          <button type="button" class="tab-btn active" onclick="showTab('inspector', this)">Step &amp; Replay Inspector</button>
          <button type="button" class="tab-btn" onclick="showTab('brain', this)">LLM Brain</button>
          <button type="button" class="tab-btn" onclick="showTab('vault', this)">DLP Vault &amp; Prefs</button>
          <button type="button" class="tab-btn" onclick="showTab('facts', this)">HW Facts</button>
        </div>

        <div id="tab-inspector">
          <div id="inspectorHeader" class="muted">Select a task above to view audit steps, scrubbed logs, and generated reproduce.sh.</div>
          <div id="inspectorBody"></div>
        </div>

        <div id="tab-brain" class="hidden">
          <div id="brainActiveBar" class="muted" style="margin-bottom:8px">Active brain: loading...</div>
          <div class="subtabs">
            <button type="button" class="subtab-btn" id="subbtn-gemini" onclick="showBrainSub('gemini', this)">Gemini</button>
            <button type="button" class="subtab-btn" id="subbtn-openai" onclick="showBrainSub('openai', this)">OpenAI</button>
            <button type="button" class="subtab-btn" id="subbtn-openrouter" onclick="showBrainSub('openrouter', this)">OpenRouter</button>
            <button type="button" class="subtab-btn" id="subbtn-local_lan" onclick="showBrainSub('local_lan', this)">Local LAN (Ollama / llama.cpp)</button>
            <button type="button" class="subtab-btn" id="subbtn-cli_bridge" onclick="showBrainSub('cli_bridge', this)">CLI Bridge</button>
            <button type="button" class="subtab-btn" id="subbtn-demo" onclick="showBrainSub('demo', this)">Demo (Offline)</button>
          </div>

          <div id="sub-gemini" class="provider-card hidden">
            <h3><span>Google Gemini (OpenAI-Compatible API)</span><span id="gemKeyStatus" class="key-pill missing">No vault key</span></h3>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Model:</span>
              <select id="gemPreset" onchange="syncPresetModel('gemini')">
                <option value="gemini-2.5-flash">gemini-2.5-flash</option>
                <option value="gemini-2.5-flash-lite">gemini-2.5-flash-lite</option>
                <option value="gemini-2.5-pro">gemini-2.5-pro</option>
                <option value="gemini-2.0-flash">gemini-2.0-flash</option>
                <option value="gemini-2.0-flash-lite">gemini-2.0-flash-lite</option>
                <option value="gemma-3-27b-it">gemma-3-27b-it</option>
                <option value="custom">Custom model ID...</option>
              </select>
              <input id="gemModel" class="grow" type="text" value="gemini-2.5-flash" placeholder="Gemini model ID">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Endpoint:</span>
              <input id="gemURL" class="grow" type="text" value="https://generativelanguage.googleapis.com/v1beta/openai" placeholder="https://generativelanguage.googleapis.com/v1beta/openai">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">API Key:</span>
              <input id="gemKey" class="grow" type="password" placeholder="Gemini API Key (AIza..., write-only -> vault: gemini_api_key)">
              <button type="button" class="sec" onclick="saveBrainProvider('gemini')">Activate Gemini</button>
            </div>
            <div class="muted">HTTP 429 auto-rotates across Gemini model buckets (<code>flash</code>, <code>flash-lite</code>, <code>pro</code>, <code>gemma-3-27b-it</code>) and any other Vault provider keys. For flat-rate Google AI Pro OAuth without an API key, use <b>CLI Bridge</b>.</div>
          </div>

          <div id="sub-openai" class="provider-card hidden">
            <h3><span>OpenAI API</span><span id="oaiKeyStatus" class="key-pill missing">No vault key</span></h3>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Model:</span>
              <select id="oaiPreset" onchange="syncPresetModel('openai')">
                <option value="gpt-4o-mini">gpt-4o-mini</option>
                <option value="gpt-4o">gpt-4o</option>
                <option value="o3-mini">o3-mini</option>
                <option value="custom">Custom model ID...</option>
              </select>
              <input id="oaiModel" class="grow" type="text" value="gpt-4o-mini" placeholder="OpenAI model ID">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Endpoint:</span>
              <input id="oaiURL" class="grow" type="text" value="https://api.openai.com/v1" placeholder="https://api.openai.com/v1">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">API Key:</span>
              <input id="oaiKey" class="grow" type="password" placeholder="OpenAI API Key (sk-..., write-only -> vault: openai_api_key)">
              <button type="button" class="sec" onclick="saveBrainProvider('openai')">Activate OpenAI</button>
            </div>
          </div>

          <div id="sub-openrouter" class="provider-card hidden">
            <h3><span>OpenRouter API</span><span id="orKeyStatus" class="key-pill missing">No vault key</span></h3>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Model:</span>
              <select id="orPreset" onchange="syncPresetModel('openrouter')">
                <option value="anthropic/claude-3.7-sonnet">anthropic/claude-3.7-sonnet</option>
                <option value="google/gemini-2.5-flash">google/gemini-2.5-flash</option>
                <option value="deepseek/deepseek-chat-v3-0324">deepseek/deepseek-chat-v3-0324</option>
                <option value="qwen/qwen-2.5-coder-32b-instruct">qwen/qwen-2.5-coder-32b-instruct</option>
                <option value="custom">Custom model ID...</option>
              </select>
              <input id="orModel" class="grow" type="text" value="anthropic/claude-3.7-sonnet" placeholder="OpenRouter model slug">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Endpoint:</span>
              <input id="orURL" class="grow" type="text" value="https://openrouter.ai/api/v1" placeholder="https://openrouter.ai/api/v1">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">API Key:</span>
              <input id="orKey" class="grow" type="password" placeholder="OpenRouter API Key (sk-or-..., write-only -> vault: openrouter_api_key)">
              <button type="button" class="sec" onclick="saveBrainProvider('openrouter')">Activate OpenRouter</button>
            </div>
          </div>

          <div id="sub-local_lan" class="provider-card hidden">
            <h3><span>Local LAN (Ollama / llama.cpp)</span><span class="key-pill ok">strict_local_llm enforced</span></h3>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Runtime:</span>
              <select id="lanPreset" onchange="syncLanPreset()">
                <option value="http://127.0.0.1:11434/v1">Ollama (127.0.0.1:11434/v1)</option>
                <option value="http://127.0.0.1:8080/v1">llama.cpp (127.0.0.1:8080/v1)</option>
                <option value="custom">Custom RFC1918 / Tailscale LAN URL...</option>
              </select>
              <input id="lanURL" class="grow" type="text" value="http://127.0.0.1:11434/v1" placeholder="http://127.0.0.1:11434/v1">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Model:</span>
              <input id="lanModel" class="grow" type="text" value="qwen2.5-coder:7b" placeholder="e.g. qwen2.5-coder:7b or llama3.2:3b">
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Token (opt):</span>
              <input id="lanKey" class="grow" type="password" placeholder="Optional bearer token (leave empty for local Ollama)">
              <button type="button" class="sec" onclick="saveBrainProvider('local_lan')">Activate Local LAN</button>
            </div>
          </div>

          <div id="sub-cli_bridge" class="provider-card hidden">
            <h3><span>Subscription / Local CLI Bridge</span><span class="key-pill ok">subscription OAuth / local</span></h3>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Preset:</span>
              <select id="cliPreset" onchange="syncCLIPreset()">
                <option value="agy">Google AI Pro — Antigravity CLI OAuth (agy --sandbox -p)</option>
                <option value="agy_pro">Google AI Pro — Antigravity CLI (gemini-2.5-pro)</option>
                <option value="claude">Claude Pro / Max (claude CLI OAuth)</option>
                <option value="codex">ChatGPT Plus / Pro (codex CLI OAuth)</option>
                <option value="ollama">Local Ollama CLI (ollama run)</option>
                <option value="gemini_legacy">Legacy Gemini CLI (Work/Workspace only)</option>
                <option value="custom">Custom CLI binary &amp; args...</option>
              </select>
            </div>
            <div class="row" style="margin-bottom:8px">
              <span class="field-label">Binary:</span>
              <input id="cliBin" type="text" value="agy" placeholder="e.g. agy, claude, codex, ollama" style="width:180px">
              <input id="cliArgs" class="grow" type="text" value='--sandbox -p ""' placeholder='CLI args e.g. --sandbox -p ""'>
              <button type="button" class="sec" onclick="saveBrainProvider('cli_bridge')">Activate CLI Bridge</button>
            </div>
            <div class="muted">Use flat-rate consumer subscriptions without API keys: run <code>agy</code> once in a terminal to complete Google OAuth login (<code>~/.gemini/antigravity-cli</code>, replacing retired individual <code>@google/gemini-cli</code> logins), or authenticate <code>claude</code> / <code>codex</code>. <code>GEMINI_API_KEY</code> is stripped automatically and Vault API keys serve as 429 fallback.</div>
          </div>

          <div id="sub-demo" class="provider-card hidden">
            <h3><span>Demo Brain (Offline Scripted)</span><span class="key-pill ok">no API key needed</span></h3>
            <div class="muted" style="margin-bottom:10px">Deterministic offline planner supporting Full Workstation Rescue, Curved Mouse GUI Click on :99, Network &amp; Socket Audit, Blind Secret Wi-Fi Patch, Tier C Package Approval, and ArchWiki Lookup.</div>
            <button type="button" class="purp" onclick="saveBrainProvider('demo')">Activate Demo Brain</button>
          </div>

          <div id="brainMsg" class="muted" style="margin-top:8px"></div>
        </div>

        <div id="tab-vault" class="hidden">
          <div class="muted" style="margin-bottom:8px">Vault stores secrets at 0600; values are NEVER echoed to prompts, logs, CLI, or UI. Use <code>{{"{{"}}ULA_SECRET:name{{"}}"}}</code> in templates.</div>
          <div class="row" style="margin-bottom:8px">
            <input id="secName" type="text" placeholder="Secret name e.g. wifi_psk" style="width:180px">
            <input id="secVal" class="grow" type="password" placeholder="Secret value">
            <button type="button" onclick="addSecret()">Store Secret</button>
          </div>
          <div id="secretList" style="margin-bottom:12px"></div>
          <div class="row">
            <label class="muted">Tier C Approval Policy:</label>
            <select id="prefPolicy">
              <option value="tier_c_pkg">tier_c_pkg (pause on package installs)</option>
              <option value="tier_c_all">tier_c_all (pause on all mutating Tier C helpers)</option>
              <option value="auto">auto (execute permitted Tier C automatically)</option>
            </select>
            <button type="button" class="alt" onclick="savePref()">Save Policy</button>
          </div>
        </div>

        <div id="tab-facts" class="hidden">
          <pre id="metaBox">Loading...</pre>
        </div>
      </div>
    </div>

    <div>
      <div class="card">
        <div class="row" style="justify-content:space-between;margin-bottom:8px">
          <div class="row">
            <h2 style="margin:0">Virtual Display (:99) Live View</h2>
            <span id="streamModePill" class="pill">Connecting :99...</span>
          </div>
          <button type="button" class="alt" onclick="reconnectStream()">Reconnect Stream</button>
        </div>
        <div class="muted" style="margin-bottom:8px">
          MJPEG live view (<code>/stream.mjpeg</code>) | VLC: <code id="vlcURL">http://127.0.0.1:8420/stream.ts?token=&lt;ula token&gt;</code> | VNC: <code>127.0.0.1:5900</code>
        </div>
        <img id="liveImg" class="screen" src="/stream.mjpeg" alt="Virtual display :99 offline or reconnecting" onload="onStreamLive()" onerror="onStreamFallback()">
        <canvas id="simCanvas" width="1280" height="720" class="screen hidden"></canvas>
        <h2 style="margin-top:12px">Direct :99 GUI &amp; Perception Controls</h2>
        <div class="row" style="margin-bottom:8px">
          <button type="button" onclick="runGUI('ula-gui',['--trace-kinematics','click','#1'])">Click #1 Apply</button>
          <button type="button" class="sec" onclick="runGUI('ula-gui',['--trace-kinematics','click','#3'])">Click #3 Diagnostics</button>
          <button type="button" class="purp" onclick="runGUI('ula-gui',['--trace-kinematics','click','#4'])">Click #4 Audio</button>
          <button type="button" class="deny" onclick="runGUI('ula-gui',['--trace-kinematics','click','#5'])">Click #5 Firewall</button>
        </div>
        <div class="row" style="margin-bottom:8px">
          <button type="button" class="alt" onclick="runGUI('ula-see',['--tree'])">See X11 Tree</button>
          <button type="button" class="alt" onclick="runGUI('ula-see',['--widgets'])">See Widgets</button>
          <button type="button" class="alt" onclick="runGUI('ula-see',['--pane'])">See tmux Pane</button>
          <button type="button" class="alt" onclick="runGUI('ula-see',['--diff'])">See Panel Diff</button>
        </div>
        <pre id="guiOut">Click any :99 control above to move/click the live cursor or inspect :99 windows...</pre>
      </div>
    </div>
  </div>

  <script>
    let selectedTaskID = null;

    function esc(s) {
      return String(s || '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
    }

    document.getElementById('vlcURL').textContent = window.location.origin + '/stream.ts?token=<ula token>';

    function showTab(name, btn) {
      for (const id of ['inspector', 'brain', 'vault', 'facts']) {
        document.getElementById('tab-' + id).classList.toggle('hidden', id !== name);
      }
      for (const b of document.querySelectorAll('.tab-btn')) b.classList.remove('active');
      if (btn) btn.classList.add('active');
    }

    let streamLive = false;
    let simState = {
      taskID: 'idle',
      goal: 'Waiting for task or :99 GUI control...',
      backend: 'demo',
      step: 0,
      lastAction: 'Ready',
      lines: ['=== UserLevelAssistant (:99) Telemetry Canvas ===', 'Click any :99 button below or run: ula ask --wait "full workstation rescue tour"'],
      trace: [],
      traceIdx: 0,
      activeWidget: 0,
      cursorX: 100,
      cursorY: 100,
      clickFlash: 0
    };
    let traceAnimTimer = null;

    function onStreamLive() {
      streamLive = true;
      document.getElementById('liveImg').classList.remove('hidden');
      document.getElementById('simCanvas').classList.add('hidden');
      const pill = document.getElementById('streamModePill');
      if (pill) pill.textContent = 'Live X11 :99 (FFmpeg MJPEG)';
    }

    function onStreamFallback() {
      streamLive = false;
      document.getElementById('liveImg').classList.add('hidden');
      document.getElementById('simCanvas').classList.remove('hidden');
      const pill = document.getElementById('streamModePill');
      if (pill) pill.textContent = 'Headless :99 Telemetry Canvas (no Xvfb)';
      renderSimCanvas();
    }

    function reconnectStream() {
      const pill = document.getElementById('streamModePill');
      if (pill) pill.textContent = 'Reconnecting :99...';
      const img = document.getElementById('liveImg');
      img.classList.remove('hidden');
      document.getElementById('simCanvas').classList.add('hidden');
      img.src = '/stream.mjpeg?t=' + Date.now();
    }

    function renderSimCanvas() {
      const canvas = document.getElementById('simCanvas');
      if (!canvas || streamLive) return;
      const ctx = canvas.getContext('2d');
      if (!ctx) return;

      // Desktop background
      ctx.fillStyle = '#0d1117';
      ctx.fillRect(0, 0, 1280, 720);

      // Left tile: tmux :99 terminal
      ctx.fillStyle = '#0b0f14';
      ctx.fillRect(10, 10, 624, 672);
      ctx.strokeStyle = '#30363d';
      ctx.lineWidth = 2;
      ctx.strokeRect(10, 10, 624, 672);

      ctx.fillStyle = '#161b22';
      ctx.fillRect(10, 10, 624, 34);
      ctx.fillStyle = '#58a6ff';
      ctx.font = 'bold 16px ui-monospace, monospace';
      ctx.fillText('ula-tmux :99 — ' + simState.taskID, 24, 32);

      ctx.fillStyle = '#8b949e';
      ctx.font = '14px ui-monospace, monospace';
      ctx.fillText('Goal: ' + simState.goal.slice(0, 62), 24, 68);

      ctx.strokeStyle = '#21262d';
      ctx.beginPath();
      ctx.moveTo(24, 82);
      ctx.lineTo(618, 82);
      ctx.stroke();

      ctx.font = '14px ui-monospace, monospace';
      const maxLines = 22;
      const vis = simState.lines.slice(-maxLines);
      for (let i = 0; i < vis.length; i++) {
        const line = String(vis[i] || '');
        ctx.fillStyle = line.includes('SECURITY_DENY') ? '#f85149'
          : (line.includes('PATCH_OK') || line.includes('GUI_OK') || line.includes('task_done') ? '#3fb950' : '#c9d1d9');
        ctx.fillText(line.slice(0, 68), 24, 110 + i * 25);
      }

      // Right tile: ULA Workstation Control Panel (matching ula-gui.c coordinates)
      ctx.fillStyle = '#161b22';
      ctx.fillRect(646, 10, 624, 672);
      ctx.strokeStyle = '#58a6ff';
      ctx.lineWidth = 2;
      ctx.strokeRect(646, 10, 624, 672);

      ctx.fillStyle = '#1f2630';
      ctx.fillRect(646, 10, 624, 34);
      ctx.fillStyle = '#e6edf3';
      ctx.font = 'bold 16px system-ui, sans-serif';
      ctx.fillText('ULA Workstation Control Panel (:99)', 664, 32);

      ctx.fillStyle = '#8b949e';
      ctx.font = '14px system-ui, sans-serif';
      ctx.fillText('AT-SPI2 / Human-Kinematics Target Surface (1280x720)', 680, 100);
      ctx.fillText('Note: Live X11 video activates automatically when Xvfb :99 or --docker runs.', 680, 126);

      const widgets = [
        { id: 2, x: 680, y: 200, w: 220, h: 30, label: '[MASKED_SECRET_FIELD]', secret: true },
        { id: 1, x: 680, y: 260, w: 150, h: 34, label: '#1 Apply', color: '#238636' },
        { id: 3, x: 850, y: 260, w: 170, h: 34, label: '#3 Run Diagnostics', color: '#1f6feb' },
        { id: 4, x: 680, y: 310, w: 190, h: 34, label: '#4 Restart PipeWire', color: '#8957e5' },
        { id: 5, x: 885, y: 310, w: 190, h: 34, label: '#5 Lock Firewall', color: '#da3633' }
      ];
      for (const wg of widgets) {
        const active = simState.activeWidget === wg.id;
        ctx.fillStyle = wg.secret ? '#0b0f14' : (active ? wg.color : '#21262d');
        ctx.fillRect(wg.x, wg.y, wg.w, wg.h);
        ctx.strokeStyle = wg.secret ? '#d29922' : (active ? '#e6edf3' : (wg.color || '#30363d'));
        ctx.lineWidth = active ? 3 : 1.5;
        ctx.strokeRect(wg.x, wg.y, wg.w, wg.h);
        ctx.fillStyle = wg.secret ? '#d29922' : '#e6edf3';
        ctx.font = wg.secret ? '13px ui-monospace, monospace' : 'bold 13px system-ui, sans-serif';
        ctx.fillText(wg.label, wg.x + 12, wg.y + 21);
      }

      // Curved pointer trace overlay
      const upto = Math.min(simState.traceIdx, simState.trace.length);
      if (upto > 1) {
        ctx.strokeStyle = '#3fb950';
        ctx.lineWidth = 3;
        ctx.beginPath();
        ctx.moveTo(simState.trace[0].x, simState.trace[0].y);
        for (let i = 1; i < upto; i++) {
          ctx.lineTo(simState.trace[i].x, simState.trace[i].y);
        }
        ctx.stroke();
      }

      // Click pulse ring
      if (simState.clickFlash > 0) {
        ctx.strokeStyle = '#58a6ff';
        ctx.lineWidth = 3;
        ctx.beginPath();
        ctx.arc(simState.cursorX, simState.cursorY, 10 + (6 - simState.clickFlash) * 4, 0, Math.PI * 2);
        ctx.stroke();
      }

      // High-contrast pointer cursor
      ctx.fillStyle = '#e6edf3';
      ctx.strokeStyle = '#0d1117';
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(simState.cursorX, simState.cursorY);
      ctx.lineTo(simState.cursorX, simState.cursorY + 20);
      ctx.lineTo(simState.cursorX + 6, simState.cursorY + 15);
      ctx.lineTo(simState.cursorX + 14, simState.cursorY + 14);
      ctx.closePath();
      ctx.fill();
      ctx.stroke();

      // Bottom i3bar HUD
      ctx.fillStyle = '#161b22';
      ctx.fillRect(0, 688, 1280, 32);
      ctx.strokeStyle = '#30363d';
      ctx.beginPath();
      ctx.moveTo(0, 688);
      ctx.lineTo(1280, 688);
      ctx.stroke();
      ctx.fillStyle = '#9fb0c2';
      ctx.font = '13px ui-monospace, monospace';
      ctx.fillText(
        'i3bar | Task: ' + simState.taskID + ' | Step: ' + simState.step +
        ' | Brain: ' + simState.backend + ' | Last: ' + simState.lastAction + ' | :99 Telemetry',
        16, 709
      );
    }

    function animateTraceFromOutput(text, widgetHint) {
      if (!text) return;
      const pts = [];
      const re = /TRACE_PT\s+idx=\d+\s+x=(\d+)\s+y=(\d+)/g;
      let m;
      while ((m = re.exec(text)) !== null) {
        pts.push({ x: parseInt(m[1], 10), y: parseInt(m[2], 10) });
      }
      if (pts.length === 0) {
        const cleanLines = String(text).split('\n').filter(Boolean);
        if (cleanLines.length > 0) {
          simState.lines = simState.lines.concat(cleanLines.slice(-8)).slice(-24);
          renderSimCanvas();
        }
        return;
      }
      if (traceAnimTimer) {
        clearInterval(traceAnimTimer);
        traceAnimTimer = null;
      }
      simState.trace = pts;
      simState.traceIdx = 1;
      simState.activeWidget = widgetHint || 0;
      simState.cursorX = pts[0].x;
      simState.cursorY = pts[0].y;
      simState.clickFlash = 0;
      renderSimCanvas();

      traceAnimTimer = setInterval(() => {
        if (simState.traceIdx < simState.trace.length) {
          const pt = simState.trace[simState.traceIdx];
          simState.cursorX = pt.x;
          simState.cursorY = pt.y;
          simState.traceIdx++;
          renderSimCanvas();
        } else {
          clearInterval(traceAnimTimer);
          traceAnimTimer = null;
          simState.clickFlash = 5;
          renderSimCanvas();
          const flashTmr = setInterval(() => {
            simState.clickFlash--;
            renderSimCanvas();
            if (simState.clickFlash <= 0) clearInterval(flashTmr);
          }, 90);
        }
      }, 22);
    }

    async function refresh() {
      try {
        const r = await fetch('/api/tasks');
        if (handleAuthFail(r)) return;
        const d = await r.json();
        const tasks = d.tasks || [];
        const activeBrain = (d.brain && d.brain.provider) ? (d.brain.provider + (d.brain.model ? ' (' + d.brain.model + ')' : '')) : ((d.brain && d.brain.backend) || 'demo');
        document.getElementById('pillBackend').textContent = 'Backend: ' + activeBrain;
        document.getElementById('pillPolicy').textContent = 'Policy: ' + ((d.prefs && d.prefs.approval_policy) || 'tier_c_all');
        document.getElementById('pillViewers').textContent = 'Stream Viewers: ' + (d.active_viewers || 0);

        if (!selectedTaskID && tasks.length > 0) {
          selectedTaskID = tasks[tasks.length - 1].id;
        }

        let html = '<table><tr><th>ID</th><th>State</th><th>Step</th><th>Goal / Summary</th><th>Actions</th></tr>';
        for (const t of tasks.slice().reverse()) {
          let act = '<a href="/api/export?task_id=' + encodeURIComponent(t.id) + '" onclick="event.stopPropagation()" style="color:#58a6ff;text-decoration:none;margin-right:6px">.tar.gz</a>';
          if (t.pending_approval) {
            act += '<button onclick="event.stopPropagation();approve(\'' + esc(t.id) + '\',true)">Approve</button> ' +
                   '<button class="deny" onclick="event.stopPropagation();approve(\'' + esc(t.id) + '\',false)">Deny</button>';
          }
          if (t.can_rollback) {
            act += ' <button class="alt" onclick="event.stopPropagation();rollbackTask(\'' + esc(t.id) + '\')">Rollback</button>';
          }
          const extra = t.paused_until ? ('<div class="muted">Quota resume: ' + esc(t.paused_until) + '</div>') : '';
          html += '<tr class="clickable" onclick="selectTask(\'' + esc(t.id) + '\')">' +
                  '<td><code>' + esc(t.id) + '</code></td>' +
                  '<td><span class="badge ' + esc(t.state) + '">' + esc(t.state) + '</span></td>' +
                  '<td>' + esc(t.step) + '</td>' +
                  '<td><div>' + esc(t.goal) + '</div><div class="muted">' + esc(t.summary || '') + '</div>' + extra + '</td>' +
                  '<td>' + act + '</td></tr>';
        }
        html += '</table>';
        document.getElementById('tasksBox').innerHTML = html;
        document.getElementById('metaBox').textContent = JSON.stringify({facts: d.facts, prefs: d.prefs, brain: d.brain}, null, 2);

        const names = d.secret_names || [];
        document.getElementById('secretList').innerHTML = names.length
          ? names.map(n => '<span class="pill" style="margin-right:6px">' + esc(n) + ' <a href="#" onclick="rmSecret(\'' + esc(n) + '\');return false;" style="color:#ff7b72">x</a></span>').join('')
          : '<span class="muted">No vault secrets stored yet.</span>';

        if (d.prefs && d.prefs.approval_policy) {
          document.getElementById('prefPolicy').value = d.prefs.approval_policy;
        }
        if (selectedTaskID) {
          loadTaskDetail(selectedTaskID);
        }
      } catch (e) { /* ignore transient poll error */ }
    }

    function showBrainSub(provider, btn) {
      for (const p of ['gemini', 'openai', 'openrouter', 'local_lan', 'cli_bridge', 'demo']) {
        const card = document.getElementById('sub-' + p);
        if (card) card.classList.toggle('hidden', p !== provider);
        const sb = document.getElementById('subbtn-' + p);
        if (sb) sb.classList.toggle('active', p === provider);
      }
      if (btn) btn.classList.add('active');
    }

    function syncPresetModel(provider) {
      const map = {
        gemini: ['gemPreset', 'gemModel'],
        openai: ['oaiPreset', 'oaiModel'],
        openrouter: ['orPreset', 'orModel']
      };
      const pair = map[provider];
      if (!pair) return;
      const sel = document.getElementById(pair[0]);
      const inp = document.getElementById(pair[1]);
      if (sel.value !== 'custom') {
        inp.value = sel.value;
      } else {
        inp.focus();
      }
    }

    function syncLanPreset() {
      const sel = document.getElementById('lanPreset');
      const inp = document.getElementById('lanURL');
      if (sel.value !== 'custom') {
        inp.value = sel.value;
      } else {
        inp.focus();
      }
    }

    function syncCLIPreset() {
      const presets = {
        agy: ['agy', '--sandbox -p ""'],
        agy_pro: ['agy', '--sandbox --model gemini-2.5-pro -p ""'],
        claude: ['claude', '-p --tools "" --output-format json'],
        codex: ['codex', 'exec -'],
        ollama: ['ollama', 'run qwen2.5-coder:7b'],
        gemini_legacy: ['gemini', '-p ""']
      };
      const val = document.getElementById('cliPreset').value;
      if (presets[val]) {
        document.getElementById('cliBin').value = presets[val][0];
        document.getElementById('cliArgs').value = presets[val][1];
      } else {
        document.getElementById('cliBin').focus();
      }
    }

    function parseCLIArgs(raw) {
      const out = [];
      const re = /"([^"]*)"|'([^']*)'|(\S+)/g;
      let m;
      while ((m = re.exec(raw)) !== null) {
        out.push(m[1] !== undefined ? m[1] : (m[2] !== undefined ? m[2] : m[3]));
      }
      return out;
    }

    function applyKeyPill(id, ok, secretName) {
      const el = document.getElementById(id);
      if (!el) return;
      el.className = 'key-pill ' + (ok ? 'ok' : 'missing');
      el.textContent = ok ? ('Vault key configured (' + secretName + ')') : ('No vault key (' + secretName + ')');
    }

    function selectModelOption(selId, inpId, modelVal) {
      if (!modelVal) return;
      const sel = document.getElementById(selId);
      const inp = document.getElementById(inpId);
      inp.value = modelVal;
      let matched = false;
      for (const opt of sel.options) {
        if (opt.value === modelVal) {
          sel.value = modelVal;
          matched = true;
          break;
        }
      }
      if (!matched) sel.value = 'custom';
    }

    async function loadBrainForm() {
      const r = await fetch('/api/brain');
      const b = await r.json();
      const active = b.provider || b.backend || 'demo';
      const pkeys = b.provider_keys || {};

      applyKeyPill('gemKeyStatus', !!pkeys.gemini, 'gemini_api_key');
      applyKeyPill('oaiKeyStatus', !!pkeys.openai, 'openai_api_key');
      applyKeyPill('orKeyStatus', !!pkeys.openrouter, 'openrouter_api_key');

      if (active === 'gemini') {
        if (b.base_url) document.getElementById('gemURL').value = b.base_url;
        selectModelOption('gemPreset', 'gemModel', b.model);
      } else if (active === 'openai') {
        if (b.base_url) document.getElementById('oaiURL').value = b.base_url;
        selectModelOption('oaiPreset', 'oaiModel', b.model);
      } else if (active === 'openrouter') {
        if (b.base_url) document.getElementById('orURL').value = b.base_url;
        selectModelOption('orPreset', 'orModel', b.model);
      } else if (active === 'local_lan') {
        if (b.base_url) document.getElementById('lanURL').value = b.base_url;
        if (b.model) document.getElementById('lanModel').value = b.model;
      } else if (active === 'cli_bridge') {
        document.getElementById('cliBin').value = b.cli_binary || '';
        document.getElementById('cliArgs').value = (b.cli_args || []).map(a => a === '' ? '""' : a).join(' ');
      }

      document.getElementById('brainActiveBar').textContent =
        'Active brain: ' + active +
        (b.model ? (' | model=' + b.model) : '') +
        (b.base_url ? (' | endpoint=' + b.base_url) : '') +
        (b.strict_local_llm ? ' | strict_local_llm=true' : '');

      const showTarget = ['gemini', 'openai', 'openrouter', 'local_lan', 'cli_bridge', 'demo'].includes(active) ? active : 'gemini';
      showBrainSub(showTarget, document.getElementById('subbtn-' + showTarget));
    }

    async function saveBrainProvider(provider) {
      let body = { backend: 'demo', provider: provider, strict_local_llm: false };
      if (provider === 'gemini') {
        body = {
          backend: 'http_api',
          provider: 'gemini',
          base_url: document.getElementById('gemURL').value.trim(),
          model: document.getElementById('gemModel').value.trim(),
          api_key: document.getElementById('gemKey').value,
          strict_local_llm: false
        };
      } else if (provider === 'openai') {
        body = {
          backend: 'http_api',
          provider: 'openai',
          base_url: document.getElementById('oaiURL').value.trim(),
          model: document.getElementById('oaiModel').value.trim(),
          api_key: document.getElementById('oaiKey').value,
          strict_local_llm: false
        };
      } else if (provider === 'openrouter') {
        body = {
          backend: 'http_api',
          provider: 'openrouter',
          base_url: document.getElementById('orURL').value.trim(),
          model: document.getElementById('orModel').value.trim(),
          api_key: document.getElementById('orKey').value,
          strict_local_llm: false
        };
      } else if (provider === 'local_lan') {
        body = {
          backend: 'local_lan',
          provider: 'local_lan',
          base_url: document.getElementById('lanURL').value.trim(),
          model: document.getElementById('lanModel').value.trim(),
          api_key: document.getElementById('lanKey').value,
          strict_local_llm: true
        };
      } else if (provider === 'cli_bridge') {
        const argsRaw = document.getElementById('cliArgs').value.trim();
        body = {
          backend: 'cli_bridge',
          provider: 'cli_bridge',
          cli_binary: document.getElementById('cliBin').value.trim(),
          cli_args: argsRaw ? parseCLIArgs(argsRaw) : [],
          strict_local_llm: true
        };
      }

      const r = await fetch('/api/brain', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify(body)});
      if (handleAuthFail(r)) return;
      const txt = await r.text();
      for (const kid of ['gemKey', 'oaiKey', 'orKey', 'lanKey']) {
        const el = document.getElementById(kid);
        if (el) el.value = '';
      }
      document.getElementById('brainMsg').textContent = r.ok ? ('Activated ' + provider + ' brain cleanly (API keys scrubbed & vaulted).') : ('Error: ' + txt);
      if (r.ok) await loadBrainForm();
      refresh();
    }

    async function selectTask(id) {
      selectedTaskID = id;
      await loadTaskDetail(id);
    }

    async function loadTaskDetail(id) {
      const r = await fetch('/api/task?id=' + encodeURIComponent(id));
      if (handleAuthFail(r) || !r.ok) return;
      const td = await r.json();
      document.getElementById('inspectorHeader').textContent = td.task.id + ' (' + td.task.state + ' / backend=' + td.task.backend + ')';
      let stepsHTML = '<table><tr><th>Step</th><th>Event</th><th>Tool / Args</th><th>rc</th><th>Summary</th></tr>';
      for (const s of (td.steps || [])) {
        const cmd = [s.tool || '', ...(s.args || [])].join(' ').trim();
        stepsHTML += '<tr><td>' + esc(s.step) + '</td><td>' + esc(s.event) + '</td><td><code>' + esc(cmd) + '</code></td><td>' + esc(s.exit_code) + '</td><td>' + esc(s.summary) + '</td></tr>';
      }
      stepsHTML += '</table>';
      if (td.panel_events) stepsHTML += '<h3>:99 Panel Events</h3><pre>' + esc(td.panel_events) + '</pre>';
      if (td.session_log) stepsHTML += '<h3>Session Log (Scrubbed)</h3><pre>' + esc(td.session_log) + '</pre>';
      if (td.reproduce_sh) stepsHTML += '<h3>Generated reproduce.sh</h3><pre>' + esc(td.reproduce_sh) + '</pre>';
      document.getElementById('inspectorBody').innerHTML = stepsHTML;

      simState.taskID = td.task.id || 'idle';
      simState.goal = td.task.goal || '';
      simState.backend = td.task.backend || 'demo';
      simState.step = td.task.step || 0;
      const stepLines = (td.steps || []).map(s => '[' + (s.step || 0) + '] ' + (s.tool || s.event || '') + ' -> rc=' + (s.exit_code ?? 0));
      if (stepLines.length > 0) {
        simState.lines = stepLines.slice(-20);
        const last = td.steps[td.steps.length - 1];
        simState.lastAction = [last.tool || last.event || '', ...(last.args || [])].join(' ').trim() || 'done';
      }
      renderSimCanvas();
    }

    function handleAuthFail(r) {
      if (r.status === 401) {
        document.getElementById('authBar').classList.remove('hidden');
        document.getElementById('authMsg').textContent = 'Operator token required (run: ula token)';
        document.getElementById('authTokenInput').focus();
        return true;
      }
      return false;
    }

    async function refreshAuth() {
      try {
        const r = await fetch('/api/auth/status');
        if (!r.ok) return;
        const st = await r.json();
        const pill = document.getElementById('authStatusPill');
        const bar = document.getElementById('authBar');
        if (!st.auth_required) {
          pill.textContent = 'Auth: Open (disabled)';
          bar.classList.add('hidden');
        } else if (st.authenticated) {
          pill.textContent = 'Auth: Unlocked';
          bar.classList.remove('hidden');
        } else {
          pill.textContent = 'Auth: Locked';
          bar.classList.remove('hidden');
        }
      } catch (e) {}
    }

    async function authLogin() {
      const token = document.getElementById('authTokenInput').value.trim();
      if (!token) return;
      const r = await fetch('/api/auth/login', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({token})});
      document.getElementById('authTokenInput').value = '';
      document.getElementById('authMsg').textContent = r.ok ? 'Operator session unlocked.' : 'Invalid operator token.';
      await refreshAuth();
      if (r.ok) reconnectStream();
      refresh();
    }

    async function authLogout() {
      await fetch('/api/auth/logout', {method:'POST'});
      document.getElementById('authMsg').textContent = 'Session locked.';
      await refreshAuth();
    }

    async function submitGoal(ev) {
      ev.preventDefault();
      const g = document.getElementById('goalInput').value;
      const r = await fetch('/api/ask', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({goal:g})});
      if (handleAuthFail(r)) return;
      if (r.ok) { const t = await r.json(); selectedTaskID = t.id; }
      document.getElementById('goalInput').value = '';
      setTimeout(refresh, 250);
    }

    async function runPreset(goal) {
      const r = await fetch('/api/ask', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({goal:goal})});
      if (handleAuthFail(r)) return;
      if (r.ok) { const t = await r.json(); selectedTaskID = t.id; }
      setTimeout(refresh, 250);
    }

    async function approve(id, allow) {
      const r = await fetch('/api/approve', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({task_id:id, allow:allow})});
      if (handleAuthFail(r)) return;
      setTimeout(refresh, 250);
    }

    async function rollbackTask(id) {
      const r = await fetch('/api/rollback', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({task_id:id})});
      if (handleAuthFail(r)) return;
      setTimeout(refresh, 250);
    }

    async function addSecret() {
      const name = document.getElementById('secName').value.trim();
      const value = document.getElementById('secVal').value;
      if (!name || !value) return;
      const r = await fetch('/api/secret', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({name, value})});
      if (handleAuthFail(r)) return;
      document.getElementById('secName').value = '';
      document.getElementById('secVal').value = '';
      refresh();
    }

    async function rmSecret(name) {
      const r = await fetch('/api/secret/rm', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({name})});
      if (handleAuthFail(r)) return;
      refresh();
    }

    async function savePref() {
      const val = document.getElementById('prefPolicy').value;
      const r = await fetch('/api/pref', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({key:'approval_policy', value:val})});
      if (handleAuthFail(r)) return;
      refresh();
    }

    async function runGUI(tool, args) {
      document.getElementById('guiOut').textContent = 'Running ' + tool + ' ' + args.join(' ') + '...';
      const r = await fetch('/api/gui', {method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({tool, args})});
      if (handleAuthFail(r)) return;
      const d = await r.json();
      document.getElementById('guiOut').textContent = 'rc=' + d.exit_code + '\n' + (d.output || '');
      simState.lastAction = tool + ' ' + args.join(' ');
      let wHint = 0;
      for (const a of args) {
        if (typeof a === 'string' && a.startsWith('#')) {
          wHint = parseInt(a.slice(1), 10) || 0;
        }
      }
      animateTraceFromOutput(d.output || '', wHint);
      if (selectedTaskID) loadTaskDetail(selectedTaskID);
    }

    refreshAuth();
    loadBrainForm();
    refresh();
    setInterval(refresh, 2500);
  </script>
</body>
</html>`

var parsedIndex = template.Must(template.New("index").Parse(indexHTML))

func NewServer(provider StateProvider, scrubber *dlp.Scrubber, streamer *stream.Streamer) *Server {
	if scrubber == nil {
		scrubber = dlp.NewScrubber()
	}
	s := &Server{
		provider: provider,
		scrubber: scrubber,
		streamer: streamer,
		mux:      http.NewServeMux(),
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
		if !allowedHost(r.Host) {
			http.Error(w, "forbidden host", http.StatusForbidden)
			return
		}
		next.ServeHTTP(w, r)
	})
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
	s.mux.HandleFunc("/api/pref", s.handlePref)
	s.mux.HandleFunc("/api/gui", s.handleGUI)
	if s.streamer != nil {
		s.mux.Handle("/stream.ts", s.requireStreamAuth(s.streamer))
		s.mux.Handle("/stream.mjpeg", s.requireStreamAuth(s.streamer))
	}
}

func (s *Server) handleIndex(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	_ = parsedIndex.Execute(w, nil)
}

func (s *Server) handleTasks(w http.ResponseWriter, r *http.Request) {
	if !s.requireOperatorAuth(w, r) {
		return
	}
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
	resp := map[string]any{
		"tasks":          tasks,
		"facts":          facts,
		"secret_names":   s.provider.SecretNames(),
		"prefs":          prefs,
		"brain":          br,
		"active_viewers": viewers,
	}
	writeScrubbedJSON(w, http.StatusOK, resp, s.scrubber)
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
	}
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.TaskID == "" {
		http.Error(w, "task_id is required", http.StatusBadRequest)
		return
	}
	if err := s.provider.ApproveTask(req.TaskID, req.Allow); err != nil {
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
