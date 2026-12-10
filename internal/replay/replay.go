package replay

import (
	"archive/tar"
	"bufio"
	"bytes"
	"compress/gzip"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"ula/internal/dlp"
)

// AuditEntry is one step record written to audit.jsonl.
type AuditEntry struct {
	Timestamp    string   `json:"ts"`
	TaskID       string   `json:"task_id"`
	Step         int      `json:"step"`
	Event        string   `json:"event"`
	Tool         string   `json:"tool,omitempty"`
	Args         []string `json:"args,omitempty"`
	ExitCode     int      `json:"exit_code"`
	DurationMs   int64    `json:"duration_ms,omitempty"`
	Summary      string   `json:"summary,omitempty"`
	SnapshotHash string   `json:"snapshot_hash,omitempty"`
	LogFile      string   `json:"log_file,omitempty"`
}

// Recorder manages sanitized per-task forensic and replay artifacts.
type Recorder struct {
	mu       sync.Mutex
	taskID   string
	dir      string
	scrubber *dlp.Scrubber
	started  time.Time
	auditF   *os.File
	sessF    *os.File
	castF    *os.File
	entries  []AuditEntry
	goal     string
}

// NewRecorder creates or opens a task replay directory under baseDir/<taskID>.
func NewRecorder(baseDir, taskID, goal string, scrubber *dlp.Scrubber) (*Recorder, error) {
	if scrubber == nil {
		scrubber = dlp.NewScrubber()
	}
	dir := filepath.Join(baseDir, taskID)
	if err := os.MkdirAll(filepath.Join(dir, "patches"), 0o750); err != nil {
		return nil, err
	}

	auditPath := filepath.Join(dir, "audit.jsonl")
	sessPath := filepath.Join(dir, "session.log")
	castPath := filepath.Join(dir, "terminal.cast")

	auditF, err := os.OpenFile(auditPath, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o640)
	if err != nil {
		return nil, err
	}
	sessF, err := os.OpenFile(sessPath, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o640)
	if err != nil {
		auditF.Close()
		return nil, err
	}

	castExists := false
	if st, statErr := os.Stat(castPath); statErr == nil && st.Size() > 0 {
		castExists = true
	}
	castF, err := os.OpenFile(castPath, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o640)
	if err != nil {
		auditF.Close()
		sessF.Close()
		return nil, err
	}

	now := time.Now().UTC()
	rec := &Recorder{
		taskID:   taskID,
		dir:      dir,
		scrubber: scrubber,
		started:  now,
		auditF:   auditF,
		sessF:    sessF,
		castF:    castF,
		goal:     scrubber.Scrub(goal),
	}

	if !castExists {
		hdr := map[string]any{
			"version":   2,
			"width":     120,
			"height":    36,
			"timestamp": now.Unix(),
			"title":     fmt.Sprintf("ULA Task %s", taskID),
			"env": map[string]string{
				"TERM":  "xterm-256color",
				"SHELL": "/bin/sh",
			},
		}
		hdrBytes, _ := json.Marshal(hdr)
		_, _ = castF.Write(append(hdrBytes, '\n'))
		_ = os.Chmod(castPath, 0o640)
	}
	_ = os.Chmod(auditPath, 0o640)
	_ = os.Chmod(sessPath, 0o640)

	rec.LogSession(fmt.Sprintf("=== Task %s started | goal=%s ===", taskID, rec.goal))
	return rec, nil
}

// Dir returns the task's artifact directory path.
func (r *Recorder) Dir() string {
	return r.dir
}

// RecordStep writes a scrubbed AuditEntry to audit.jsonl, session.log, and terminal.cast.
func (r *Recorder) RecordStep(e AuditEntry) error {
	r.mu.Lock()
	defer r.mu.Unlock()

	if e.Timestamp == "" {
		e.Timestamp = time.Now().UTC().Format(time.RFC3339Nano)
	}
	e.TaskID = r.taskID
	e.Summary = r.scrubber.Scrub(e.Summary)
	e.Tool = r.scrubber.Scrub(e.Tool)
	cleanArgs := make([]string, len(e.Args))
	for i, a := range e.Args {
		cleanArgs[i] = r.scrubber.Scrub(a)
	}
	e.Args = cleanArgs

	line, err := json.Marshal(e)
	if err != nil {
		return err
	}
	if _, err := r.auditF.Write(append(line, '\n')); err != nil {
		return err
	}
	r.entries = append(r.entries, e)

	cmdDisplay := e.Tool
	if len(e.Args) > 0 {
		cmdDisplay += " " + strings.Join(e.Args, " ")
	}
	sessLine := fmt.Sprintf("[%s] step=%d event=%s cmd=%q rc=%d %s\n",
		e.Timestamp, e.Step, e.Event, cmdDisplay, e.ExitCode, e.Summary)
	_, _ = r.sessF.WriteString(r.scrubber.Scrub(sessLine))

	r.writeCastLocked(fmt.Sprintf("$ %s\r\n[rc=%d] %s\r\n", cmdDisplay, e.ExitCode, e.Summary))
	return nil
}

