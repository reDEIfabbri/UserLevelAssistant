package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"path/filepath"
	"strings"
	"sync"
	"time"
	"unicode"

	ulactx "ula/internal/context"
	"ula/internal/helpers"
	"ula/internal/replay"
	"ula/internal/webui"
)

// ULA Connect (plans/specs/04_system_and_deploy/ula_connect.md): an AI app
// that runs as "ula-app" calls helpers through connect.sock. The app decides
// what to call, ulad decides what it may call: only helpers.ReadOnly so far.
// A session is an ordinary task, so the operator sees it in `ula status`, the
// logs and the dashboard.

const (
	connectMaxSessions = 4
	connectMaxCalls    = 300 // per session
	connectMaxArgs     = 32
	connectMaxArgLen   = 1024
	connectIdle        = 30 * time.Minute
)

type connectHub struct {
	mu       sync.Mutex
	sessions map[string]*connectSession
}

type connectSession struct {
	mu    sync.Mutex // one call at a time
	tr    *taskRecord
	rec   *replay.Recorder
	calls int
	ended bool
	idle  *time.Timer
}

// connectTool is one helper as the app sees it.
type connectTool struct {
	Name    string `json:"name"`
	Title   string `json:"title"`
	Usage   string `json:"usage"`
	Allowed string `json:"allowed,omitempty"` // only these calls; empty: all
}

func connectTools() []connectTool {
	var out []connectTool
	for _, h := range helpers.Readers() {
		t := connectTool{Name: h.Name, Title: h.Title, Usage: ulactx.ToolUsage(h.Name)}
		if h.Reads[0] != "*" {
			t.Allowed = strings.ReplaceAll(strings.Join(h.Reads, ", "), " *", " ...")
		}
		out = append(out, t)
	}
	return out
}

func (d *Daemon) connectHandler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("POST /v1/tools", func(w http.ResponseWriter, _ *http.Request) {
		writeScrubbedJSON(w, http.StatusOK, map[string]any{"tools": connectTools()}, d.scrubber)
	})
	mux.HandleFunc("POST /v1/session", d.handleConnectSession)
	mux.HandleFunc("POST /v1/call", d.handleConnectCall)
	mux.HandleFunc("POST /v1/end", d.handleConnectEnd)
	return mux
}

func readConnectJSON(w http.ResponseWriter, r *http.Request, v any) bool {
	if err := json.NewDecoder(http.MaxBytesReader(w, r.Body, 64<<10)).Decode(v); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return false
	}
	return true
}

func (d *Daemon) handleConnectSession(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Client string `json:"client"`
	}
	if !readConnectJSON(w, r, &req) {
		return
	}
	id, err := d.openConnectSession(req.Client)
	if err != nil {
		http.Error(w, err.Error(), http.StatusTooManyRequests)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"session": id}, d.scrubber)
}

// appName makes the name that an app gives itself safe to show.
func appName(s string) string {
	s = strings.Map(func(r rune) rune {
		if r < 128 && (unicode.IsLetter(r) || unicode.IsDigit(r) || strings.ContainsRune(" ._-", r)) {
			return r
		}
		return -1
	}, s)
	if s = strings.TrimSpace(s); len(s) > 40 {
		s = s[:40]
	}
	if s == "" {
		return "unnamed app"
	}
	return s
}

func (d *Daemon) openConnectSession(client string) (string, error) {
	h := &d.connect
	h.mu.Lock()
	defer h.mu.Unlock()
	if len(h.sessions) >= connectMaxSessions {
		return "", fmt.Errorf("too many open sessions (at most %d); close another app first", connectMaxSessions)
	}
	rnd := make([]byte, 16)
	if _, err := rand.Read(rnd); err != nil {
		return "", err
	}
	name := appName(client)
	// The app's name is its own claim, and the conversation stays in the app.
	tr := d.newTask("ULA Connect: session of an AI app that calls itself \""+name+"\"", "connect")
	tr.snap.State = "running"
	rec, err := replay.NewRecorder(filepath.Join(d.cfg.LogDir, "tasks"), tr.snap.ID, tr.snap.Goal, d.scrubber)
	if err != nil {
		return "", errors.New("the session cannot be recorded: " + d.scrubber.Scrub(err.Error()))
	}
	d.addTask(tr)
	s := &connectSession{tr: tr, rec: rec}
	id := hex.EncodeToString(rnd)
	s.idle = time.AfterFunc(connectIdle, func() { d.endConnectSession(id, "no calls for 30 minutes") })
	if h.sessions == nil {
		h.sessions = map[string]*connectSession{}
	}
	h.sessions[id] = s
	return id, nil
}

func (d *Daemon) connectSession(id string) *connectSession {
	d.connect.mu.Lock()
	defer d.connect.mu.Unlock()
	return d.connect.sessions[id]
}

func (d *Daemon) handleConnectCall(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Session string   `json:"session"`
		Tool    string   `json:"tool"`
		Args    []string `json:"args"`
	}
	if !readConnectJSON(w, r, &req) {
		return
	}
	s := d.connectSession(req.Session)
	if s == nil {
		http.Error(w, "no such session", http.StatusNotFound)
		return
	}
	out, rc := d.connectCall(s, req.Tool, req.Args)
	writeScrubbedJSON(w, http.StatusOK, map[string]any{"output": out, "exit_code": rc}, d.scrubber)
}

