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
	// Inspecting a local package changes nothing; installing it always asks.
	for _, policy := range []string{"auto", "tier_c_pkg", "tier_c_all"} {
		d := &Daemon{prefs: map[string]string{"approval_policy": policy}}
		if d.requiresApproval("ula-pkg-local", []string{"inspect", "/home/ula/x.deb"}) {
			t.Errorf("policy=%q: ula-pkg-local inspect should not need approval", policy)
		}
		if !d.requiresApproval("ula-pkg-local", []string{"install", "--sha256", "ab", "/home/ula/x.deb"}) {
			t.Errorf("policy=%q: ula-pkg-local install must need approval", policy)
		}
	}
}
