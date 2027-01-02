package helpers

import (
	"strings"
	"testing"
)

func TestReadOnly(t *testing.T) {
	for _, c := range []struct {
		call string
		want bool
	}{
		{"ula-journal --unit ssh.service --lines 50", true},
		{"ula-svc status ssh.service", true},
		{"ula-svc list --failed", true},
		{"ula-svc stop ssh.service", false},
		{"ula-svc stop list", false},
		{"ula-svc", false},
		{"ula-fs read /etc/hosts", true},
		{"ula-fs write /var/lib/ula/workspace/x y", false},
		{"ula-net-ctl wifi-scan wlan0", true},
		{"ula-net-ctl link-down eth0", false},
		{"ula-power-thermal --thermal", true},
		{"ula-power-thermal --thermal --governor performance", false},
		{"ula-power-thermal --governor performance", false},
		{"ula-time-ctl --step-to-floor", false},
		{"ula-usb-ctl list", true},
		{"ula-usb-ctl reset 1-1", false},
		{"ula-bt-ctl power hci0 off", false},
		{"ula-pkg-install check -- vim", false}, // harmless, but runs as root
		{"ula-etc-patch --diff", false},
		{"ula-fetch https://example.org/", false},
		{"ula-see --tree", false}, // the virtual desktop of other tasks
		{"ula-nonsense", false},
		{"/usr/local/libexec/ula/ula-journal --kernel", false},
	} {
		f := strings.Fields(c.call)
		if got := ReadOnly(f[0], f[1:]); got != c.want {
			t.Errorf("ReadOnly(%q) = %v", c.call, got)
		}
	}
}

// A call that reproduce.sh repeats changes something, and nothing that runs as
// root or asks the operator is offered.
func TestReadsAreNotChanges(t *testing.T) {
	for _, h := range All() {
		if len(h.Reads) == 0 {
			continue
		}
		if h.Tier != A && h.Tier != B {
			t.Errorf("%s: tier %s must not have Reads", h.Name, h.Tier)
		}
		if h.Reads[0] == "*" && (h.Replay != nil || len(h.Reads) != 1) {
			t.Errorf("%s: \"*\" for a helper that changes something", h.Name)
		}
		for _, r := range h.Reads {
			args := []string{strings.TrimSuffix(r, " *")}
			if h.Replay != nil && h.Replay.Subs != nil && Replays(h.Name, args) {
				t.Errorf("%s %s: read-only, but replayed", h.Name, r)
			}
			if AskFor(h.Name, args) != Never {
				t.Errorf("%s %s: read-only, but asks", h.Name, r)
			}
		}
	}
}