// connectDeny returns why a call is refused, or "".
func connectDeny(tool string, args []string) string {
	if len(args) > connectMaxArgs {
		return fmt.Sprintf("at most %d arguments", connectMaxArgs)
	}
	for _, a := range args {
		if len(a) > connectMaxArgLen || strings.IndexFunc(a, unicode.IsControl) >= 0 {
			return "an argument is too long or has control characters"
		}
	}
	if !helpers.ReadOnly(tool, args) {
		return "ULA Connect offers only calls that change nothing. Tell the user what you would change and why; they can do it themselves or with `ula ask`"
	}
	return ""
}

func (d *Daemon) connectCall(s *connectSession, tool string, args []string) (string, int) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.ended {
		return "this session has ended", 1
	}
	if s.calls >= connectMaxCalls {
		return fmt.Sprintf("this session has made %d calls, the maximum; start the app again", connectMaxCalls), 1
	}
	s.calls++
	s.idle.Stop()
	defer s.idle.Reset(connectIdle)
	step := s.calls

	if why := connectDeny(tool, args); why != "" {
		msg := "POLICY_DENY: " + why
		if len(tool) > 64 {
			tool = tool[:64]
		}
		if len(args) > connectMaxArgs {
			args = args[:connectMaxArgs]
		}
		if s.rec.RecordStep(replay.AuditEntry{Step: step, Event: "policy_deny", Tool: tool, Args: args, ExitCode: 3, Summary: msg}) != nil {
			return "the call cannot be recorded", 1
		}
		d.connectStep(s, step, tool, 3, msg, "", msg)
		return msg, 3
	}

	start := time.Now()
	args, err := d.prepareHelperArgs(s.rec, tool, args)
	if err != nil {
		return d.scrubber.Scrub(err.Error()), 1
	}
	raw, rc := d.runHelper(tool, args, s.rec.Dir())
	out := d.scrubber.Scrub(raw)
	window, logFile, err := ulactx.SliceToolOutput(tool, s.rec.Dir(), step, out)
	if err != nil {
		window = out
	}
	if logFile == "" && out != "" {
		logFile, _ = s.rec.WriteStepLog(step, out)
	}
	if logFile != "" {
		logFile = filepath.Base(logFile)
	}
	line := singleLinePreview(window, 180)
	if err := s.rec.RecordStep(replay.AuditEntry{Step: step, Event: "tool_exec", Tool: tool, Args: args, ExitCode: rc,
		DurationMs: time.Since(start).Milliseconds(), Summary: line, LogFile: logFile}); err != nil {
		return "the call cannot be recorded, so its result is withheld", 1
	}
	d.connectStep(s, step, tool, rc, window, logFile, line)
	return window, rc
}

func (d *Daemon) connectStep(s *connectSession, step int, tool string, rc int, out, logFile, line string) {
	tr := s.tr
	tr.mu.Lock()
	tr.snap.Step, tr.snap.LastTool, tr.snap.Summary = step, tool, line
	tr.lastTool, tr.lastExit, tr.lastOut, tr.nextStep = tool, rc, out, step+1
	snap := tr.snap
	tr.mu.Unlock()
	d.persistTasks()
	d.writeHUDStatus(snap)
}

func (d *Daemon) handleConnectEnd(w http.ResponseWriter, r *http.Request) {
	var req struct {
		Session string `json:"session"`
	}
	if !readConnectJSON(w, r, &req) {
		return
	}
	d.endConnectSession(req.Session, "the app was closed")
	w.WriteHeader(http.StatusNoContent)
}

func (d *Daemon) endConnectSession(id, why string) {
	d.connect.mu.Lock()
	s := d.connect.sessions[id]
	delete(d.connect.sessions, id)
	d.connect.mu.Unlock()
	if s == nil {
		return
	}
	s.mu.Lock() // after a call that is still running
	defer s.mu.Unlock()
	s.ended = true
	s.idle.Stop()
	d.completeTaskDone(s.tr, s.rec, s.tr.snap.ID, s.calls, fmt.Sprintf("Session ended (%s) after %d calls. Nothing was changed.", why, s.calls), nil)
	s.rec.Close()
}

// newTask makes a task record; addTask lists it.
func (d *Daemon) newTask(goal, backend string) *taskRecord {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.seq++
	rnd := make([]byte, 2)
	_, _ = rand.Read(rnd)
	id := fmt.Sprintf("task-%04d-%s", d.seq, hex.EncodeToString(rnd))
	return &taskRecord{
		snap: webui.TaskSnapshot{ID: id, Goal: goal, State: "queued", Backend: backend,
			ArtifactDir: filepath.Join(d.cfg.LogDir, "tasks", id)},
		approvalCh: make(chan approval, 1),
		doneCh:     make(chan struct{}),
		nextStep:   1,
	}
}

func (d *Daemon) addTask(tr *taskRecord) {
	d.mu.Lock()
	d.tasks[tr.snap.ID] = tr
	d.order = append(d.order, tr.snap.ID)
	snap := tr.snap
	d.mu.Unlock()
	d.persistTasks()
	d.writeHUDStatus(snap)
}
