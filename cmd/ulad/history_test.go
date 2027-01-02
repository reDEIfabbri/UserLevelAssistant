package main

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"sync"
	"testing"
	"time"

	"ula/internal/brain"
	ulactx "ula/internal/context"
	"ula/internal/webui"
)

const quotedSecret = "pa\"ss\\word-123456"

// fakeKey only looks like an API key. It is put together here, so that secret
// scanners do not take this file for a leak.
var fakeKey = "sk-" + "proj-abc" + strings.Repeat("dE5f", 12)

// llm is a model server that notes what it receives.
type llm struct {
	*httptest.Server
	mu   sync.Mutex
	got  [][]ulactx.PromptMessage
	next []func(http.ResponseWriter)
}

func newLLM(t *testing.T, next ...func(http.ResponseWriter)) *llm {
	l := &llm{next: next}
	l.Server = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		var body struct{ Messages []ulactx.PromptMessage }
		_ = json.NewDecoder(r.Body).Decode(&body)
		l.mu.Lock()
		n := len(l.got)
		l.got = append(l.got, body.Messages)
		l.mu.Unlock()
		if n < len(l.next) {
			l.next[n](w)
			return
		}
		say(`{"done":true,"summary":"finished"}`)(w)
	}))
	t.Cleanup(l.Close)
	return l
}

func (l *llm) received() [][]ulactx.PromptMessage {
	l.mu.Lock()
	defer l.mu.Unlock()
	return append([][]ulactx.PromptMessage(nil), l.got...)
}

func say(text string) func(http.ResponseWriter) {
	return func(w http.ResponseWriter) {
		_ = json.NewEncoder(w).Encode(map[string]any{"choices": []any{map[string]any{"message": map[string]string{"content": text}}}})
	}
}

