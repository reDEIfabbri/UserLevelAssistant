package context

import (
	"bytes"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

// The assistant only knows the helpers through the synopses in the prompt,
// and it acts on whatever a helper prints. These tests keep the two in step:
// every advertised alternative has an example below, every example is
// accepted by the built helper (no usage error, no "not implemented"), and
// no helper reports success for a subcommand it does not have.

// promptExamples maps each advertised tool to example invocations covering
// every alternative in its synopsis. "@dir" and "@file" are replaced by a
// temporary directory and file. run=false: Tier C or ulad-side tools that
// must not be executed from a unit test (coverage is still checked).
var promptExamples = map[string]struct {
	run      bool
	examples [][]string
}{
	"ula-see":    {true, [][]string{{"--tree"}, {"--widgets"}, {"--pane"}, {"--diff"}}},
	"ula-launch": {true, [][]string{{"list"}, {"--dry-run", "run", "xterm"}}},
	"ula-doc": {true, [][]string{
		{"man", "modprobe.d", "5", "--match", "options|blacklist"}, {"info", "coreutils", "--section", "2"},
		{"doc", "bash", "--lines", "1:20"}, {"search", "modprobe"},
		{"wiki", "arch", "PipeWire"}, {"wiki", "debian", "systemd"},
		{"wiki", "gentoo", "Kernel"}, {"wiki", "freebsd", "Handbook"},
		{"wiki", "debian-man", "sshd_config.5", "--match", "Port"},
	}},
	"ula-slice": {true, [][]string{{"step-1.log", "--lines", "1:2"}, {"step-1.log", "--grep", "kernel", "-C", "1"}}},
	"ula-fs": {true, [][]string{
		{"map", "--kv", "@dir"}, {"ls", "-l", "@dir"}, {"find", "@dir", "--name", "*.log"},
		{"stat", "@file"}, {"read", "@file", "--lines", "1:1"},
		{"mkdir", "-p", "@dir/new"}, {"write", "@dir/w.txt", "x"}, {"append", "@dir/w.txt", "y"},
		{"cp", "@dir/w.txt", "@dir/c.txt"}, {"mv", "@dir/c.txt", "@dir/m.txt"},
		{"symlink", "@dir/w.txt", "@dir/s"}, {"hardlink", "@dir/w.txt", "@dir/h"}, {"rm", "@dir/m.txt"},
	}},
	"ula-hw-probe":     {true, [][]string{{"--kv"}, {"--kernel-advisor"}, {"--pci"}, {"--summary"}}},
	"ula-etc-snapshot": {false, [][]string{{"commit", "--reason", "x"}, {"list"}, {"diff", "h"}, {"rollback", "h", "--file", "f"}}},
	"ula-etc-patch":    {false, [][]string{{"--target", "t", "--template", "f"}}},
	"ula-pkg-install":  {false, [][]string{{"update", "--dry-run"}, {"check", "--", "x"}, {"install", "--dry-run", "--", "x"}}},
	"ula-kmod":         {false, [][]string{{"load", "dummy", "numdummies=2"}, {"reload", "dummy", "numdummies=2"}, {"unload", "dummy"}}},
	"ula-recover": {false, [][]string{{"image", "/dev/sdb", "old"}, {"image", "--dry-run", "/dev/sdb", "old"}, {"retry", "/dev/sdb", "old"}, {"partitions", "old"},
		{"files", "old"}, {"files", "--dry-run", "--types", "jpg,pdf", "old"}, {"status", "old"}, {"status"}, {"stop", "old"}}},
	"ula-mount-ctl":  {false, [][]string{{"mount", "/dev/sdb1", "stick"}, {"umount", "stick"}, {"list"}}},
	"ula-aur":        {false, [][]string{{"plan", "hello"}, {"build", "hello"}}},
	"ula-pkg-local":  {false, [][]string{{"inspect", "/var/lib/ula/workspace/a.deb"}, {"install", "/var/lib/ula/workspace/a.deb"}}},
	"ula-fw-install": {false, [][]string{{"inspect", "--dest", "a.bin", "/tmp/ula-work/a.bin"}, {"install", "--dest", "a.bin", "/tmp/ula-work/a.bin"}, {"remove", "--dest", "a.bin"}}},
	"ula-cert-op": {false, [][]string{
		{"wireguard-gen", "--iface", "wg0"}, {"tls-selfsigned", "--name", "a", "--cn", "a.example", "--days", "30"}, {"tls-csr", "--name", "a", "--cn", "a.example"},
		{"ssh-keygen", "--name", "a", "--type", "ed25519"}, {"pubinfo", "--type", "wireguard", "--name", "wg0"}, {"pubinfo", "--type", "tls", "--name", "a"}, {"pubinfo", "--type", "ssh", "--name", "a"},
	}},
	"ula-fsck":  {false, [][]string{{"check", "/dev/sdb1"}, {"repair", "--uuid", "x", "--dry-run", "/dev/sdb1"}}},
	"ula-fetch": {false, [][]string{{"https://example.org/x"}}},
	"ula-gui": {true, [][]string{
		{"--dry-run", "click", "#1"}, {"--dry-run", "double-click", "#1"}, {"--dry-run", "right-click", "#1"},
		{"--dry-run", "hover", "#1"}, {"--dry-run", "move", "10", "10"}, {"--dry-run", "click", "10", "10"},
		{"--dry-run", "type", "abc"}, {"--dry-run", "key", "Mod+d"},
	}},
	"ula-uinput":   {true, [][]string{{"curve-move", "10", "10", "--dry-run"}, {"move", "1", "1", "--dry-run"}}},
	"ula-dmesg":    {true, [][]string{{"--level", "err,warn", "--tail", "5", "--input-file", "@file"}}},
	"ula-pci-diag": {true, [][]string{{"--all"}, {"--device", "0000:00:00.0", "--aspm"}, {"--device", "0000:00:00.0", "--aer"}}},
	"ula-net-diag": {true, [][]string{
		{"ifaces"}, {"sockets"}, {"ping", "-I", "lo", "--dry-run", "127.0.0.1"},
		// No such interface: exit 4 without cap_net_raw, 1 with it; never a real probe.
		{"arp", "nonexistent0", "192.0.2.1"}, {"dhcp-probe", "nonexistent0", "--timeout", "1"}, {"lldp", "nonexistent0", "--timeout", "5"},
		{"pmtud", "-I", "nonexistent0", "192.0.2.1"},
	}},
	// No such disk: exit 4 before anything is opened.
	"ula-smart-diag":     {true, [][]string{{"--device", "/dev/nvme9999", "--health", "--attributes", "--error-log"}}},
	"ula-proc-diag":      {true, [][]string{{"--holders", "/run/lock/ula-none"}, {"--locks", "/run/lock/ula-none"}, {"--dstate"}, {"--psi"}}},
	"ula-dmi-acpi":       {true, [][]string{{"--dmi", "--memory"}, {"--acpi-tables", "--list"}, {"--acpi-tables", "--summary", "FACP"}, {"--gpe", "--storms"}, {"--efi-vars", "--boot-order"}}},
	"ula-crash-irq-diag": {true, [][]string{{"--pstore", "--latest"}, {"--pstore", "--id", "dmesg-none-0"}, {"--edac"}, {"--irq", "0"}, {"--irq", "--storms"}}},
	"ula-power-thermal":  {true, [][]string{{"--thermal"}, {"--battery"}}},
	"ula-input-diag":     {true, [][]string{{"--list"}, {"--device", "/dev/input/event999", "--bits", "--props", "--abs"}}},
	"ula-gpu-diag":       {true, [][]string{{"--list"}, {"--card", "7", "--clocks"}, {"--card", "7", "--edid"}, {"--card", "7", "--hangcheck"}, {"--card", "7", "--framebuffer"}}},
	"ula-rt-test":        {true, [][]string{{"latency-probe", "--duration", "1", "--prio", "70", "--interval-us", "1000"}, {"renice", "2147483647", "5"}, {"ioprio", "2147483647", "be:4"}, {"ioprio", "2147483647", "idle"}}},
	// --step-forward is refused without a trusted time (exit 3): tests/c/time_ctl.c
	"ula-time-ctl": {true, [][]string{{"--rtc-status"}, {"--step-to-floor"}}},
	"ula-av-diag":  {true, [][]string{{"snd"}, {"snd", "--card", "31"}, {"mixer", "--card", "31"}, {"cam"}, {"cam", "--dev", "63"}}},
	"ula-bt-ctl":   {true, [][]string{{"info"}, {"info", "hci9"}, {"reset", "hci9"}, {"power", "hci9", "on"}, {"power", "hci9", "off"}, {"scan", "hci9"}, {"scan", "hci9", "--timeout", "5"}}},
	"ula-usb-ctl":  {true, [][]string{{"list"}, {"reset", "250-9"}, {"autosuspend", "250-9", "on"}, {"rebind", "250-9", "btusb"}}},
	// Slow (they read the whole system); run in tests/milestone1_helpers_test.sh.
	"ula-pkg-verify": {false, [][]string{{"--all"}, {"bash"}}},
	"ula-sec-audit":  {false, [][]string{{}}},
	"ula-stress":     {false, [][]string{{"memory", "--mib", "16"}, {"cpu", "--seconds", "2", "--first", "0"}}},
	"ula-fs-diag":    {true, [][]string{{"--probe", "/dev/sdzz99"}, {"--superblock", "/dev/mapper/nonexistent-lv"}, {"--raid"}, {"--lvm"}}},
	"ula-sock-diag":  {true, [][]string{{"--listen", "--tcp"}, {"--all", "--udp"}, {"--unix"}}},
	"ula-fw-diag":    {true, [][]string{{"--nft"}, {"--iptables", "--table", "filter"}, {"--conntrack-summary"}}},
	"ula-net-ctl":    {true, [][]string{{"link-up", "lo", "--dry-run"}, {"link-down", "nonexistent0", "--dry-run"}, {"ethtool-info", "lo"}, {"wifi-scan", "nonexistent0", "--dry-run"}}},
	"ula-journal":    {true, [][]string{{"--kernel", "--input-file", "@file"}, {"--unit", "NetworkManager", "--lines", "5", "--input-file", "@file"}}},
	"ula-svc": {true, [][]string{
		{"list", "--failed", "--dry-run"}, {"status", "cups.service", "--dry-run"}, {"start", "cups.service", "--dry-run"},
		{"stop", "cups.service", "--dry-run"}, {"restart", "cups.service", "--dry-run"},
		{"reload", "cups.service", "--dry-run"}, {"daemon-reload", "--dry-run"},
	}},
}

var synopsisLine = regexp.MustCompile(`(?m)^- (ula-[a-z-]+): (.*)$`)

// advertisedSynopses returns tool -> synopsis for the static and JIT catalogs.
func advertisedSynopses() map[string]string {
	text := BaseToolsCatalog
	for _, j := range jitCatalog {
		text += "\n" + j.line
	}
	out := map[string]string{}
	for _, m := range synopsisLine.FindAllStringSubmatch(text, -1) {
		out[m[1]] = m[2]
	}
	return out
}

var wordGroup = regexp.MustCompile(`\(([-a-z0-9]+(?:\|[-a-z0-9]+)+)\)`)
var bareWord = regexp.MustCompile(`^[a-z][a-z-]*$`)

// alternatives returns the subcommand/flag alternatives a synopsis offers:
// the words of every (a|b|c) group, and the leading bare word of every
// top-level "x ... | y ..." clause.
func alternatives(synopsis string) []string {
	norm := strings.ReplaceAll(synopsis, " | ", "|")
	var alts []string
	for _, m := range wordGroup.FindAllStringSubmatch(norm, -1) {
		alts = append(alts, strings.Split(m[1], "|")...)
	}
	depth := 0
	start := 0
	for i := 0; i <= len(synopsis); i++ {
		if i < len(synopsis) {
			switch synopsis[i] {
			case '(', '[', '<':
				depth++
			case ')', ']', '>':
				depth--
			}
		}
		if i == len(synopsis) || (depth == 0 && strings.HasPrefix(synopsis[i:], " | ")) {
			if f := strings.Fields(synopsis[start:i]); len(f) > 0 && bareWord.MatchString(f[0]) {
				alts = append(alts, f[0])
			}
			start = i + 3
		}
	}
	return alts
}

func TestPromptToolsHaveExamples(t *testing.T) {
	syn := advertisedSynopses()
	if len(syn) < 15 {
		t.Fatalf("parsed only %d synopses; did the catalog format change?", len(syn))
	}
	for tool, s := range syn {
		ex, ok := promptExamples[tool]
		if !ok {
			t.Errorf("%s is advertised but has no examples in promptExamples", tool)
			continue
		}
		used := map[string]bool{}
		for _, e := range ex.examples {
			for _, a := range e {
				used[a] = true
			}
		}
		for _, alt := range alternatives(s) {
			if !used[alt] {
				t.Errorf("%s: advertised %q is not covered by an example", tool, alt)
			}
		}
	}
	for tool := range promptExamples {
		if _, ok := syn[tool]; !ok {
			t.Errorf("%s has examples but is no longer advertised", tool)
		}
	}
}

func helperDir(t *testing.T) string {
	dir, err := filepath.Abs("../../build/libexec/ula")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(dir, "ula-see")); err != nil {
		t.Skip("helpers not built (run make build-helpers)")
	}
	return dir
}

