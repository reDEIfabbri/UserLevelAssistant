package replay

import (
	"archive/tar"
	"bufio"
	"compress/gzip"
	"encoding/json"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"ula/internal/dlp"
)

func TestRecorderWritesScrubbedArtifactsAndReproduce(t *testing.T) {
	scrubber := dlp.NewScrubber()
	if err := scrubber.SetSecret("wifi_psk", "TopSecretWifiPass42"); err != nil {
		t.Fatal(err)
	}

	baseDir := t.TempDir()
	rec, err := NewRecorder(baseDir, "task-001", "configure wifi using TopSecretWifiPass42", scrubber)
	if err != nil {
		t.Fatalf("NewRecorder failed: %v", err)
	}

	if err := rec.RecordStep(AuditEntry{
		Step:     1,
		Event:    "tool_exec",
		Tool:     "ula-fs",
		Args:     []string{"ls", "/etc"},
		ExitCode: 0,
		Summary:  "read-only directory list",
	}); err != nil {
		t.Fatalf("RecordStep ula-fs ls failed: %v", err)
	}
	if err := rec.RecordStep(AuditEntry{
		Step:     2,
		Event:    "tool_exec",
		Tool:     "ula-fs",
		Args:     []string{"mkdir", "-p", "/home/ula/work/wifi"},
		ExitCode: 0,
		Summary:  "created workspace dir",
	}); err != nil {
		t.Fatalf("RecordStep ula-fs mkdir failed: %v", err)
	}
	if err := rec.RecordStep(AuditEntry{
		Step:     3,
		Event:    "tool_exec",
		Tool:     "ula-etc-patch",
		Args:     []string{"--target", "/etc/wpa_supplicant.conf", "--template", "patches/wifi.tmpl", "--mode", "0600"},
		ExitCode: 0,
		Summary:  "patched with TopSecretWifiPass42",
	}); err != nil {
		t.Fatalf("RecordStep failed: %v", err)
	}

	if _, err := rec.SavePatch("wifi.tmpl", "psk=\"TopSecretWifiPass42\"\n"); err != nil {
		t.Fatalf("SavePatch failed: %v", err)
	}
	if _, err := rec.WriteStepLog(1, "applied psk=TopSecretWifiPass42\n"); err != nil {
		t.Fatalf("WriteStepLog failed: %v", err)
	}
	scriptPath, err := rec.CompileReproduceScript()
	if err != nil {
		t.Fatalf("CompileReproduceScript failed: %v", err)
	}
	if err := rec.Close(); err != nil {
		t.Fatal(err)
	}

	// Verify none of the generated files leak the secret.
	for _, rel := range []string{"audit.jsonl", "session.log", "terminal.cast", "step-1.log", "reproduce.sh", "patches/wifi.tmpl"} {
		data, err := os.ReadFile(filepath.Join(rec.Dir(), rel))
		if err != nil {
			t.Fatalf("read %s failed: %v", rel, err)
		}
		if strings.Contains(string(data), "TopSecretWifiPass42") {
			t.Fatalf("secret leaked in %s:\n%s", rel, string(data))
		}
	}

	// Verify Asciinema v2 header & events.
	castFile, err := os.Open(filepath.Join(rec.Dir(), "terminal.cast"))
	if err != nil {
		t.Fatal(err)
	}
	defer castFile.Close()
	sc := bufio.NewScanner(castFile)
	if !sc.Scan() {
		t.Fatalf("empty terminal.cast")
	}
	var hdr map[string]any
	if err := json.Unmarshal(sc.Bytes(), &hdr); err != nil {
		t.Fatalf("invalid cast header: %v", err)
	}
	if int(hdr["version"].(float64)) != 2 {
		t.Fatalf("expected cast version 2, got %v", hdr["version"])
	}
	if !sc.Scan() {
		t.Fatalf("expected cast output events")
	}

	// Verify reproduce.sh exists with executable mode 0750, omits read-only ula-fs ls, and includes ula-fs mkdir.
	st, err := os.Stat(scriptPath)
	if err != nil {
		t.Fatal(err)
	}
	if st.Mode().Perm() != 0o750 {
		t.Fatalf("expected reproduce.sh mode 0750, got %#o", st.Mode().Perm())
	}
	repBytes, err := os.ReadFile(scriptPath)
	if err != nil {
		t.Fatal(err)
	}
	if strings.Contains(string(repBytes), "ula-fs' 'ls'") || strings.Contains(string(repBytes), `ula-fs" 'ls'`) {
		t.Fatalf("read-only ula-fs ls should not appear in reproduce.sh:\n%s", string(repBytes))
	}
	if !strings.Contains(string(repBytes), "ula-fs") || !strings.Contains(string(repBytes), "/home/ula/work/wifi") {
		t.Fatalf("expected mutating ula-fs mkdir in reproduce.sh:\n%s", string(repBytes))
	}

	// Verify tar.gz bundle export.
	bundlePath := filepath.Join(baseDir, "task-001.tar.gz")
	if err := ExportTarGz(rec.Dir(), bundlePath, scrubber); err != nil {
		t.Fatalf("ExportTarGz failed: %v", err)
	}
	f, err := os.Open(bundlePath)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	gz, err := gzip.NewReader(f)
	if err != nil {
		t.Fatal(err)
	}
	defer gz.Close()
	tr := tar.NewReader(gz)
	count := 0
	for {
		hdr, err := tr.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			t.Fatal(err)
		}
		count++
		if strings.HasSuffix(hdr.Name, "wifi.tmpl") {
			content, _ := io.ReadAll(tr)
			if !strings.Contains(string(content), "{{ULA_SECRET:wifi_psk}}") {
				t.Fatalf("expected scrubbed marker in bundle patch, got %s", string(content))
			}
		}
	}
	if count < 5 {
		t.Fatalf("expected >=5 files in support bundle, got %d", count)
	}
}

// Approval events name the pending tool, but only executed steps may be replayed.
func TestReproduceScriptSkipsApprovalEvents(t *testing.T) {
	rec, err := NewRecorder(t.TempDir(), "task-002", "patch wifi", dlp.NewScrubber())
	if err != nil {
		t.Fatal(err)
	}
	defer rec.Close()
	for _, ev := range []string{"approval_requested", "approval_granted", "tool_exec"} {
		if err := rec.RecordStep(AuditEntry{Step: 1, Event: ev, Tool: "ula-etc-patch", Args: []string{"--target", "/etc/wpa_supplicant.conf"}}); err != nil {
			t.Fatal(err)
		}
	}
	path, err := rec.CompileReproduceScript()
	if err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	if n := strings.Count(string(data), "run_step \""); n != 1 {
		t.Fatalf("expected exactly 1 replayed step, got %d:\n%s", n, data)
	}
}