func historyDaemon(t *testing.T, config string, backends ...brain.Backend) *Daemon {
	t.Helper()
	dir := t.TempDir()
	conf := filepath.Join(dir, "config.toml")
	if err := os.WriteFile(conf, []byte(config), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "ula-dmesg"), []byte("#!/bin/sh\necho 'a \"quoted\" <line>'\n"), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{ConfigFile: conf, RunDir: dir + "/run", StateDir: dir + "/state", LogDir: dir + "/log",
		LibexecDir: dir, EtcRoot: dir + "/etc", Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	if err := d.scrubber.SetSecret("wifi", quotedSecret); err != nil {
		t.Fatal(err)
	}
	f := brain.NewFailoverBrain(time.Millisecond, backends...)
	d.brain = f
	d.prefs["backend"] = "http_api"
	return d
}

func httpBrain(t *testing.T, d **Daemon, url, model string, timeout time.Duration) brain.Backend {
	return lateBrain(func() brain.Backend {
		b, err := brain.NewHTTPBrain(brain.HTTPConfig{Name: model, BaseURL: url + "/v1?key=QUERY-KEY", APIKey: "HEADER-KEY", Model: model, Scrubber: (*d).scrubber, RequestTimeout: timeout})
		if err != nil {
			t.Fatal(err)
		}
		return b
	})
}

func runGoal(t *testing.T, d *Daemon, goal string) webui.TaskSnapshot {
	t.Helper()
	snap, err := d.SubmitGoal(goal)
	if err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 1000; i++ {
		tr := d.tasks[snap.ID]
		tr.mu.Lock()
		s := tr.snap
		tr.mu.Unlock()
		if taskEnded := s.State == "done" || s.State == "failed"; taskEnded {
			waitSaved(t, d, snap.ID)
			return s
		}
		time.Sleep(10 * time.Millisecond)
	}
	t.Fatal("the task did not end")
	return snap
}

func operatorGet(d *Daemon, path string) *httptest.ResponseRecorder {
	rec := httptest.NewRecorder()
	d.operatorHandler().ServeHTTP(rec, httptest.NewRequest(http.MethodGet, path, nil))
	return rec
}

func bundle(t *testing.T, data []byte) map[string]string {
	t.Helper()
	gz, err := gzip.NewReader(bytes.NewReader(data))
	if err != nil {
		t.Fatal(err)
	}
	files := map[string]string{}
	for tr := tar.NewReader(gz); ; {
		h, err := tr.Next()
		if err == io.EOF {
			return files
		}
		if err != nil {
			t.Fatal(err)
		}
		b, _ := io.ReadAll(tr)
		files[filepath.Base(h.Name)] = string(b)
	}
}

func TestHistoryIsWhatTheModelGot(t *testing.T) {
	var d *Daemon
	pem := "-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAA\n-----END OPENSSH PRIVATE KEY-----"
	first := newLLM(t,
		say("the password is "+quotedSecret+" and "+pem+" and "+fakeKey),
		func(w http.ResponseWriter) { w.WriteHeader(429); _, _ = io.WriteString(w, "slow down") },
		func(http.ResponseWriter) { time.Sleep(600 * time.Millisecond) })
	second := newLLM(t, say(`{"tool":"ula-dmesg","args":[]}`), say(`{"tool":"ula-dmesg","args":[]}`))
	d = historyDaemon(t, "[history]\nprompts = true\n", httpBrain(t, &d, first.URL, "one", 300*time.Millisecond), httpBrain(t, &d, second.URL, "two", 5*time.Second))
	d.cfg.QuotaSleepEnabled = false
	snap := runGoal(t, d, "connect with "+quotedSecret)
	if snap.State != "done" {
		t.Fatalf("%+v", snap)
	}

	entries, broken, err := d.hist.Read(snap.ID)
	if err != nil || broken != 0 {
		t.Fatal(err, broken)
	}
	sent := map[string][][]ulactx.PromptMessage{}
	var ends []string
	for i, e := range entries {
		if want := i/2 + 1; e.Attempt != want || (e.Type == "request") != (i%2 == 0) {
			t.Fatalf("entry %d: %s of attempt %d", i, e.Type, e.Attempt)
		}
		if e.Type == "request" {
			if e.Host != "127.0.0.1" {
				t.Errorf("host %q", e.Host)
			}
			sent[e.Model] = append(sent[e.Model], e.Messages)
			continue
		}
		status := 0
		if e.Status != nil {
			status = *e.Status
		}
		ends = append(ends, http.StatusText(status)+"/"+map[bool]string{true: "error", false: "ok"}[e.Error != ""])
	}
	if !reflect.DeepEqual(sent["one"], first.received()) || !reflect.DeepEqual(sent["two"], second.received()) {
		t.Error("the recorded messages are not those that the servers received")
	}
	if got := strings.Join(ends[:6], " "); got != "OK/error OK/ok Too Many Requests/error OK/ok /error OK/ok" {
		t.Errorf("answers: %s", got)
	}

	raw, err := os.ReadFile(filepath.Join(d.cfg.StateDir, "prompt-history", snap.ID+".jsonl"))
	if err != nil {
		t.Fatal(err)
	}
	shown := operatorGet(d, "/v1/prompts?task_id="+snap.ID)
	with := operatorGet(d, "/v1/export?prompts=1&task_id="+snap.ID)
	without := operatorGet(d, "/v1/export?task_id="+snap.ID)
	if shown.Code != 200 || with.Code != 200 || without.Code != 200 {
		t.Fatal(shown.Code, with.Code, without.Code)
	}
	exported := bundle(t, with.Body.Bytes())["prompts.jsonl"]
	if strings.Count(exported, "\n") != len(entries) {
		t.Errorf("prompts.jsonl has %d lines for %d entries", strings.Count(exported, "\n"), len(entries))
	}
	if _, in := bundle(t, without.Body.Bytes())["prompts.jsonl"]; in || without.Header().Get(webui.PromptsLeftOutHeader) == "" || with.Header().Get(webui.PromptsLeftOutHeader) != "" {
		t.Error("the bundle must leave the history out and say so, unless it is asked for")
	}
	for name, text := range map[string]string{"file": string(raw), "ula prompts": shown.Body.String(), "bundle": exported} {
		if !strings.Contains(text, "the password is") {
			t.Errorf("%s: the answer is missing", name)
		}
		for _, s := range []string{"word-123456", "b3BlbnNz", "sk-proj-abc", "QUERY-KEY", "HEADER-KEY"} {
			if strings.Contains(text, s) {
				t.Errorf("%s contains %q", name, s)
			}
		}
	}

	// A secret stored later is removed when the history is shown.
	_ = d.scrubber.SetSecret("later", "the password is")
	if strings.Contains(operatorGet(d, "/v1/prompts?task_id="+snap.ID).Body.String(), "the password is") {
		t.Error("a secret that was stored later is shown")
	}
}

func TestHistoryOfACLIProgram(t *testing.T) {
	var d *Daemon
	dir := t.TempDir()
	tool := filepath.Join(dir, "mymodel")
	script := "#!/bin/sh\ncat > " + dir + "/stdin\necho '{\"done\":true,\"summary\":\"finished\"}'\n"
	if err := os.WriteFile(tool, []byte(script), 0o755); err != nil {
		t.Fatal(err)
	}
	d = historyDaemon(t, "[history]\nprompts = true\n", lateBrain(func() brain.Backend {
		b, err := brain.NewCLIBridgeBrain(brain.CLIBridgeConfig{Binary: tool, Args: []string{"--token=ARG-KEY"}, Scrubber: d.scrubber})
		if err != nil {
			t.Fatal(err)
		}
		return b
	}))
	snap := runGoal(t, d, "connect with "+quotedSecret)
	entries, _, err := d.hist.Read(snap.ID)
	if err != nil || len(entries) != 2 || entries[0].Program != "mymodel" || entries[1].Status == nil || *entries[1].Status != 0 || !strings.Contains(entries[1].Text, "finished") {
		t.Fatalf("%v %+v", err, entries)
	}
	var want strings.Builder
	for _, m := range entries[0].Messages {
		want.WriteString("[" + strings.ToUpper(m.Role) + "]\n" + m.Content + "\n\n")
	}
	if got, _ := os.ReadFile(dir + "/stdin"); string(got) != want.String() {
		t.Error("the recorded messages are not what the program received")
	}
	raw, _ := os.ReadFile(filepath.Join(d.cfg.StateDir, "prompt-history", snap.ID+".jsonl"))
	if strings.Contains(string(raw), "ARG-KEY") || strings.Contains(string(raw), "word-123456") {
		t.Error("the history contains an argument or a secret")
	}
}

func TestHistoryOff(t *testing.T) {
	var d *Daemon
	l := newLLM(t)
	d = historyDaemon(t, "", httpBrain(t, &d, l.URL, "one", time.Second))
	snap := runGoal(t, d, "say hello")
	if _, err := os.Stat(filepath.Join(d.cfg.StateDir, "prompt-history")); err == nil {
		t.Error("there is a folder although the history is off")
	}
	for _, path := range []string{"/v1/prompts?task_id=", "/v1/export?prompts=1&task_id="} {
		if r := operatorGet(d, path+snap.ID); r.Code != 404 || !strings.Contains(r.Body.String(), "recording is off") {
			t.Errorf("%s: %d %s", path, r.Code, r.Body)
		}
	}
	if r := operatorGet(d, "/v1/export?task_id="+snap.ID); r.Code != 200 || r.Header().Get(webui.PromptsLeftOutHeader) != "" {
		t.Errorf("export: %d %v", r.Code, r.Header())
	}
	dir := t.TempDir()
	conf := filepath.Join(dir, "config.toml")
	_ = os.WriteFile(conf, []byte("[history]\nprompts = ture\n"), 0o644)
	if _, err := newDaemon(DaemonConfig{ConfigFile: conf, RunDir: dir + "/run", StateDir: dir + "/state", LogDir: dir + "/log", LibexecDir: dir, EtcRoot: dir + "/etc", Backend: "demo"}); err == nil {
		t.Error("ulad starts with a typo in [history]")
	}
}

// Without a record, nothing may be sent: not to the next model either.
func TestHistoryThatCannotBeWrittenStopsTheTask(t *testing.T) {
	var d *Daemon
	one, two := newLLM(t), newLLM(t)
	d = historyDaemon(t, "[history]\nprompts = true\n", httpBrain(t, &d, one.URL, "one", time.Second), httpBrain(t, &d, two.URL, "two", time.Second))
	if err := os.WriteFile(filepath.Join(d.cfg.StateDir, "prompt-history"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	snap := runGoal(t, d, "say hello")
	if snap.State != "failed" || !strings.Contains(snap.Summary, "the prompt history cannot be written") {
		t.Errorf("%+v", snap)
	}
	if len(one.received())+len(two.received()) != 0 {
		t.Error("a prompt was sent without a record")
	}
}

// lateBrain makes its backend at the first use, when the daemon exists.
func lateBrain(make func() brain.Backend) brain.Backend { return &lazyBrain{make: make} }

type lazyBrain struct {
	brain.Backend
	make func() brain.Backend
}

func (l *lazyBrain) Name() string { return "lazy" }
func (l *lazyBrain) Decide(ctx context.Context, r brain.Request) (brain.Decision, error) {
	if l.Backend == nil {
		l.Backend = l.make()
	}
	return l.Backend.Decide(ctx, r)
}
