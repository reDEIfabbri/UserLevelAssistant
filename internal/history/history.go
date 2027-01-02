// Package history keeps the optional record of what ulad sent to an AI model
// and what came back (plans/specs/04_system_and_deploy/prompt_history.md).
//
// It is for ulad only: the folder is 0700, and no helper may read it, because
// the worker must not see the prompts of other tasks.
package history

import (
	"bufio"
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"net/url"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"
	"unicode/utf8"

	ulactx "ula/internal/context"
)

// maxText limits the text of one answer, as internal/brain does for HTTP.
const maxText = 1 << 20

const (
	typeRequest = "request"
	typeAnswer  = "answer"
	suffix      = ".jsonl"
)

// ErrNone means that there is no history of a task.
var ErrNone = errors.New("no prompt history")

// WriteError means that an entry could not be written. The task must stop: a
// record with silent gaps is useless for an audit.
type WriteError struct{ Err error }

func (e *WriteError) Error() string { return "the prompt history cannot be written: " + e.Err.Error() }
func (e *WriteError) Unwrap() error { return e.Err }

// Sent is what goes to a model in one attempt. Messages must be the text that
// is sent, after the secret filter.
type Sent struct {
	Backend  string
	Model    string
	Host     string // of an HTTP backend
	Program  string // of a CLI backend
	Messages []ulactx.PromptMessage
}

// Answer is the end of an attempt.
type Answer struct {
	Status *int   // HTTP status or exit code, nil if there was none
	Host   string // the host that answered
	Text   string
	Err    error
}

// Recorder stores an attempt before it is sent, and returns the function that
// stores its answer.
type Recorder func(Sent) (func(Answer) error, error)

// Entry is one line of a history file.
type Entry struct {
	V       int    `json:"v"`
	TS      string `json:"ts"`
	Type    string `json:"type"`
	TaskID  string `json:"task_id"`
	Step    int    `json:"step"`
	Attempt int    `json:"attempt"`

	Backend  string                 `json:"backend,omitempty"`
	Model    string                 `json:"model,omitempty"`
	Host     string                 `json:"host,omitempty"`
	Program  string                 `json:"program,omitempty"`
	Messages []ulactx.PromptMessage `json:"messages,omitempty"`

	Status     *int   `json:"status,omitempty"`
	DurationMS *int64 `json:"duration_ms,omitempty"`
	Text       string `json:"text,omitempty"`
	Cut        bool   `json:"cut,omitempty"`
	Error      string `json:"error,omitempty"`
}

// Store is the folder with one file per task.
type Store struct {
	dir   string
	scrub func(string) string
	mu    sync.Mutex
}

// New returns the store in dir. It creates nothing before the first entry.
func New(dir string, scrub func(string) string) *Store {
	return &Store{dir: dir, scrub: scrub}
}

func (s *Store) path(taskID string) (string, error) {
	if taskID == "" || strings.HasPrefix(taskID, ".") || strings.ContainsAny(taskID, "/\\\x00") {
		return "", fmt.Errorf("invalid task ID %q", taskID)
	}
	return filepath.Join(s.dir, taskID+suffix), nil
}

// Recorder returns the recorder for one step of a task.
func (s *Store) Recorder(taskID string, step int) Recorder {
	return func(sent Sent) (func(Answer) error, error) {
		s.mu.Lock()
		defer s.mu.Unlock()
		old, _, err := s.load(taskID)
		if err != nil && !errors.Is(err, ErrNone) {
			return nil, &WriteError{err}
		}
		attempt := 1
		for _, e := range old {
			if e.Attempt >= attempt {
				attempt = e.Attempt + 1
			}
		}
		start := time.Now()
		if err := s.append(Entry{
			Type: typeRequest, TaskID: taskID, Step: step, Attempt: attempt,
			Backend: sent.Backend, Model: sent.Model, Host: sent.Host, Program: sent.Program, Messages: sent.Messages,
		}); err != nil {
			return nil, &WriteError{err}
		}
		return func(a Answer) error {
			ms := time.Since(start).Milliseconds()
			e := Entry{Type: typeAnswer, TaskID: taskID, Step: step, Attempt: attempt, Status: a.Status, DurationMS: &ms}
			if a.Host != sent.Host {
				e.Host = a.Host
			}
			// The filter must see the text before JSON escapes it.
			e.Text, e.Cut = limit(s.scrub(a.Text))
			if a.Err != nil {
				e.Error, _ = limit(s.scrub(errorText(a.Err)))
			}
			s.mu.Lock()
			defer s.mu.Unlock()
			if err := s.append(e); err != nil {
				return &WriteError{err}
			}
			return nil
		}, nil
	}
}

// errorText leaves out the address of a failed request: its query part can
// hold a key.
func errorText(err error) string {
	var ue *url.Error
	if errors.As(err, &ue) {
		return ue.Err.Error()
	}
	return err.Error()
}

