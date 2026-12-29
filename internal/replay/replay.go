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
	"regexp"
	"sort"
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

// tierC lists the helpers that only run as root (0700 root:root).
var tierC = map[string]bool{
	"ula-etc-snapshot": true, "ula-etc-patch": true, "ula-pkg-install": true, "ula-pkg-local": true,
	"ula-fw-install": true, "ula-cert-op": true, "ula-fsck": true, "ula-kmod": true, "ula-mount-ctl": true,
}

// replayPrelude is the fixed part of every reproduce.sh: options, the
// run_step wrapper, and input(), which finds a recorded input file (template,
// package, firmware), checks its pinned SHA-256 and stages a copy where the
// helpers accept it. A missing or different file is reported with what was
// expected and where it came from; the script stops (ON_MISSING=stop) or
// skips that step (ON_MISSING=skip).
const replayPrelude = `ULA_LIBEXEC="${ULA_LIBEXEC:-/usr/local/libexec/ula}"
DRY_RUN="${DRY_RUN:-0}"
ON_MISSING="${ON_MISSING:-stop}"
BUNDLE_DIR="$(cd "$(dirname "$0")" && pwd)"
ULA_INPUTS="${ULA_INPUTS:-$BUNDLE_DIR/inputs}"
ULA_STAGE_DIR="${ULA_STAGE_DIR:-/tmp/ula-work}"
STEP=0

run_step() {
  if [ "$DRY_RUN" = "1" ]; then
    printf '[DRY-RUN] %s\n' "$*"
  else
    "$@"
  fi
}

# input <path> <sha256|-> <what> <where it came from>
# Sets INPUT to a staged copy of the file, or to "" if the step is skipped.
# <path> is relative to the bundle; inputs/<name> is looked up in $ULA_INPUTS.
input() {
  INPUT=""
  case "$1" in
    inputs/*) src="$ULA_INPUTS/${1#inputs/}" ;;
    *) src="$BUNDLE_DIR/$1" ;;
  esac
  if [ -f "$src" ]; then
    if [ "$2" = "-" ] || [ "$(sha256sum "$src" | cut -d' ' -f1)" = "$2" ]; then
      if [ "$DRY_RUN" = "1" ]; then INPUT="$src"; return 0; fi
      if [ ! -d "$ULA_STAGE_DIR" ]; then
        printf 'reproduce.sh: %s does not exist; is ULA installed on this machine?\n' "$ULA_STAGE_DIR" >&2
        exit 1
      fi
      # mktemp -d makes a new, unpredictable 0700 directory and never reuses
      # an existing path: $ULA_STAGE_DIR is writable by the ula user, so a
      # fixed name could be pre-created as a symlink to redirect root's cp.
      stage="$(mktemp -d "$ULA_STAGE_DIR/replay.XXXXXXXX")"
      dst="$stage/$(basename "$src")"
      cp "$src" "$dst"
      # The helpers read it as the ula user; they re-check the pinned SHA-256.
      if [ "$(id -u)" = "0" ]; then chown ula:ula "$stage" "$dst"; fi
      INPUT="$dst"
      return 0
    fi
    printf 'MISSING_INPUT step %s: %s (%s) differs from the recorded file\n' "$STEP" "$src" "$3" >&2
  else
    printf 'MISSING_INPUT step %s: %s (%s) not found\n' "$STEP" "$src" "$3" >&2
  fi
  [ "$2" = "-" ] || printf '  expected sha256: %s\n' "$2" >&2
  [ -z "$4" ] || printf '  %s\n' "$4" >&2
  if [ "$DRY_RUN" = "1" ] || [ "$ON_MISSING" = "skip" ]; then
    printf '  step %s skipped\n' "$STEP" >&2
    return 0
  fi
  printf '  stopping: put the file there (or point ULA_INPUTS at it), or rerun with ON_MISSING=skip\n' >&2
  exit 3
}

`

