package replay

import (
	"crypto/sha256"
	"encoding/hex"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"

	"ula/internal/dlp"
)

func sha256Hex(b []byte) string {
	s := sha256.Sum256(b)
	return hex.EncodeToString(s[:])
}

// replayFixture records a task with every kind of replayable step and
// returns the compiled script, a stub helper directory (each stub logs its
// argv) and the package bytes the task installed.
func replayFixture(t *testing.T) (script, libexec, log string, pkg []byte) {
	t.Helper()
	rec, err := NewRecorder(t.TempDir(), "task-rp", "replay fixture", dlp.NewScrubber())
	if err != nil {
		t.Fatal(err)
	}
	tmpl := []byte("network={\n  ssid=\"Home\"\n  psk=\"{{ULA_SECRET:wifi_psk}}\"\n}\n")
	tmplSHA := sha256Hex(tmpl)
	if err := os.WriteFile(filepath.Join(rec.Dir(), "patches", tmplSHA+".tmpl"), tmpl, 0o640); err != nil {
		t.Fatal(err)
	}
	pkg = []byte("not really a deb")
	pkgSHA := sha256Hex(pkg)
	steps := []AuditEntry{
		{Step: 1, Event: "tool_exec", Tool: "ula-etc-patch", ExitCode: 3, // failed: must not replay
			Args: []string{"--target", "/etc/wpa_supplicant.conf", "--template", "/home/ula/evil.tmpl", "--sha256", strings.Repeat("0", 64)}},
		{Step: 2, Event: "tool_exec", Tool: "ula-etc-patch", ExitCode: 0,
			Args: []string{"--target", "/etc/wpa_supplicant.conf", "--template", "/home/ula/wifi.tmpl", "--mode", "0600", "--sha256", tmplSHA}},
		{Step: 3, Event: "install_inspect", Tool: "ula-pkg-local",
			Args:    []string{"install", "--sha256", pkgSHA, "/var/lib/ula/workspace/downloads/hello_1.0_all.deb"},
			Summary: "PROVENANCE downloaded by ula-fetch from https://example.org/hello_1.0_all.deb at 2026-12-19T10:00:00Z | PACKAGE name=hello"},
		{Step: 3, Event: "tool_exec", Tool: "ula-pkg-local", ExitCode: 0,
			Args: []string{"install", "--sha256", pkgSHA, "/var/lib/ula/workspace/downloads/hello_1.0_all.deb"}},
		{Step: 4, Event: "tool_exec", Tool: "ula-cert-op", ExitCode: 0, Args: []string{"wireguard-gen", "--iface", "wg0", "--rotate"}},
		{Step: 5, Event: "tool_exec", Tool: "ula-cert-op", ExitCode: 0, Args: []string{"pubinfo", "--type", "wireguard", "--name", "wg0"}},
		{Step: 6, Event: "tool_exec", Tool: "ula-etc-snapshot", ExitCode: 0, Args: []string{"rollback", "abc123"}},
		{Step: 7, Event: "tool_exec", Tool: "ula-etc-snapshot", ExitCode: 0, Args: []string{"commit", "--reason", "x"}},
		{Step: 8, Event: "tool_exec", Tool: "ula-kmod", ExitCode: 0, Args: []string{"reload", "iwlwifi", "power_save=0"}},
		{Step: 9, Event: "tool_exec", Tool: "ula-kmod", ExitCode: 0, Args: []string{"load", "--dry-run", "dummy"}},
		// A look at a disk changes nothing, and the disk is not there elsewhere.
		{Step: 10, Event: "tool_exec", Tool: "ula-mount-ctl", ExitCode: 0, Args: []string{"mount", "/dev/sdb1", "stick"}},
	}
	for _, e := range steps {
		if err := rec.RecordStep(e); err != nil {
			t.Fatal(err)
		}
	}
	script, err = rec.CompileReproduceScript()
	if err != nil {
		t.Fatal(err)
	}
	_ = rec.Close()

	libexec = t.TempDir()
	log = filepath.Join(t.TempDir(), "calls.log")
	for _, h := range []string{"ula-etc-patch", "ula-pkg-local", "ula-cert-op", "ula-etc-snapshot", "ula-kmod"} {
		stub := "#!/bin/sh\nprintf '%s' \"" + h + "\" >> \"$CALL_LOG\"\nfor a in \"$@\"; do printf ' %s' \"$a\" >> \"$CALL_LOG\"; done\necho >> \"$CALL_LOG\"\n"
		if h == "ula-cert-op" {
			stub += "[ \"$1\" = pubinfo ] && echo \"CERT_INFO type=wireguard iface=wg0 key_present=${KEY_PRESENT:-no}\"\nexit 0\n"
		}
		if err := os.WriteFile(filepath.Join(libexec, h), []byte(stub), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	return script, libexec, log, pkg
}

func runReplay(t *testing.T, script, libexec, log string, env ...string) (string, int) {
	t.Helper()
	cmd := exec.Command("sh", script)
	cmd.Env = append(os.Environ(), "ULA_LIBEXEC="+libexec, "CALL_LOG="+log, "ULA_TEST_ETC_ROOT=x",
		"ULA_STAGE_DIR="+t.TempDir(), "ULA_INPUTS="+filepath.Join(t.TempDir(), "none"))
	cmd.Env = append(cmd.Env, env...)
	out, err := cmd.CombinedOutput()
	rc := 0
	if ee, ok := err.(*exec.ExitError); ok {
		rc = ee.ExitCode()
	} else if err != nil {
		t.Fatal(err)
	}
	return string(out), rc
}

func TestReproduceScriptContent(t *testing.T) {
	script, _, _, _ := replayFixture(t)
	data, _ := os.ReadFile(script)
	s := string(data)
	if out, err := exec.Command("sh", "-n", script).CombinedOutput(); err != nil {
		t.Fatalf("reproduce.sh syntax: %v\n%s", err, out)
	}
	for _, want := range []string{
		"Secrets needed on this machine (ula secret set + ula secret bind): wifi_psk",
		"these steps run root-only ULA helpers",
		"downloaded by ula-fetch from https://example.org/hello_1.0_all.deb",
		"'inputs/hello_1.0_all.deb'",
		"the replay never rotates",
		"'commit' '--reason' 'x'",
		"'reload' 'iwlwifi' 'power_save=0'",
	} {
		if !strings.Contains(s, want) {
			t.Errorf("reproduce.sh lacks %q:\n%s", want, s)
		}
	}
	for _, bad := range []string{"evil.tmpl", "'--rotate'", "'pubinfo' '--type' 'wireguard'", "abc123", "--dry-run' 'dummy"} {
		if strings.Contains(s, bad) {
			t.Errorf("reproduce.sh must not contain %q:\n%s", bad, s)
		}
	}
}

func TestReproduceScriptMissingInput(t *testing.T) {
	script, libexec, log, _ := replayFixture(t)
	out, rc := runReplay(t, script, libexec, log)
	if rc != 3 || !strings.Contains(out, "MISSING_INPUT step 3:") || !strings.Contains(out, "hello_1.0_all.deb (package) not found") ||
		!strings.Contains(out, "source on the original machine: downloaded by ula-fetch from https://example.org/hello_1.0_all.deb") {
		t.Fatalf("missing package should stop with a clear message, rc=%d:\n%s", rc, out)
	}
	calls, _ := os.ReadFile(log)
	if !strings.Contains(string(calls), "ula-etc-patch --target /etc/wpa_supplicant.conf --template ") ||
		strings.Contains(string(calls), "ula-pkg-local") || strings.Contains(string(calls), "ula-cert-op wireguard-gen") {
		t.Fatalf("expected only the etc-patch step before the stop:\n%s", calls)
	}

	_ = os.Remove(log)
	out, rc = runReplay(t, script, libexec, log, "ON_MISSING=skip", "KEY_PRESENT=yes")
	calls, _ = os.ReadFile(log)
	if rc != 0 || !strings.Contains(out, "step 3 skipped") || !strings.Contains(out, "wireguard key wg0 already present, skipped") ||
		strings.Contains(string(calls), "ula-pkg-local") || strings.Contains(string(calls), "wireguard-gen") ||
		!strings.Contains(string(calls), "ula-etc-snapshot commit --reason x") {
		t.Fatalf("ON_MISSING=skip run, rc=%d:\n%s\ncalls:\n%s", rc, out, calls)
	}
}

func TestReproduceScriptWithInputs(t *testing.T) {
	script, libexec, log, pkg := replayFixture(t)
	inputs := t.TempDir()
	if err := os.WriteFile(filepath.Join(inputs, "hello_1.0_all.deb"), pkg, 0o644); err != nil {
		t.Fatal(err)
	}
	out, rc := runReplay(t, script, libexec, log, "ULA_INPUTS="+inputs)
	calls, _ := os.ReadFile(log)
	c := string(calls)
	if rc != 0 || !strings.Contains(c, "ula-pkg-local install --sha256 "+sha256Hex(pkg)+" ") ||
		!strings.Contains(c, "/replay.") || !strings.Contains(c, "ula-cert-op wireguard-gen --iface wg0\n") {
		t.Fatalf("replay with inputs, rc=%d:\n%s\ncalls:\n%s", rc, out, c)
	}
	// The input is staged under its own name in a fresh 0700 mktemp directory.
	staged := ""
	for _, f := range strings.Fields(c) {
		if strings.HasSuffix(f, "/hello_1.0_all.deb") {
			staged = f
		}
	}
	if st, err := os.Lstat(filepath.Dir(staged)); staged == "" || err != nil || !st.IsDir() || st.Mode().Perm() != 0o700 {
		t.Fatalf("staging dir for %q: %v %v", staged, st, err)
	}

	// A different file under the recorded name is refused, not installed.
	_ = os.Remove(log)
	if err := os.WriteFile(filepath.Join(inputs, "hello_1.0_all.deb"), []byte("other"), 0o644); err != nil {
		t.Fatal(err)
	}
	out, rc = runReplay(t, script, libexec, log, "ULA_INPUTS="+inputs)
	calls, _ = os.ReadFile(log)
	if rc != 3 || !strings.Contains(out, "differs from the recorded file") || strings.Contains(string(calls), "ula-pkg-local") {
		t.Fatalf("a changed input must stop the replay, rc=%d:\n%s", rc, out)
	}
}
