package main

import (
	"context"
	"errors"
	"fmt"
	"io/fs"
	"log"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"

	"ula/internal/history"
	"ula/internal/settings"
	"ula/internal/webui"
)

// loadHistoryConfig reads [history]. What cannot be read stops ulad: an audit
// record must not be off without anybody noticing.
func loadHistoryConfig(path string) (settings.History, error) {
	var data []byte
	if path != "" {
		var err error
		if data, err = os.ReadFile(path); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return settings.History{}, err
		}
	}
	h, err := settings.ParseHistory(string(data))
	if err != nil {
		return h, fmt.Errorf("%s: %w", path, err)
	}
	return h, nil
}

// promptRecorder returns nil if the history is off.
func (d *Daemon) promptRecorder(taskID string, step int) history.Recorder {
	if !d.histCfg.Prompts {
		return nil
	}
	return d.hist.Recorder(taskID, step)
}

// taskUnfinished reports whether a task may still get history entries.
func (d *Daemon) taskUnfinished(id string) bool {
	d.mu.RLock()
	tr := d.tasks[id]
	d.mu.RUnlock()
	if tr == nil {
		return false
	}
	tr.mu.Lock()
	defer tr.mu.Unlock()
	switch tr.snap.State {
	case "done", "failed", "denied", "rolled_back", "interrupted":
		return false
	}
	return true
}

// cleanHistory deletes old prompt history now and once a day, also while the
// history is off.
func (d *Daemon) cleanHistory(ctx context.Context) {
	if d.histCfg.Prompts {
		log.Printf("prompt history is on: keeping prompts and answers for %d days, at most %d MB", d.histCfg.KeepDays, d.histCfg.MaxMB)
	} else {
		log.Printf("prompt history is off")
	}
	tick := time.NewTicker(24 * time.Hour)
	defer tick.Stop()
	for {
		n, err := d.hist.Clean(time.Duration(d.histCfg.KeepDays)*24*time.Hour, int64(d.histCfg.MaxMB)<<20, d.taskUnfinished)
		if n > 0 {
			log.Printf("prompt history: deleted %d old tasks", n)
		}
		if err != nil {
			log.Printf("prompt history: cannot clean up: %v", err)
		}
		select {
		case <-ctx.Done():
			return
		case <-tick.C:
		}
	}
}

// handleOpPrompts returns the prompt history of a task to the operator CLI.
func (d *Daemon) handleOpPrompts(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed (GET /v1/prompts?task_id=…)", http.StatusMethodNotAllowed)
		return
	}
	id := filepath.Base(strings.TrimSpace(r.URL.Query().Get("task_id")))
	entries, broken, err := d.hist.Read(id)
	if err != nil {
		d.historyError(w, id, err)
		return
	}
	writeScrubbedJSON(w, http.StatusOK, webui.PromptHistory{Entries: entries, Broken: broken}, d.scrubber)
}

func (d *Daemon) historyError(w http.ResponseWriter, id string, err error) {
	code, msg := http.StatusInternalServerError, err.Error()
	if errors.Is(err, history.ErrNone) {
		code, msg = http.StatusNotFound, fmt.Sprintf("there is no prompt history of task %q", id)
		if !d.histCfg.Prompts {
			msg += "; recording is off, see [history] in ula-config(5)"
		}
	}
	http.Error(w, d.scrubber.Scrub(msg), code)
}
