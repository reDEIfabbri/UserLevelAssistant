// Package helpers holds the facts about every helper program in one table:
// tier, installed privileges, when the operator is asked, and what
// reproduce.sh repeats. ulad, ula-worker, ula-tierc-broker, `ula doctor` and
// the replay code all read it, so that a fact is written down once.
package helpers

import "sort"

// Tier is the privilege tier of a helper (PRIVILEGE_TIERS.md).
type Tier string

const (
	A Tier = "A" // no privileges
	B Tier = "B" // file capabilities, a setgid group or D-Bus/polkit
	C Tier = "C" // root, run only by ula-tierc-broker for ulad
	// Daemon marks a tool that ulad runs itself; there is no program.
	Daemon Tier = "ulad"
)

// Ask says under which approval_policy a call waits for the operator. A
// higher value asks under more policies.
type Ask int

const (
	unset     Ask = iota // Tier C: Always, so that a forgotten rule asks; others: Never
	Never                // changes nothing, or is confined to what the AI may change
	AllPolicy            // tier_c_all (the default)
	PkgPolicy            // tier_c_all and tier_c_pkg
	Always               // every policy, including auto
)

// Rule is an exception to Helper.Ask for some calls. Exactly one of Sub (the
// first argument) and Flag (an option, see HasOption) is set.
type Rule struct {
	Sub, Flag string
	Ask       Ask
}

// Replay says which successful calls reproduce.sh repeats.
type Replay struct {
	Subs   []string // only these first arguments; nil: all
	Except string   // not with this flag
}

// Helper is one row of the table.
type Helper struct {
	Name  string
	Tier  Tier
	Caps  string // file capabilities as install.sh sets them, sorted
	Group string // setgid group, with an ACL entry for ula

	Ask   Ask
	Rules []Rule // the first rule that fits wins over Ask

	Replay *Replay // nil: never

	// WorkerDev: ula-worker also accepts this Tier C helper. It runs there
	// without privileges, for the fake /etc of tests and development.
	WorkerDev bool
}

var table = []Helper{
	{Name: "ula-see", Tier: A},
	{Name: "ula-gui", Tier: A, Replay: &Replay{}},
	{Name: "ula-launch", Tier: A},
	{Name: "ula-doc", Tier: A},
	{Name: "ula-slice", Tier: A},
	{Name: "ula-pkg-verify", Tier: A},
	{Name: "ula-sec-audit", Tier: A},
	{Name: "ula-hw-probe", Tier: A},
	{Name: "ula-fs", Tier: A,
		Replay: &Replay{Subs: []string{"mkdir", "write", "append", "cp", "mv", "rm", "symlink", "hardlink"}}},

	{Name: "ula-dmesg", Tier: B, Caps: "cap_syslog=ep"},
	{Name: "ula-pci-diag", Tier: B, Caps: "cap_sys_admin=ep"},
	{Name: "ula-net-diag", Tier: B, Caps: "cap_net_bind_service,cap_net_raw=ep"},
	{Name: "ula-net-ctl", Tier: B, Caps: "cap_net_admin=ep", Replay: &Replay{}},
	{Name: "ula-sock-diag", Tier: B, Caps: "cap_dac_read_search,cap_sys_ptrace=ep"},
	{Name: "ula-smart-diag", Tier: B, Caps: "cap_dac_read_search,cap_sys_admin,cap_sys_rawio=ep"},
	{Name: "ula-fs-diag", Tier: B, Caps: "cap_dac_read_search=ep"},
	{Name: "ula-proc-diag", Tier: B, Caps: "cap_dac_read_search,cap_sys_ptrace=p"},
	{Name: "ula-dmi-acpi", Tier: B, Caps: "cap_dac_read_search=p"},
	{Name: "ula-crash-irq-diag", Tier: B, Caps: "cap_dac_read_search=p"},
	{Name: "ula-power-thermal", Tier: B, Caps: "cap_dac_override=p"},
	{Name: "ula-usb-ctl", Tier: B, Caps: "cap_dac_override=p"},
	{Name: "ula-rt-test", Tier: B, Caps: "cap_sys_nice=p"},
	{Name: "ula-gpu-diag", Tier: B, Caps: "cap_dac_read_search=p"},
	{Name: "ula-input-diag", Tier: B, Group: "input"},
	{Name: "ula-fw-diag", Tier: B, Caps: "cap_net_admin=ep"},
	{Name: "ula-journal", Tier: B, Group: "systemd-journal"},
	{Name: "ula-svc", Tier: B, Replay: &Replay{}}, // polkit
	{Name: "ula-uinput", Tier: B, Group: "ula-uinput"},

	// A rollback names a snapshot that exists only on the original machine.
	{Name: "ula-etc-snapshot", Tier: C, Ask: Never, Replay: &Replay{Subs: []string{"commit"}}, WorkerDev: true},
	{Name: "ula-etc-patch", Tier: C, Ask: AllPolicy, Replay: &Replay{Except: "--diff"}, WorkerDev: true},
	// Installing software always asks: only the operator knows about disk
	// quotas, licences or rules of the machine's owner.
	{Name: "ula-pkg-install", Tier: C, Ask: PkgPolicy,
		Rules:  []Rule{{Flag: "--dry-run", Ask: Never}, {Sub: "check", Ask: Never}, {Sub: "install", Ask: Always}},
		Replay: &Replay{}, WorkerDev: true},
	// Package scripts run as root.
	{Name: "ula-pkg-local", Tier: C, Ask: Always, Rules: []Rule{{Sub: "inspect", Ask: Never}},
		Replay: &Replay{Subs: []string{"install"}}},
	// Firmware runs on devices that usually have DMA.
	{Name: "ula-fw-install", Tier: C, Ask: Always, Rules: []Rule{{Sub: "inspect", Ask: Never}},
		Replay: &Replay{Subs: []string{"install"}}},
	// pubinfo reads public keys and fingerprints.
	{Name: "ula-cert-op", Tier: C, Ask: AllPolicy, Rules: []Rule{{Sub: "pubinfo", Ask: Never}},
		Replay: &Replay{Subs: []string{"wireguard-gen", "tls-selfsigned", "tls-csr", "ssh-keygen"}}},
	// A repair can destroy data.
	{Name: "ula-fsck", Tier: C, Ask: Always, Rules: []Rule{{Flag: "--dry-run", Ask: Never}, {Sub: "check", Ask: Never}}},
	// Kernel code. A dry run asks too.
	{Name: "ula-kmod", Tier: C, Ask: Always, Replay: &Replay{Except: "--dry-run"}},
	// Read-only, only below /run/ula/mounts. Listing and unmounting expose nothing new.
	{Name: "ula-mount-ctl", Tier: C, Ask: AllPolicy,
		Rules: []Rule{{Sub: "list", Ask: Never}, {Sub: "umount", Ask: Never}, {Flag: "--dry-run", Ask: Never}}},

	// [fetch] decides what it may load; ask_unlisted can make it ask.
	{Name: "ula-fetch", Tier: Daemon},
}