func limit(text string) (string, bool) {
	if len(text) <= maxText {
		return text, false
	}
	end := maxText
	for end > 0 && !utf8.RuneStart(text[end]) {
		end--
	}
	return text[:end], true
}

func encode(e Entry) ([]byte, error) {
	var buf bytes.Buffer
	enc := json.NewEncoder(&buf)
	enc.SetEscapeHTML(false)
	err := enc.Encode(e)
	return buf.Bytes(), err
}

func (s *Store) append(e Entry) (err error) {
	p, err := s.path(e.TaskID)
	if err != nil {
		return err
	}
	e.V, e.TS = 1, time.Now().UTC().Format(time.RFC3339Nano)
	line, err := encode(e)
	if err != nil {
		return err
	}
	if err := os.MkdirAll(s.dir, 0o700); err != nil {
		return err
	}
	if err := os.Chmod(s.dir, 0o700); err != nil {
		return err
	}
	f, err := os.OpenFile(p, os.O_RDWR|os.O_APPEND|os.O_CREATE, 0o600)
	if err != nil {
		return err
	}
	defer func() {
		if cerr := f.Close(); err == nil {
			err = cerr
		}
	}()
	// After a power cut or a full disk, the last line can be incomplete.
	if st, err := f.Stat(); err != nil {
		return err
	} else if st.Size() > 0 {
		last := make([]byte, 1)
		if _, err := f.ReadAt(last, st.Size()-1); err != nil {
			return err
		}
		if last[0] != '\n' {
			line = append([]byte{'\n'}, line...)
		}
	}
	if _, err := f.Write(line); err != nil {
		return err
	}
	if e.Type == typeRequest {
		return f.Sync()
	}
	return nil
}

// load returns the entries of a task and the number of broken lines.
func (s *Store) load(taskID string) ([]Entry, int, error) {
	p, err := s.path(taskID)
	if err != nil {
		return nil, 0, err
	}
	f, err := os.Open(p)
	if errors.Is(err, fs.ErrNotExist) {
		return nil, 0, ErrNone
	}
	if err != nil {
		return nil, 0, err
	}
	defer f.Close()
	var entries []Entry
	broken := 0
	for r := bufio.NewReader(f); ; {
		line, err := r.ReadBytes('\n')
		if line = bytes.TrimSpace(line); len(line) > 0 {
			var e Entry
			if json.Unmarshal(line, &e) != nil || e.V != 1 {
				broken++
			} else {
				entries = append(entries, e)
			}
		}
		if err == io.EOF {
			return entries, broken, nil
		}
		if err != nil {
			return nil, 0, err
		}
	}
}

// Read returns the entries of a task and the number of lines that cannot be
// read. The secret filter runs again, for secrets that were stored later.
func (s *Store) Read(taskID string) ([]Entry, int, error) {
	s.mu.Lock()
	entries, broken, err := s.load(taskID)
	s.mu.Unlock()
	for i := range entries {
		e := &entries[i]
		for j := range e.Messages {
			e.Messages[j].Content = s.scrub(e.Messages[j].Content)
		}
		e.Text, e.Error = s.scrub(e.Text), s.scrub(e.Error)
	}
	return entries, broken, err
}

// Lines returns entries in the format of the files.
func Lines(entries []Entry) ([]byte, error) {
	var out []byte
	for _, e := range entries {
		line, err := encode(e)
		if err != nil {
			return nil, err
		}
		out = append(out, line...)
	}
	return out, nil
}

// Clean deletes the history of tasks whose last entry is older than keep, then
// the oldest ones until all files together have at most maxBytes. It never
// deletes an unfinished task.
func (s *Store) Clean(keep time.Duration, maxBytes int64, unfinished func(taskID string) bool) (int, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	dir, err := os.ReadDir(s.dir)
	if errors.Is(err, fs.ErrNotExist) {
		return 0, nil
	}
	if err != nil {
		return 0, err
	}
	var files []fs.FileInfo
	var total int64
	for _, d := range dir {
		info, err := d.Info()
		if err != nil || !info.Mode().IsRegular() || !strings.HasSuffix(d.Name(), suffix) {
			continue
		}
		files = append(files, info)
		total += info.Size()
	}
	sort.Slice(files, func(i, j int) bool { return files[i].ModTime().Before(files[j].ModTime()) })
	deleted := 0
	var firstErr error
	for _, f := range files {
		if time.Since(f.ModTime()) <= keep && total <= maxBytes {
			break // the rest is newer
		}
		if unfinished(strings.TrimSuffix(f.Name(), suffix)) {
			continue
		}
		if err := os.Remove(filepath.Join(s.dir, f.Name())); err != nil {
			if firstErr == nil {
				firstErr = err
			}
			continue
		}
		total -= f.Size()
		deleted++
	}
	return deleted, firstErr
}