// CompileReproduceScript compiles an idempotent, secret-free reproduce.sh
// from the task's successful steps. Steps that need an input file (an /etc
// template, a local package, a firmware file) replay only that exact file:
// templates are kept in the task as patches/<sha256>.tmpl; packages and
// firmware are not (export scrubs every file, which would corrupt binaries)
// and are looked up in inputs/ by their pinned SHA-256.
func (r *Recorder) CompileReproduceScript() (string, error) {
	r.mu.Lock()
	entries := append([]AuditEntry(nil), r.entries...)
	goal := r.goal
	r.mu.Unlock()

	// Where each inspected file came from (install_inspect events).
	provenance := map[string]string{}
	for _, e := range entries {
		if e.Event != "install_inspect" {
			continue
		}
		if sha := pinnedSHA(e.Args); sha != "" {
			for _, part := range strings.Split(e.Summary, " | ") {
				if p, ok := strings.CutPrefix(part, "PROVENANCE "); ok {
					provenance[sha] = "source on the original machine: " + p
				}
			}
		}
	}

	var steps strings.Builder
	needRoot := false
	secrets := map[string]bool{}
	for _, e := range entries {
		// Only steps that ran and succeeded replay (approval events carry the tool name too).
		if e.Event != "tool_exec" || e.Tool == "" || e.ExitCode != 0 || !isReplayableEntry(e) {
			continue
		}
		base := filepath.Base(e.Tool)
		if tierC[base] {
			needRoot = true
		}
		fmt.Fprintf(&steps, "# Step %d\nSTEP=%d\n", e.Step, e.Step)
		switch base {
		case "ula-etc-patch":
			if hasFlag(e.Args, "--grub-rebuild") {
				fmt.Fprintf(&steps, "run_step %s\n", r.stepCommand(base, e.Args))
			} else {
				r.writeEtcPatchStep(&steps, e, secrets)
			}
		case "ula-pkg-local", "ula-fw-install":
			r.writeInstallStep(&steps, e, provenance)
		case "ula-cert-op":
			r.writeCertStep(&steps, e)
		default:
			fmt.Fprintf(&steps, "run_step %s\n", r.stepCommand(base, e.Args))
		}
		steps.WriteString("\n")
	}

	var b strings.Builder
	b.WriteString("#!/bin/sh\n")
	b.WriteString("# Auto-generated idempotent replay script for ULA task " + r.taskID + "\n")
	b.WriteString("# Goal: " + strings.ReplaceAll(goal, "\n", " ") + "\n")
	b.WriteString("# All secrets remain referenced solely via {{ULA_SECRET:<name>}} markers.\n")
	b.WriteString("#\n# Usage: sudo ./reproduce.sh   (DRY_RUN=1 to only print the steps)\n")
	b.WriteString("#   Runs the task's successful steps on a machine with ULA installed.\n")
	b.WriteString("#   Package and firmware files are not in the bundle: put them in ./inputs/\n")
	b.WriteString("#   (or set ULA_INPUTS); each is checked against its recorded SHA-256.\n")
	b.WriteString("#   ON_MISSING=skip skips steps whose input is missing instead of stopping.\n")
	if len(secrets) > 0 {
		names := make([]string, 0, len(secrets))
		for n := range secrets {
			names = append(names, n)
		}
		sort.Strings(names)
		b.WriteString("#   Secrets needed on this machine (ula secret set + ula secret bind): " + strings.Join(names, ", ") + "\n")
	}
	b.WriteString("set -eu\n\n")
	b.WriteString(replayPrelude)
	if needRoot {
		b.WriteString("if [ \"$DRY_RUN\" != \"1\" ] && [ \"$(id -u)\" != \"0\" ] && [ -z \"${ULA_TEST_ETC_ROOT:-}\" ]; then\n")
		b.WriteString("  echo 'reproduce.sh: these steps run root-only ULA helpers; run it as root (or DRY_RUN=1 to preview)' >&2\n")
		b.WriteString("  exit 1\nfi\n\n")
	}
	b.WriteString(steps.String())

	scriptPath := filepath.Join(r.dir, "reproduce.sh")
	scrubbed := r.scrubber.Scrub(b.String())
	if err := os.WriteFile(scriptPath, []byte(scrubbed), 0o750); err != nil {
		return "", err
	}
	_ = os.Chmod(scriptPath, 0o750)
	return scriptPath, nil
}

// stepCommand quotes a helper call for reproduce.sh. An argument equal to
// "\x00INPUT" becomes "$INPUT", the staged copy set by input().
func (r *Recorder) stepCommand(base string, args []string) string {
	quoted := make([]string, 0, len(args)+1)
	quoted = append(quoted, fmt.Sprintf("\"$ULA_LIBEXEC/%s\"", shellSafeWord(base)))
	for _, a := range args {
		if a == "\x00INPUT" {
			quoted = append(quoted, "\"$INPUT\"")
			continue
		}
		quoted = append(quoted, shellQuote(r.scrubber.Scrub(a)))
	}
	return strings.Join(quoted, " ")
}

func (r *Recorder) writeEtcPatchStep(b *strings.Builder, e AuditEntry, secrets map[string]bool) {
	sha := pinnedSHA(e.Args)
	tmpl := argValue(e.Args, "--template")
	target := argValue(e.Args, "--target")
	ref, want := "inputs/"+filepath.Base(tmpl), "-"
	if sha != "" {
		want = sha
		if _, err := os.Stat(filepath.Join(r.dir, "patches", sha+".tmpl")); err == nil {
			ref = "patches/" + sha + ".tmpl"
		}
	}
	if ref == "inputs/"+filepath.Base(tmpl) {
		if rel, err := filepath.Rel(r.dir, tmpl); err == nil && !strings.HasPrefix(rel, "..") && !filepath.IsAbs(rel) {
			ref = filepath.ToSlash(rel)
		}
	}
	if !strings.HasPrefix(ref, "inputs/") {
		if data, err := os.ReadFile(filepath.Join(r.dir, filepath.FromSlash(ref))); err == nil {
			for _, m := range secretRefRe.FindAllStringSubmatch(string(data), -1) {
				secrets[m[1]] = true
			}
		}
	}
	args := replaceArgValue(e.Args, "--template", "\x00INPUT")
	fmt.Fprintf(b, "input %s %s %s ''\n", shellQuote(ref), shellQuote(want), shellQuote("template for "+r.scrubber.Scrub(target)))
	fmt.Fprintf(b, "if [ -n \"$INPUT\" ]; then\n  run_step %s\nfi\n", r.stepCommand("ula-etc-patch", args))
}