// LogSession appends a scrubbed human-readable log line to session.log and terminal.cast.
func (r *Recorder) LogSession(msg string) {
	r.mu.Lock()
	defer r.mu.Unlock()
	clean := r.scrubber.Scrub(msg)
	ts := time.Now().UTC().Format(time.RFC3339)
	_, _ = fmt.Fprintf(r.sessF, "[%s] %s\n", ts, clean)
	r.writeCastLocked(clean + "\r\n")
}

// WriteStepLog writes scrubbed command output to <taskDir>/step-<N>.log with mode 0640.
func (r *Recorder) WriteStepLog(step int, raw string) (string, error) {
	clean := r.scrubber.Scrub(raw)
	path := filepath.Join(r.dir, fmt.Sprintf("step-%d.log", step))
	if err := os.WriteFile(path, []byte(clean), 0o640); err != nil {
		return "", err
	}
	_ = os.Chmod(path, 0o640)
	return path, nil
}

// SavePatch writes a sanitized template or diff to <taskDir>/patches/<name> retaining {{ULA_SECRET:*}}.
func (r *Recorder) SavePatch(name, content string) (string, error) {
	safeName := filepath.Base(name)
	if safeName == "" || safeName == "." || safeName == ".." {
		return "", fmt.Errorf("invalid patch filename %q", name)
	}
	clean := r.scrubber.Scrub(content)
	path := filepath.Join(r.dir, "patches", safeName)
	if err := os.WriteFile(path, []byte(clean), 0o640); err != nil {
		return "", err
	}
	_ = os.Chmod(path, 0o640)
	return path, nil
}

// CompileReproduceScript compiles an idempotent, secret-free reproduce.sh from recorded steps.
func (r *Recorder) CompileReproduceScript() (string, error) {
	r.mu.Lock()
	entries := append([]AuditEntry(nil), r.entries...)
	goal := r.goal
	r.mu.Unlock()

	var b strings.Builder
	b.WriteString("#!/bin/sh\n")
	b.WriteString("# Auto-generated idempotent replay script for ULA task " + r.taskID + "\n")
	b.WriteString("# Goal: " + strings.ReplaceAll(goal, "\n", " ") + "\n")
	b.WriteString("# All secrets remain referenced solely via {{ULA_SECRET:<name>}} markers.\n")
	b.WriteString("set -eu\n\n")
	b.WriteString("ULA_LIBEXEC=\"${ULA_LIBEXEC:-/usr/local/libexec/ula}\"\n")
	b.WriteString("DRY_RUN=\"${DRY_RUN:-0}\"\n\n")
	b.WriteString("run_step() {\n")
	b.WriteString("  if [ \"$DRY_RUN\" = \"1\" ]; then\n")
	b.WriteString("    printf '[DRY-RUN] %s\\n' \"$*\"\n")
	b.WriteString("  else\n")
	b.WriteString("    \"$@\"\n")
	b.WriteString("  fi\n")
	b.WriteString("}\n\n")

	for _, e := range entries {
		// Approval and policy events carry the tool name too; only executed steps replay.
		if e.Event != "tool_exec" || e.Tool == "" || !isReplayableEntry(e) {
			continue
		}
		quoted := make([]string, 0, len(e.Args)+1)
		quoted = append(quoted, fmt.Sprintf("\"$ULA_LIBEXEC/%s\"", shellSafeWord(filepath.Base(e.Tool))))
		for _, a := range e.Args {
			quoted = append(quoted, shellQuote(r.scrubber.Scrub(a)))
		}
		fmt.Fprintf(&b, "# Step %d (%s)\nrun_step %s\n\n", e.Step, e.Event, strings.Join(quoted, " "))
	}

	scriptPath := filepath.Join(r.dir, "reproduce.sh")
	scrubbed := r.scrubber.Scrub(b.String())
	if err := os.WriteFile(scriptPath, []byte(scrubbed), 0o750); err != nil {
		return "", err
	}
	_ = os.Chmod(scriptPath, 0o750)
	return scriptPath, nil
}

