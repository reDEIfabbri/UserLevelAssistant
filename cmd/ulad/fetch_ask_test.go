package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"ula/internal/brain"
	"ula/internal/fetch"
)

// With [fetch] ask_unlisted, a download from an unlisted host waits for the
// operator even with approval_policy = auto; without approval nothing is sent.
func TestFetchFromUnlistedHostAsks(t *testing.T) {
	dir := t.TempDir()
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: filepath.Join(dir, "libexec"), EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	// Names under .invalid never resolve, so an approved download fails in DNS.
	d.fetchPol = fetch.NewPolicy(fetch.Config{Mode: fetch.ModeAny, AskUnlisted: true, AllowedHosts: []string{"listed.invalid"}, AllowedPorts: []int{443}}, d.scrubber)
	get := func(url string) brain.Decision { return brain.Decision{Tool: "ula-fetch", Args: []string{url}} }
	b := &scriptedBrain{steps: []brain.Decision{
		get("https://listed.invalid/a.bin"), // does not ask
		get("ftp://other.invalid/a.bin"),    // refused, does not ask
		get("https://other.invalid/a.bin"),  // asks: denied
		get("https://third.invalid/b.bin"),  // asks: approved
	}}
	d.brain = b
	d.prefs["approval_policy"] = "auto"
	d.prefs["backend"] = "scripted"
	snap, err := d.SubmitGoal("get a file")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state, command string) {
		t.Helper()
		for i := 0; i < 1500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state && strings.HasPrefix(s.PendingCommand, command) {
				if command != "" && (s.ApprovalReason != "always" || !strings.Contains(s.PendingCommand, "FETCH_HOST ")) {
					t.Fatalf("approval request: %q %q", s.ApprovalReason, s.PendingCommand)
				}
				return
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s %q", state, command)
	}
	wait("awaiting_approval", "ula-fetch https://other.invalid/a.bin")
	if err := d.ApproveTask(snap.ID, false, "unknown site"); err != nil {
		t.Fatal(err)
	}
	wait("awaiting_approval", "ula-fetch https://third.invalid/b.bin")
	if err := d.ApproveTask(snap.ID, true, ""); err != nil {
		t.Fatal(err)
	}
	wait("done", "")
	waitSaved(t, d, snap.ID)
	for i, want := range []string{"FETCH_ERROR", "FETCH_DENY", "OPERATOR_DENIED reason: unknown site", "FETCH_ERROR"} {
		if !strings.Contains(b.saw[i+1], want) {
			t.Errorf("after step %d the AI saw %q, want %q", i+1, b.saw[i+1], want)
		}
	}
	if files, _ := os.ReadDir(filepath.Join(dir, "state", "workspace", "downloads")); len(files) != 0 {
		t.Errorf("files: %v", files)
	}
}