func (r *Recorder) writeInstallStep(b *strings.Builder, e AuditEntry, provenance map[string]string) {
	sha := pinnedSHA(e.Args)
	if sha == "" {
		sha = "-"
	}
	// The source file is the last positional argument of "install".
	src := ""
	idx := -1
	for i := 1; i < len(e.Args); i++ {
		switch e.Args[i] {
		case "--sha256", "--dest":
			i++
		default:
			if !strings.HasPrefix(e.Args[i], "-") {
				src, idx = e.Args[i], i
			}
		}
	}
	args := append([]string(nil), e.Args...)
	if idx >= 0 {
		args[idx] = "\x00INPUT"
	}
	what := "package"
	if filepath.Base(e.Tool) == "ula-fw-install" {
		what = "firmware for " + argValue(e.Args, "--dest")
	}
	fmt.Fprintf(b, "input %s %s %s %s\n", shellQuote("inputs/"+filepath.Base(src)), shellQuote(sha),
		shellQuote(r.scrubber.Scrub(what)), shellQuote(r.scrubber.Scrub(provenance[sha])))
	fmt.Fprintf(b, "if [ -n \"$INPUT\" ]; then\n  run_step %s\nfi\n", r.stepCommand(filepath.Base(e.Tool), args))
}

var sha256Re = regexp.MustCompile(`^[0-9a-f]{64}$`)

// pinnedSHA returns the step's --sha256 value if it is a SHA-256 hex digest,
// else "". It names files (patches/<sha>.tmpl), so nothing else may pass.
func pinnedSHA(args []string) string {
	if v := argValue(args, "--sha256"); sha256Re.MatchString(v) {
		return v
	}
	return ""
}

// writeCertStep replays key generation without --rotate, and skips it when
// the key already exists (a replay must never replace a key silently).
func (r *Recorder) writeCertStep(b *strings.Builder, e AuditEntry) {
	args := make([]string, 0, len(e.Args))
	rotated := false
	for _, a := range e.Args {
		if a == "--rotate" {
			rotated = true
			continue
		}
		args = append(args, a)
	}
	typ, name := "tls", argValue(args, "--name")
	switch args[0] {
	case "wireguard-gen":
		typ, name = "wireguard", argValue(args, "--iface")
	case "ssh-keygen":
		typ = "ssh"
	}
	if rotated {
		b.WriteString("# The original step rotated an existing key; the replay never rotates.\n")
	}
	fmt.Fprintf(b, "if [ \"$DRY_RUN\" != \"1\" ] && \"$ULA_LIBEXEC/ula-cert-op\" pubinfo --type %s --name %s 2>/dev/null | grep -q 'key_present=yes'; then\n",
		typ, shellQuote(name))
	fmt.Fprintf(b, "  printf 'Step %%s: %s key %%s already present, skipped\\n' \"$STEP\" %s\nelse\n  run_step %s\nfi\n",
		typ, shellQuote(name), r.stepCommand("ula-cert-op", args))
}

var secretRefRe = regexp.MustCompile(`\{\{ULA_SECRET:([A-Za-z0-9_.-]{1,64})\}\}`)

func argValue(args []string, flag string) string {
	for i := 0; i+1 < len(args); i++ {
		if args[i] == flag {
			return args[i+1]
		}
	}
	return ""
}

func replaceArgValue(args []string, flag, val string) []string {
	out := append([]string(nil), args...)
	for i := 0; i+1 < len(out); i++ {
		if out[i] == flag {
			out[i+1] = val
		}
	}
	return out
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
	case "ula-etc-patch":
		return !hasFlag(e.Args, "--diff")
	case "ula-etc-snapshot":
		// A rollback names a snapshot that exists only on the original machine.
		return len(e.Args) > 0 && e.Args[0] == "commit"
	case "ula-pkg-install", "ula-svc", "ula-net-ctl", "ula-gui":
		return true
	case "ula-kmod":
		return !hasFlag(e.Args, "--dry-run")
	case "ula-pkg-local", "ula-fw-install":
		return len(e.Args) > 0 && e.Args[0] == "install"
	case "ula-cert-op":
		if len(e.Args) == 0 {
			return false
		}
		switch e.Args[0] {
		case "wireguard-gen", "tls-selfsigned", "tls-csr", "ssh-keygen":
			return true
		}
		return false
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

func hasFlag(args []string, flag string) bool {
	for _, a := range args {
		if a == flag {
			return true
		}
	}
	return false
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