func runHelper(t *testing.T, bin string, args []string, env []string) (string, int) {
	cmd := exec.Command(bin, args...)
	cmd.Env = env
	var out bytes.Buffer
	cmd.Stdout = &out
	cmd.Stderr = &out
	err := cmd.Run()
	var ee *exec.ExitError
	switch {
	case err == nil:
		return out.String(), 0
	case errors.As(err, &ee):
		return out.String(), ee.ExitCode()
	default:
		t.Fatalf("%s: %v", bin, err)
		return "", -1
	}
}

func fixtureEnv(t *testing.T) (env []string, dir, file string) {
	dir = t.TempDir()
	file = filepath.Join(dir, "step-1.log")
	log := "Dec 14 kernel: usb 1-1: new device\nDec 14 NetworkManager[1]: <info> up\n"
	if err := os.WriteFile(file, []byte(log), 0o644); err != nil {
		t.Fatal(err)
	}
	cache := filepath.Join(dir, "see-cache.txt")
	if err := os.WriteFile(cache, []byte(`WIDGET 1 Button "Apply" 680 260 150 34 0`+"\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	env = []string{
		"PATH=/usr/bin:/bin",
		"DISPLAY=:99",
		"ULA_SEE_CACHE=" + cache,
		"ULA_TMUX_PANE_FILE=" + filepath.Join(dir, "none"),
		"ULA_PANEL_EVENTS=" + filepath.Join(dir, "none"),
		"ULA_DOC_PROXY_SOCK=" + filepath.Join(dir, "none.sock"),
		"ULA_FS_WRITE_ROOT=" + dir,
		"ULA_TASK_DIR=" + dir,
	}
	return env, dir, file
}

// Every advertised invocation must be accepted. Exit 4 is fine when the
// environment lacks something (no display, no doc proxy), but not when the
// helper says the feature itself is missing.
func TestPromptExamplesAreAccepted(t *testing.T) {
	bin := helperDir(t)
	env, dir, file := fixtureEnv(t)
	for tool, ex := range promptExamples {
		if !ex.run {
			continue
		}
		for _, e := range ex.examples {
			args := make([]string, len(e))
			for i, a := range e {
				a = strings.ReplaceAll(a, "@dir", dir)
				args[i] = strings.ReplaceAll(a, "@file", file)
			}
			out, rc := runHelper(t, filepath.Join(bin, tool), args, env)
			if rc == 2 || rc == 3 || strings.Contains(out, "not implemented") {
				t.Errorf("%s %s: rc=%d\n%s", tool, strings.Join(e, " "), rc, out)
			}
		}
	}
}

// A helper must never answer an unknown subcommand with success.
func TestHelpersRejectUnknownSubcommands(t *testing.T) {
	bin := helperDir(t)
	env, _, _ := fixtureEnv(t)
	for tool, ex := range promptExamples {
		if !ex.run {
			continue
		}
		out, rc := runHelper(t, filepath.Join(bin, tool), []string{"frobnicate", "x", "y"}, env)
		if rc == 0 || strings.Contains(out, "_OK") {
			t.Errorf("%s frobnicate: rc=%d (want non-zero, no _OK)\n%s", tool, rc, out)
		}
	}
}

// The helpers for local packages, firmware and keys appear when a task needs
// them, and only then.
func TestRootHelpersAppearOnDemand(t *testing.T) {
	for _, c := range []struct{ goal, tool string }{
		{"build the rtl8821ce DKMS driver and install it", "ula-pkg-local"},
		{"install ./foo_1.0_amd64.deb", "ula-pkg-local"},
		{"install yay from the AUR", "ula-aur"},
		{"install yay from the AUR", "ula-pkg-local"},
		{"wifi: Direct firmware load for iwlwifi-cc-a0-77.ucode failed", "ula-fw-install"},
		{"set up nginx with a self-signed certificate", "ula-cert-op"},
		{"create a WireGuard tunnel to my server", "ula-cert-op"},
		{"my bluetooth headset does not connect", "ula-bt-ctl"},
		{"there is no sound from the speakers", "ula-av-diag"},
		{"the webcam is not found", "ula-av-diag"},
	} {
		if got := strings.Join(selectJITTools(PromptRequest{Goal: c.goal}), "\n"); !strings.Contains(got, "- "+c.tool+": ") {
			t.Errorf("%q does not show %s", c.goal, c.tool)
		}
	}
	got := strings.Join(selectJITTools(PromptRequest{Goal: "the volume keys do nothing"}), "\n")
	for _, tool := range []string{"ula-pkg-local", "ula-fw-install", "ula-cert-op"} {
		if strings.Contains(got, "- "+tool+": ") {
			t.Errorf("an unrelated goal shows %s", tool)
		}
	}
}