// Close flushes and closes open artifact handles.
func (r *Recorder) Close() error {
	r.mu.Lock()
	defer r.mu.Unlock()
	var firstErr error
	for _, f := range []*os.File{r.auditF, r.sessF, r.castF} {
		if f != nil {
			if err := f.Close(); err != nil && firstErr == nil {
				firstErr = err
			}
		}
	}
	r.auditF, r.sessF, r.castF = nil, nil, nil
	return firstErr
}

func (r *Recorder) writeCastLocked(text string) {
	if r.castF == nil {
		return
	}
	elapsed := time.Since(r.started).Seconds()
	clean := r.scrubber.Scrub(text)
	ev := []any{elapsed, "o", clean}
	b, err := json.Marshal(ev)
	if err != nil {
		return
	}
	_, _ = r.castF.Write(append(b, '\n'))
}

func isReplayableEntry(e AuditEntry) bool {
	base := filepath.Base(e.Tool)
	switch base {
	case "ula-etc-patch", "ula-pkg-install", "ula-svc", "ula-net-ctl", "ula-etc-snapshot", "ula-gui":
		return true
	case "ula-fs":
		if len(e.Args) == 0 {
			return false
		}
		switch e.Args[0] {
		case "mkdir", "write", "append", "cp", "mv", "rm", "symlink", "hardlink":
			return true
		default:
			return false
		}
	default:
		return false
	}
}

func shellSafeWord(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' {
			b.WriteByte(c)
		}
	}
	return b.String()
}

func shellQuote(s string) string {
	return "'" + strings.ReplaceAll(s, "'", `'\''`) + "'"
}

// ReadAudit parses audit.jsonl lines from a task directory.
func ReadAudit(taskDir string) ([]AuditEntry, error) {
	f, err := os.Open(filepath.Join(taskDir, "audit.jsonl"))
	if err != nil {
		return nil, err
	}
	defer f.Close()

	var entries []AuditEntry
	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		line := strings.TrimSpace(scanner.Text())
		if line == "" {
			continue
		}
		var e AuditEntry
		if err := json.Unmarshal([]byte(line), &e); err == nil {
			entries = append(entries, e)
		}
	}
	return entries, scanner.Err()
}

// ExportTarGz writes a scrubbed support archive (.tar.gz) of taskDir.
func ExportTarGz(taskDir, outPath string, scrubber *dlp.Scrubber) error {
	data, err := ExportTarGzBytes(taskDir, scrubber)
	if err != nil {
		return err
	}
	return os.WriteFile(outPath, data, 0o640)
}

// ExportTarGzBytes compiles a scrubbed .tar.gz support archive of taskDir into memory.
func ExportTarGzBytes(taskDir string, scrubber *dlp.Scrubber) ([]byte, error) {
	if scrubber == nil {
		scrubber = dlp.NewScrubber()
	}
	var buf bytes.Buffer
	gz := gzip.NewWriter(&buf)
	tw := tar.NewWriter(gz)

	base := filepath.Base(taskDir)
	err := filepath.WalkDir(taskDir, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			return walkErr
		}
		if d.IsDir() {
			return nil
		}
		rel, err := filepath.Rel(taskDir, path)
		if err != nil {
			return err
		}
		raw, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		clean := scrubber.ScrubBytes(raw)
		hdr := &tar.Header{
			Name: filepath.ToSlash(filepath.Join(base, rel)),
			Mode: 0o640,
			Size: int64(len(clean)),
		}
		if strings.HasSuffix(rel, ".sh") {
			hdr.Mode = 0o750
		}
		if err := tw.WriteHeader(hdr); err != nil {
			return err
		}
		_, err = tw.Write(clean)
		return err
	})
	if err != nil {
		tw.Close()
		gz.Close()
		return nil, err
	}
	if err := tw.Close(); err != nil {
		gz.Close()
		return nil, err
	}
	if err := gz.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}
