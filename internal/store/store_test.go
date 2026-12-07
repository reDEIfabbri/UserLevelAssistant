package store

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	ulactx "ula/internal/context"
	"ula/internal/dlp"
	"ula/internal/webui"
)

func TestStoreSaveLoadScrubsSecretsAndRecovers(t *testing.T) {
	dir := t.TempDir()
	stateFile := filepath.Join(dir, "tasks", "state.json")

	scrubber := dlp.NewScrubber()
	if err := scrubber.SetSecret("wifi_psk", "UltraSecretVault99!"); err != nil {
		t.Fatalf("SetSecret failed: %v", err)
	}

	stMgr := New(stateFile, scrubber)
	now := time.Now().UTC().Truncate(time.Second)
	resumeAt := now.Add(30 * time.Second)

	orig := &State{
		Seq:   3,
		Order: []string{"task-0001-aa11", "task-0002-bb22", "task-0003-cc33"},
		Tasks: map[string]*TaskRecord{
			"task-0001-aa11": {
				Snapshot: webui.TaskSnapshot{
					ID:          "task-0001-aa11",
					Goal:        "patch with UltraSecretVault99!",
					State:       "done",
					Step:        2,
					Summary:     "patched cleanly",
					ArtifactDir: "/var/log/ula/tasks/task-0001-aa11",
				},
				PreSnapshotHash: "abc1234",
				PatchedFiles:    []string{"wpa_supplicant.conf"},
				UpdatedAt:       now,
			},
			"task-0002-bb22": {
				Snapshot: webui.TaskSnapshot{
					ID:          "task-0002-bb22",
					Goal:        "quota wait goal",
					State:       "paused_quota",
					Step:        2,
					PausedUntil: resumeAt.Format(time.RFC3339),
				},
				NextStep:    2,
				PausedUntil: &resumeAt,
				History: []ulactx.TurnMessage{
					{Step: 1, Action: "ula-hw-probe", Output: "leaked UltraSecretVault99!", Summary: "ok"},
				},
				UpdatedAt: now,
			},
			"task-0003-cc33": {
				Snapshot: webui.TaskSnapshot{
					ID:              "task-0003-cc33",
					Goal:            "install pipewire",
					State:           "awaiting_approval",
					Step:            2,
					PendingApproval: true,
					PendingCommand:  "ula-pkg-install install -- pipewire",
				},
				UpdatedAt: now,
			},
		},
	}

	if err := stMgr.Save(orig); err != nil {
		t.Fatalf("Save failed: %v", err)
	}
	rawBytes, err := os.ReadFile(stateFile)
	if err != nil {
		t.Fatalf("read saved state failed: %v", err)
	}
	if strings.Contains(string(rawBytes), "UltraSecretVault99!") {
		t.Fatalf("plaintext secret leaked to %s: %s", stateFile, string(rawBytes))
	}

	loaded, err := stMgr.Load()
	if err != nil {
		t.Fatalf("Load failed: %v", err)
	}
	if loaded.Seq != 3 || len(loaded.Tasks) != 3 {
		t.Fatalf("unexpected loaded metadata: seq=%d len=%d", loaded.Seq, len(loaded.Tasks))
	}

	resumable := RecoverState(loaded, now)
	if len(resumable) != 1 || resumable[0] != "task-0002-bb22" {
		t.Fatalf("expected [task-0002-bb22] resumable quota task, got %v", resumable)
	}
	if !loaded.Tasks["task-0001-aa11"].Snapshot.CanRollback {
		t.Fatalf("expected done task with PreSnapshotHash+PatchedFiles to keep CanRollback=true")
	}
	t3 := loaded.Tasks["task-0003-cc33"]
	if t3.Snapshot.State != "interrupted" || t3.Snapshot.PendingApproval {
		t.Fatalf("expected orphaned awaiting_approval task to recover as interrupted, got %+v", t3.Snapshot)
	}
}
