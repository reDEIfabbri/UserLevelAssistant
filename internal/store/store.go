package store

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"sync"
	"time"

	ulactx "ula/internal/context"
	"ula/internal/dlp"
	"ula/internal/webui"
)

// TaskRecord captures durable task metadata, Turn-resume checkpoints, and Tier C rollback lineage.
type TaskRecord struct {
	Snapshot        webui.TaskSnapshot   `json:"snapshot"`
	History         []ulactx.TurnMessage `json:"history,omitempty"`
	LastTool        string               `json:"last_tool,omitempty"`
	LastExit        int                  `json:"last_exit,omitempty"`
	LastOut         string               `json:"last_out,omitempty"`
	GUIMode         bool                 `json:"gui_mode,omitempty"`
	NextStep        int                  `json:"next_step,omitempty"`
	QuotaPauses     int                  `json:"quota_pauses,omitempty"`
	PreSnapshotHash string               `json:"pre_snapshot_hash,omitempty"`
	PatchedFiles    []string             `json:"patched_files,omitempty"`
	// FirmwareFiles lists ula-fw-install --dest paths this task installed;
	// a trailing "+initramfs" marks installs that rebuilt the initramfs.
	FirmwareFiles []string   `json:"firmware_files,omitempty"`
	PausedUntil   *time.Time `json:"paused_until,omitempty"`
	UpdatedAt     time.Time  `json:"updated_at"`
}

// State is the serialized on-disk task queue and sequence index.
type State struct {
	Seq   int                    `json:"seq"`
	Order []string               `json:"order"`
	Tasks map[string]*TaskRecord `json:"tasks"`
}

// Store persists redacted daemon task state atomically to disk.
type Store struct {
	mu       sync.Mutex
	path     string
	scrubber *dlp.Scrubber
}

// New returns a persistent Store backed by path.
func New(path string, scrubber *dlp.Scrubber) *Store {
	if scrubber == nil {
		scrubber = dlp.NewScrubber()
	}
	return &Store{
		path:     path,
		scrubber: scrubber,
	}
}

// Load reads persisted state from disk, returning an empty initialized State if missing.
func (s *Store) Load() (*State, error) {
	s.mu.Lock()
	defer s.mu.Unlock()

	data, err := os.ReadFile(s.path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return &State{Tasks: make(map[string]*TaskRecord)}, nil
		}
		return nil, fmt.Errorf("read store %s: %w", s.path, err)
	}
	if len(data) == 0 {
		return &State{Tasks: make(map[string]*TaskRecord)}, nil
	}
	var st State
	if err := json.Unmarshal(data, &st); err != nil {
		return nil, fmt.Errorf("parse store %s: %w", s.path, err)
	}
	if st.Tasks == nil {
		st.Tasks = make(map[string]*TaskRecord)
	}
	return &st, nil
}

// Save scrubs all fields through DLP and writes state atomically (0640).
func (s *Store) Save(st *State) error {
	if st == nil {
		return errors.New("nil state")
	}
	s.mu.Lock()
	defer s.mu.Unlock()

	clean := s.scrubState(st)
	raw, err := json.MarshalIndent(clean, "", "  ")
	if err != nil {
		return fmt.Errorf("marshal store: %w", err)
	}
	raw = s.scrubber.ScrubBytes(raw)
	raw = append(raw, '\n')

	dir := filepath.Dir(s.path)
	if err := os.MkdirAll(dir, 0o750); err != nil {
		return err
	}
	tmp, err := os.CreateTemp(dir, ".state-*.json")
	if err != nil {
		return err
	}
	tmpPath := tmp.Name()
	if err := tmp.Chmod(0o640); err != nil {
		tmp.Close()
		os.Remove(tmpPath)
		return err
	}
	if _, err := tmp.Write(raw); err != nil {
		tmp.Close()
		os.Remove(tmpPath)
		return err
	}
	if err := tmp.Sync(); err != nil {
		tmp.Close()
		os.Remove(tmpPath)
		return err
	}
	if err := tmp.Close(); err != nil {
		os.Remove(tmpPath)
		return err
	}
	if err := os.Rename(tmpPath, s.path); err != nil {
		os.Remove(tmpPath)
		return err
	}
	return os.Chmod(s.path, 0o640)
}

func (s *Store) scrubState(in *State) *State {
	out := &State{
		Seq:   in.Seq,
		Order: append([]string(nil), in.Order...),
		Tasks: make(map[string]*TaskRecord, len(in.Tasks)),
	}
	for id, rec := range in.Tasks {
		if rec == nil {
			continue
		}
		cp := *rec
		cp.Snapshot.Goal = s.scrubber.Scrub(rec.Snapshot.Goal)
		cp.Snapshot.Summary = s.scrubber.Scrub(rec.Snapshot.Summary)
		cp.Snapshot.PendingCommand = s.scrubber.Scrub(rec.Snapshot.PendingCommand)
		cp.LastOut = s.scrubber.Scrub(rec.LastOut)
		if len(rec.PatchedFiles) > 0 {
			cp.PatchedFiles = append([]string(nil), rec.PatchedFiles...)
		}
		if len(rec.FirmwareFiles) > 0 {
			cp.FirmwareFiles = append([]string(nil), rec.FirmwareFiles...)
		}
		if len(rec.History) > 0 {
			cp.History = make([]ulactx.TurnMessage, len(rec.History))
			for i, h := range rec.History {
				h.Output = s.scrubber.Scrub(h.Output)
				h.Summary = s.scrubber.Scrub(h.Summary)
				cp.History[i] = h
			}
		}
		if rec.PausedUntil != nil {
			tu := *rec.PausedUntil
			cp.PausedUntil = &tu
		}
		out.Tasks[id] = &cp
	}
	return out
}

// RecoverState reconciles reloaded tasks after a daemon restart/crash:
// - terminal tasks remain untouched
// - paused_quota tasks are returned in resumableQuota so wakeup timers can be re-armed
// - in-flight queued/running/awaiting_approval tasks transition safely to "interrupted"
func RecoverState(st *State, now time.Time) (resumableQuota []string) {
	if st == nil || len(st.Tasks) == 0 {
		return nil
	}
	ordered := st.Order
	if len(ordered) == 0 {
		for id := range st.Tasks {
			ordered = append(ordered, id)
		}
	}
	for _, id := range ordered {
		rec, ok := st.Tasks[id]
		if !ok || rec == nil {
			continue
		}
		if ((rec.PreSnapshotHash != "" && len(rec.PatchedFiles) > 0) || len(rec.FirmwareFiles) > 0) && rec.Snapshot.State != "rolled_back" {
			rec.Snapshot.CanRollback = true
		}
		switch rec.Snapshot.State {
		case "done", "failed", "denied", "rolled_back", "interrupted":
			continue
		case "paused_quota":
			if rec.NextStep <= 0 {
				rec.NextStep = rec.Snapshot.Step
				if rec.NextStep <= 0 {
					rec.NextStep = 1
				}
			}
			resumableQuota = append(resumableQuota, id)
		case "queued", "running", "awaiting_approval", "":
			prev := rec.Snapshot.State
			rec.Snapshot.State = "interrupted"
			rec.Snapshot.PendingApproval = false
			rec.Snapshot.PendingCommand = ""
			rec.Snapshot.PendingTool = ""
			rec.Snapshot.ApprovalReason = ""
			rec.Snapshot.Summary = fmt.Sprintf("Interrupted across daemon restart (was %s at step %d on %s)", prev, rec.Snapshot.Step, now.UTC().Format(time.RFC3339))
			rec.UpdatedAt = now
		}
	}
	return resumableQuota
}