var byName = func() map[string]Helper {
	m := make(map[string]Helper, len(table))
	for _, h := range table {
		m[h.Name] = h
	}
	return m
}()

// All returns every row, sorted by name.
func All() []Helper {
	out := append([]Helper(nil), table...)
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out
}

// Get returns the row of a helper; name is a bare name, not a path.
func Get(name string) (Helper, bool) {
	h, ok := byName[name]
	return h, ok
}

// Known reports whether the AI may name this tool at all.
func Known(name string) bool { _, ok := byName[name]; return ok }

// IsTierC reports whether a helper runs as root through ula-tierc-broker.
func IsTierC(name string) bool { return byName[name].Tier == C }

// WorkerRuns reports whether ula-worker accepts a job for this helper.
func WorkerRuns(name string) bool {
	h := byName[name]
	return h.Tier == A || h.Tier == B || h.WorkerDev
}

// AskFor says when a call waits for the operator. An unknown tool always asks.
func AskFor(name string, args []string) Ask {
	h, ok := byName[name]
	if !ok {
		return Always
	}
	for _, r := range h.Rules {
		if r.Flag != "" && HasOption(args, r.Flag) || r.Sub != "" && len(args) > 0 && args[0] == r.Sub {
			return r.Ask
		}
	}
	if h.Ask == unset {
		if h.Tier == C {
			return Always
		}
		return Never
	}
	return h.Ask
}

// Under reports whether a call waits under an approval_policy. An unknown or
// empty policy counts as tier_c_all, the strictest.
func (a Ask) Under(policy string) bool {
	switch policy {
	case "auto":
		return a >= Always
	case "tier_c_pkg":
		return a >= PkgPolicy
	default:
		return a >= AllPolicy
	}
}

// Replays reports whether reproduce.sh repeats a call that succeeded.
func Replays(name string, args []string) bool {
	r := byName[name].Replay
	if r == nil || r.Except != "" && has(args, r.Except) {
		return false
	}
	return r.Subs == nil || len(args) > 0 && has(r.Subs, args[0])
}

// HasOption reports whether a helper reads flag as an option: after "--" it is
// an operand, and the call must be treated as if the flag were not there.
func HasOption(args []string, flag string) bool {
	for _, a := range args {
		if a == "--" {
			return false
		}
		if a == flag {
			return true
		}
	}
	return false
}

func has(list []string, want string) bool {
	for _, s := range list {
		if s == want {
			return true
		}
	}
	return false
}
