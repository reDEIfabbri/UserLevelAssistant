package main

import (
	"context"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"ula/internal/brain"
)

// scriptedBrain replays decisions and records what it was told before each.
type scriptedBrain struct {
	steps []brain.Decision
	saw   []string
}

func (b *scriptedBrain) Name() string { return "scripted" }
func (b *scriptedBrain) Decide(_ context.Context, r brain.Request) (brain.Decision, error) {
	b.saw = append(b.saw, r.LastOut)
	if n := len(b.saw); n <= len(b.steps) {
		return b.steps[n-1], nil
	}
	return brain.Decision{Done: true, Summary: "finished"}, nil
}

// A package that is not available is never offered to the operator; one that
// is comes with ulad's own report; a denial with a reason goes back to the AI,
// which is not allowed to ask the same again.
func TestPackageInstallAsksWithReportAndReasonedDenialContinues(t *testing.T) {
	dir := t.TempDir()
	lib := filepath.Join(dir, "libexec")
	if err := os.MkdirAll(lib, 0o755); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\necho \"$*\" >> " + dir + "/calls\n" +
		"case \"$*\" in 'check -- missing') echo PKG_UNAVAILABLE package=missing; exit 1;; 'check -- tool') echo 'PKG_PLAN new=1 disk=40.0MiB'; exit 0;; esac\nexit 0\n"
	if err := os.WriteFile(filepath.Join(lib, "ula-pkg-install"), []byte(fake), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: lib, EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	install := func(pkg string) brain.Decision {
		return brain.Decision{Tool: "ula-pkg-install", Args: []string{"install", "--", pkg}}
	}
	b := &scriptedBrain{steps: []brain.Decision{install("missing"), install("tool"), install("tool")}}
	d.brain = b
	d.prefs["approval_policy"] = "auto"
	d.prefs["backend"] = "scripted"

	snap, err := d.SubmitGoal("install a tool")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state string) (command string) {
		t.Helper()
		for i := 0; i < 500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state {
				return s.PendingCommand
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s", state)
		return ""
	}
	if cmd := wait("awaiting_approval"); !strings.HasPrefix(cmd, "ula-pkg-install install -- tool") || !strings.Contains(cmd, "disk=40.0MiB") {
		t.Fatalf("approval request: %q", cmd)
	}
	if err := d.ApproveTask(snap.ID, true, "because"); err == nil {
		t.Error("an approval with a reason was accepted")
	}
	if err := d.ApproveTask(snap.ID, false, "only 20 MB\n of quota left"); err != nil {
		t.Fatal(err)
	}
	wait("done")
	waitSaved(t, d, snap.ID)

	if len(b.saw) != 4 || !strings.Contains(b.saw[1], "PKG_UNAVAILABLE") {
		t.Fatalf("the AI saw %q", b.saw)
	}
	for _, i := range []int{2, 3} { // the denial, and the repeated request
		if !strings.Contains(b.saw[i], "OPERATOR_DENIED reason: only 20 MB of quota left") {
			t.Errorf("after step %d the AI saw %q", i, b.saw[i])
		}
	}
	calls, _ := os.ReadFile(filepath.Join(dir, "calls"))
	if strings.Contains(string(calls), "install") {
		t.Errorf("something was installed:\n%s", calls)
	}
}

// A repair is always asked, with the plan from ulad's own dry run; one the
// helper refuses is not asked at all.
func TestFsckRepairAsksWithPlan(t *testing.T) {
	dir := t.TempDir()
	lib := filepath.Join(dir, "libexec")
	if err := os.MkdirAll(lib, 0o755); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\necho \"$*\" >> " + dir + "/calls\n" +
		"case \"$*\" in *bad*) echo FSCK_IN_USE; exit 1;; *--dry-run*) echo 'UNDO none: too large';; *) echo 'state=clean';; esac\n"
	if err := os.WriteFile(filepath.Join(lib, "ula-fsck"), []byte(fake), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: lib, EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	repair := func(dev string) brain.Decision {
		return brain.Decision{Tool: "ula-fsck", Args: []string{"repair", "--uuid", "U", dev}}
	}
	b := &scriptedBrain{steps: []brain.Decision{repair("/dev/bad1"), repair("/dev/sdb1")}}
	d.brain = b
	d.prefs["approval_policy"] = "auto"
	d.prefs["backend"] = "scripted"
	snap, err := d.SubmitGoal("repair a disk")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state string) string {
		t.Helper()
		for i := 0; i < 500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state {
				return s.PendingCommand
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s", state)
		return ""
	}
	if cmd := wait("awaiting_approval"); !strings.HasPrefix(cmd, "ula-fsck repair --uuid U /dev/sdb1") || !strings.Contains(cmd, "UNDO none") {
		t.Fatalf("approval request: %q", cmd)
	}
	calls, _ := os.ReadFile(filepath.Join(dir, "calls"))
	if want := "repair --dry-run --uuid U /dev/bad1\nrepair --dry-run --uuid U /dev/sdb1\n"; string(calls) != want {
		t.Fatalf("before the approval: %q", calls)
	}
	if err := d.ApproveTask(snap.ID, true, ""); err != nil {
		t.Fatal(err)
	}
	wait("done")
	waitSaved(t, d, snap.ID)
	if len(b.saw) != 3 || !strings.Contains(b.saw[1], "FSCK_IN_USE") || !strings.Contains(b.saw[2], "state=clean") {
		t.Fatalf("the AI saw %q", b.saw)
	}
}

// Loading a module always asks, with the plan from ulad's own dry run; what the
// helper refuses, or what is already as wanted, is not asked at all.
func TestKmodAsksWithPlan(t *testing.T) {
	dir := t.TempDir()
	lib := filepath.Join(dir, "libexec")
	if err := os.MkdirAll(lib, 0o755); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\necho \"$*\" >> " + dir + "/calls\n" +
		"case \"$*\" in *ahci*) echo 'SECURITY_DENY: drives the disk sda'; exit 3;; *there*) echo 'KMOD_OK note=already_loaded';;" +
		" *--dry-run*) echo 'KMOD_PLAN action=reload'; echo 'WARN wlan0 (up)';; *) echo 'KMOD_OK action=reload';; esac\n"
	if err := os.WriteFile(filepath.Join(lib, "ula-kmod"), []byte(fake), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: lib, EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	b := &scriptedBrain{steps: []brain.Decision{
		{Tool: "ula-kmod", Args: []string{"unload", "ahci"}},
		{Tool: "ula-kmod", Args: []string{"load", "there"}},
		{Tool: "ula-kmod", Args: []string{"reload", "wifi", "power_save=0"}},
	}}
	d.brain = b
	d.prefs["approval_policy"] = "auto"
	d.prefs["backend"] = "scripted"
	snap, err := d.SubmitGoal("reload the wifi driver")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state string) string {
		t.Helper()
		for i := 0; i < 500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state {
				return s.PendingCommand
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s", state)
		return ""
	}
	if cmd := wait("awaiting_approval"); !strings.HasPrefix(cmd, "ula-kmod reload wifi power_save=0") || !strings.Contains(cmd, "WARN wlan0") {
		t.Fatalf("approval request: %q", cmd)
	}
	calls, _ := os.ReadFile(filepath.Join(dir, "calls"))
	if want := "unload --dry-run ahci\nload --dry-run there\nreload --dry-run wifi power_save=0\n"; string(calls) != want {
		t.Fatalf("before the approval: %q", calls)
	}
	if err := d.ApproveTask(snap.ID, true, ""); err != nil {
		t.Fatal(err)
	}
	wait("done")
	waitSaved(t, d, snap.ID)
	if len(b.saw) != 4 || !strings.Contains(b.saw[1], "SECURITY_DENY") || !strings.Contains(b.saw[2], "already_loaded") ||
		!strings.Contains(b.saw[3], "KMOD_OK action=reload") {
		t.Fatalf("the AI saw %q", b.saw)
	}
}

// waitSaved waits until ulad has written the finished task. The state is set to
// "done" before that, and t.TempDir() cannot be removed during the writes.
func waitSaved(t *testing.T, d *Daemon, id string) {
	t.Helper()
	d.mu.RLock()
	tr := d.tasks[id]
	d.mu.RUnlock()
	tr.mu.Lock()
	saved := tr.doneCh
	tr.mu.Unlock()
	select {
	case <-saved:
	case <-time.After(15 * time.Second):
		t.Fatal("the finished task was not saved")
	}
}

// ula-mount-ctl: a refused source is never asked, the approval request shows
// the plan, and unmounting runs at once.
func TestMountAsksWithPlan(t *testing.T) {
	dir := t.TempDir()
	lib := filepath.Join(dir, "libexec")
	if err := os.MkdirAll(lib, 0o755); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\necho \"$*\" >> " + dir + "/calls\n" +
		"case \"$*\" in *vda*) echo 'SECURITY_DENY: not a removable disk'; exit 3;;" +
		" *--dry-run*) echo 'MOUNT_PLAN src=/dev/sdb1 type=vfat';; *) echo \"MOUNT_OK $1\";; esac\n"
	if err := os.WriteFile(filepath.Join(lib, "ula-mount-ctl"), []byte(fake), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: lib, EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	b := &scriptedBrain{steps: []brain.Decision{
		{Tool: "ula-mount-ctl", Args: []string{"mount", "/dev/vda1", "root"}},
		{Tool: "ula-mount-ctl", Args: []string{"mount", "/dev/sdb1", "stick"}},
		{Tool: "ula-mount-ctl", Args: []string{"umount", "stick"}},
	}}
	d.brain = b
	d.prefs["approval_policy"] = "tier_c_all"
	d.prefs["backend"] = "scripted"
	snap, err := d.SubmitGoal("look at the usb stick")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state string) string {
		t.Helper()
		for i := 0; i < 500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state {
				return s.PendingCommand
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s", state)
		return ""
	}
	if cmd := wait("awaiting_approval"); !strings.HasPrefix(cmd, "ula-mount-ctl mount /dev/sdb1 stick") || !strings.Contains(cmd, "MOUNT_PLAN src=/dev/sdb1 type=vfat") {
		t.Fatalf("approval request: %q", cmd)
	}
	calls, _ := os.ReadFile(filepath.Join(dir, "calls"))
	if want := "mount --dry-run /dev/vda1 root\nmount --dry-run /dev/sdb1 stick\n"; string(calls) != want {
		t.Fatalf("before the approval: %q", calls)
	}
	if err := d.ApproveTask(snap.ID, true, ""); err != nil {
		t.Fatal(err)
	}
	wait("done")
	waitSaved(t, d, snap.ID)
	if len(b.saw) != 4 || !strings.Contains(b.saw[1], "SECURITY_DENY") || !strings.Contains(b.saw[2], "MOUNT_OK mount") ||
		!strings.Contains(b.saw[3], "MOUNT_OK umount") {
		t.Fatalf("the AI saw %q", b.saw)
	}
}

// ula-recover: the approval request shows the plan; what is refused or already
// finished is not asked, and neither are status and stop.
func TestRecoverAsksWithPlan(t *testing.T) {
	dir := t.TempDir()
	lib := filepath.Join(dir, "libexec")
	if err := os.MkdirAll(lib, 0o755); err != nil {
		t.Fatal(err)
	}
	fake := "#!/bin/sh\necho \"$*\" >> " + dir + "/calls\n" +
		"case \"$*\" in *vda*) echo 'RECOVER_IN_USE dev=/dev/vda'; exit 1;; *finished*) echo 'RECOVER name=finished state=finished';;" +
		" *--dry-run*) echo 'RECOVER_PLAN op=image dev=/dev/sdb model=X';; *) echo \"RECOVER $1\";; esac\n"
	if err := os.WriteFile(filepath.Join(lib, "ula-recover"), []byte(fake), 0o755); err != nil {
		t.Fatal(err)
	}
	d, err := newDaemon(DaemonConfig{RunDir: filepath.Join(dir, "run"), StateDir: filepath.Join(dir, "state"),
		LogDir: filepath.Join(dir, "log"), LibexecDir: lib, EtcRoot: filepath.Join(dir, "etc"), Backend: "demo", DisableWebAuth: true})
	if err != nil {
		t.Fatal(err)
	}
	d.brain = &scriptedBrain{steps: []brain.Decision{
		{Tool: "ula-recover", Args: []string{"status"}},
		{Tool: "ula-recover", Args: []string{"image", "/dev/vda", "sys"}},
		{Tool: "ula-recover", Args: []string{"image", "/dev/sdb", "finished"}},
		{Tool: "ula-recover", Args: []string{"image", "/dev/sdb", "old"}},
		{Tool: "ula-recover", Args: []string{"stop", "old"}},
	}}
	d.prefs["approval_policy"] = "auto"
	d.prefs["backend"] = "scripted"
	snap, err := d.SubmitGoal("rescue the data of a broken disk")
	if err != nil {
		t.Fatal(err)
	}
	wait := func(state string) string {
		t.Helper()
		for i := 0; i < 500; i++ {
			tr := d.tasks[snap.ID]
			tr.mu.Lock()
			s := tr.snap
			tr.mu.Unlock()
			if s.State == state {
				return s.PendingCommand
			}
			time.Sleep(10 * time.Millisecond)
		}
		t.Fatalf("task did not reach state %s", state)
		return ""
	}
	if cmd := wait("awaiting_approval"); !strings.HasPrefix(cmd, "ula-recover image /dev/sdb old") || !strings.Contains(cmd, "RECOVER_PLAN op=image dev=/dev/sdb") {
		t.Fatalf("approval request: %q", cmd)
	}
	calls, _ := os.ReadFile(filepath.Join(dir, "calls"))
	if want := "status\nimage --dry-run /dev/vda sys\nimage --dry-run /dev/sdb finished\nimage --dry-run /dev/sdb old\n"; string(calls) != want {
		t.Fatalf("before the approval: %q", calls)
	}
	if err := d.ApproveTask(snap.ID, true, ""); err != nil {
		t.Fatal(err)
	}
	wait("done")
	waitSaved(t, d, snap.ID)
	calls, _ = os.ReadFile(filepath.Join(dir, "calls"))
	if !strings.HasSuffix(string(calls), "image /dev/sdb old\nstop old\n") {
		t.Fatalf("after the approval: %q", calls)
	}
}
