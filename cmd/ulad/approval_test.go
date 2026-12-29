package main

import "testing"

func TestRequiresApproval(t *testing.T) {
	cases := []struct {
		policy, tool string
		want         bool
	}{
		{"auto", "ula-pkg-install", false},
		{"auto", "ula-etc-patch", false},
		{"auto", "ula-pkg-local", true}, // arbitrary root scriptlets: always
		{"auto", "ula-kmod", true},      // kernel code: always
		{"tier_c_pkg", "ula-etc-patch", false},
		{"tier_c_pkg", "ula-pkg-install", true},
		{"tier_c_all", "ula-etc-patch", true},
		{"tier_c_all", "ula-cert-op", true},
		{"", "ula-etc-patch", true},        // unset -> tier_c_all
		{"bogus", "ula-fw-install", true},  // unknown -> tier_c_all
		{"tier_c_all", "ula-dmesg", false}, // Tier B never pauses
	}
	for _, c := range cases {
		d := &Daemon{prefs: map[string]string{"approval_policy": c.policy}}
		if got := d.requiresApproval(c.tool, nil); got != c.want {
			t.Errorf("policy=%q tool=%s: got %v, want %v", c.policy, c.tool, got, c.want)
		}
	}
	for _, policy := range []string{"auto", "tier_c_pkg", "tier_c_all"} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		if d.requiresApproval("ula-fsck", []string{"check", "/dev/sdb1"}) ||
			d.requiresApproval("ula-fsck", []string{"repair", "--uuid", "x", "--dry-run", "/dev/sdb1"}) {
			t.Errorf("policy=%q: a read-only ula-fsck asks", policy)
		}
		if !d.requiresApproval("ula-fsck", []string{"repair", "--uuid", "x", "/dev/sdb1"}) {
			t.Errorf("policy=%q: ula-fsck repair does not ask", policy)
		}
	}
	// Only mounting follows the policy; looking and unmounting never ask.
	for policy, want := range map[string]bool{"auto": false, "tier_c_pkg": false, "tier_c_all": true, "bogus": true} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		if got := d.requiresApproval("ula-mount-ctl", []string{"mount", "/dev/sdb1", "stick"}); got != want {
			t.Errorf("policy=%q: ula-mount-ctl mount asks=%v, want %v", policy, got, want)
		}
		for _, args := range [][]string{{"list"}, {"umount", "stick"}, {"mount", "--dry-run", "/dev/sdb1", "stick"}} {
			if d.requiresApproval("ula-mount-ctl", args) {
				t.Errorf("policy=%q: ula-mount-ctl %v asks", policy, args)
			}
		}
	}
	// ula-cert-op pubinfo is read-only; key generation follows the policy.
	for _, c := range []struct {
		policy string
		args   []string
		want   bool
	}{
		{"tier_c_all", []string{"pubinfo", "--type", "tls", "--name", "lab"}, false},
		{"tier_c_all", []string{"wireguard-gen", "--iface", "wg0"}, true},
		{"tier_c_pkg", []string{"wireguard-gen", "--iface", "wg0"}, false},
		{"auto", []string{"tls-selfsigned", "--name", "x", "--cn", "x.lan"}, false},
	} {
		d := &Daemon{prefs: map[string]string{"approval_policy": c.policy}}
		if got := d.requiresApproval("ula-cert-op", c.args); got != c.want {
			t.Errorf("policy=%q ula-cert-op %v: got %v, want %v", c.policy, c.args, got, c.want)
		}
	}
	// approvalReason: why a step waits (sent to the dashboard and the CLI).
	for _, c := range []struct {
		policy, tool string
		args         []string
		requested    bool
		want         string
	}{
		{"auto", "ula-pkg-local", []string{"install", "x"}, false, "always"},
		{"tier_c_all", "ula-fw-install", []string{"install", "x"}, false, "always"},
		{"auto", "ula-kmod", nil, false, "always"},
		{"tier_c_all", "ula-etc-patch", nil, false, "policy"},
		{"tier_c_pkg", "ula-pkg-install", nil, false, "policy"},
		{"auto", "ula-etc-patch", nil, true, "requested"},
		{"tier_c_all", "ula-pkg-local", []string{"inspect", "x"}, false, ""},
		{"tier_c_all", "ula-pkg-local", []string{"inspect", "x"}, true, "requested"},
		{"tier_c_all", "ula-dmesg", nil, false, ""},
	} {
		d := &Daemon{prefs: map[string]string{"approval_policy": c.policy}}
		if got := d.approvalReason(c.tool, c.args, c.requested); got != c.want {
			t.Errorf("policy=%q %s %v requested=%v: got %q, want %q", c.policy, c.tool, c.args, c.requested, got, c.want)
		}
	}
	// Installing packages always asks; checking never does.
	for _, policy := range []string{"auto", "tier_c_pkg", "tier_c_all"} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		if got := d.approvalReason("ula-pkg-install", []string{"install", "--", "jq"}, false); got != "always" {
			t.Errorf("policy=%q: install: %q, want always", policy, got)
		}
		for _, args := range [][]string{{"check", "--", "jq"}, {"install", "--dry-run", "--", "jq"}} {
			if d.requiresApproval("ula-pkg-install", args) {
				t.Errorf("policy=%q: %v must not ask", policy, args)
			}
		}
	}
	// Inspecting a local package changes nothing; installing it always asks.
	for _, policy := range []string{"auto", "tier_c_pkg", "tier_c_all"} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		for _, tool := range []string{"ula-pkg-local", "ula-fw-install"} {
			if d.requiresApproval(tool, []string{"inspect", "/home/ula/x"}) {
				t.Errorf("policy=%q: %s inspect should not need approval", policy, tool)
			}
			for _, sub := range []string{"install", "remove"} {
				if !d.requiresApproval(tool, []string{sub, "/home/ula/x"}) {
					t.Errorf("policy=%q: %s %s must need approval", policy, tool, sub)
				}
			}
		}
	}
}

// Only what the helper itself reads as --dry-run may skip the approval.
func TestDryRunAfterSeparatorAsks(t *testing.T) {
	many := []string{"install", "--"}
	for i := 0; i < 64; i++ {
		many = append(many, "jq")
	}
	for _, policy := range []string{"auto", "tier_c_pkg", "tier_c_all"} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		for _, args := range [][]string{{"install", "--", "--dry-run"}, {"install", "--", "jq", "--dry-run"}, append(many, "--dry-run")} {
			if got := d.approvalReason("ula-pkg-install", args, false); got != "always" {
				t.Errorf("policy=%q: %d arguments with --dry-run after --: %q, want always", policy, len(args), got)
			}
		}
	}
}
