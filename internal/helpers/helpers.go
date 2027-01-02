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
	Area  string // heading in the dashboard
	Title string // what it is for, in a few words
	Caps  string // file capabilities as install.sh sets them, sorted
	Group string // setgid group, with an ACL entry for ula

	Ask   Ask
	Rules []Rule // the first rule that fits wins over Ask

	Replay *Replay // nil: never

	Reads []string // calls that change nothing (reads.go); nil: none

	// WorkerDev: ula-worker also accepts this Tier C helper. It runs there
	// without privileges, for the fake /etc of tests and development.
	WorkerDev bool
}

// Areas, as shown to the operator.
const (
	work     = "Workspace and virtual desktop"
	kernel   = "Kernel, crashes and processes"
	services = "Services and logs"
	board    = "Board, buses, graphics and power"
	network  = "Network, sockets and firewall"
	storage  = "Disks and file systems"
	input    = "Input, real time and clock"
	root     = "Changes as root"
)

// The operator reads Rules too (Describe): name every action that asks, even
// where Ask alone would give the same answer.
var table = []Helper{
	{Name: "ula-see", Tier: A, Area: work, Title: "Sees the virtual desktop: text, windows, screenshots"},
	{Name: "ula-gui", Tier: A, Area: work, Title: "Mouse and keyboard on the virtual desktop", Replay: &Replay{}},
	{Name: "ula-launch", Tier: A, Area: work, Title: "Starts programs on the virtual desktop"},
	{Name: "ula-doc", Tier: A, Area: work, Title: "Reads man pages, package docs and wikis", Reads: []string{"*"}},
	{Name: "ula-slice", Tier: A, Area: work, Title: "Shows parts of long task logs", Reads: []string{"*"}},
	{Name: "ula-pkg-verify", Tier: A, Area: work, Title: "Installed files compared with the package database", Reads: []string{"*"}},
	{Name: "ula-sec-audit", Tier: A, Area: work, Title: "lynis security audit without root", Reads: []string{"*"}},
	{Name: "ula-stress", Tier: A, Area: work, Title: "Short memory and CPU checks"},
	{Name: "ula-aur", Tier: A, Area: work, Title: "Build an AUR package (without installing it)"},
	{Name: "ula-hw-probe", Tier: A, Area: work, Title: "Hardware and kernel overview", Reads: []string{"*"}},
	{Name: "ula-fs", Tier: A, Area: work, Title: "Files in the workspace",
		Replay: &Replay{Subs: []string{"mkdir", "write", "append", "cp", "mv", "rm", "symlink", "hardlink"}}, Reads: []string{"map *", "ls *", "find *", "stat *", "read *"}},

	{Name: "ula-dmesg", Tier: B, Area: kernel, Title: "Kernel messages", Caps: "cap_syslog=ep", Reads: []string{"*"}},
	{Name: "ula-pci-diag", Tier: B, Area: board, Title: "PCIe devices and links", Caps: "cap_sys_admin=ep", Reads: []string{"*"}},
	{Name: "ula-net-diag", Tier: B, Area: network, Title: "Ping, ARP, path MTU, DHCP test and LLDP", Caps: "cap_net_bind_service,cap_net_raw=ep", Reads: []string{"ifaces *", "status *", "sockets *", "ping *", "pmtud *", "arp *", "lldp *"}},
	{Name: "ula-net-ctl", Tier: B, Area: network, Title: "Links, Wi-Fi scan and network settings", Caps: "cap_net_admin=ep", Replay: &Replay{}, Reads: []string{"wifi-scan *", "ethtool-info *"}},
	{Name: "ula-sock-diag", Tier: B, Area: network, Title: "Which program owns a socket", Caps: "cap_dac_read_search,cap_sys_ptrace=ep", Reads: []string{"*"}},
	{Name: "ula-smart-diag", Tier: B, Area: storage, Title: "Disk health, read-only", Caps: "cap_dac_read_search,cap_sys_admin,cap_sys_rawio=ep", Reads: []string{"*"}},
	{Name: "ula-fs-diag", Tier: B, Area: storage, Title: "File system, RAID and LVM headers", Caps: "cap_dac_read_search=ep", Reads: []string{"*"}},
	{Name: "ula-proc-diag", Tier: B, Area: kernel, Title: "Processes: locks, hangs and pressure", Caps: "cap_dac_read_search,cap_sys_ptrace=p", Reads: []string{"*"}},
	{Name: "ula-dmi-acpi", Tier: B, Area: board, Title: "Board data, ACPI tables and events", Caps: "cap_dac_read_search=p", Reads: []string{"*"}},
	{Name: "ula-crash-irq-diag", Tier: B, Area: kernel, Title: "Kernel crashes, memory errors and interrupt storms", Caps: "cap_dac_read_search=p", Reads: []string{"*"}},
	{Name: "ula-power-thermal", Tier: B, Area: board, Title: "Temperatures, throttling and battery; governor, turbo and ASPM until reboot", Caps: "cap_dac_override=p", Reads: []string{"--thermal", "--battery"}},
	{Name: "ula-usb-ctl", Tier: B, Area: board, Title: "USB: reset, autosuspend and driver rebind", Caps: "cap_dac_override=p", Reads: []string{"list"}},
	{Name: "ula-bt-ctl", Tier: B, Area: board, Title: "Bluetooth: adapter state, restart, power and nearby devices", Caps: "cap_net_admin=p", Reads: []string{"info *"}},
	{Name: "ula-rt-test", Tier: B, Area: input, Title: "How late real-time threads wake up; nice and ioprio", Caps: "cap_sys_nice=p"},
	{Name: "ula-time-ctl", Tier: B, Area: input, Title: "Clock status; sets a clock that is behind forward to a trusted time", Caps: "cap_sys_time=p", Reads: []string{"--rtc-status"}},
	{Name: "ula-gpu-diag", Tier: B, Area: board, Title: "Graphics cards, monitors and stuck rings, never the screen", Caps: "cap_dac_read_search=p", Reads: []string{"*"}},
	{Name: "ula-av-diag", Tier: B, Area: input, Title: "Sound cards, mixer and cameras, without hearing or seeing anything", Caps: "cap_dac_read_search=p", Reads: []string{"*"}},
	{Name: "ula-input-diag", Tier: B, Area: input, Title: "What input devices can do, without seeing input", Group: "input", Reads: []string{"*"}},
	{Name: "ula-fw-diag", Tier: B, Area: network, Title: "Firewall rules and connections, read-only", Caps: "cap_net_admin=ep", Reads: []string{"*"}},
	{Name: "ula-journal", Tier: B, Area: services, Title: "System journal, filtered", Group: "systemd-journal", Reads: []string{"*"}},
	{Name: "ula-svc", Tier: B, Area: services, Title: "Starts, stops and restarts services", Replay: &Replay{}, Reads: []string{"list *", "status *"}}, // polkit
	{Name: "ula-uinput", Tier: B, Area: input, Title: "Virtual input device for the virtual desktop", Group: "ula-uinput"},

	// A rollback names a snapshot that exists only on the original machine.
	{Name: "ula-etc-snapshot", Tier: C, Area: root, Title: "Git history of /etc", Ask: Never, Replay: &Replay{Subs: []string{"commit"}}, WorkerDev: true},
	{Name: "ula-etc-patch", Tier: C, Area: root, Title: "Changes files in /etc, with a preview", Ask: AllPolicy, Replay: &Replay{Except: "--diff"}, WorkerDev: true},
	// Installing software always asks: only the operator knows about disk
	// quotas, licences or rules of the machine's owner.
	{Name: "ula-pkg-install", Tier: C, Area: root, Title: "Installs packages from the configured sources", Ask: PkgPolicy,
		Rules:  []Rule{{Flag: "--dry-run", Ask: Never}, {Sub: "check", Ask: Never}, {Sub: "install", Ask: Always}, {Sub: "update", Ask: PkgPolicy}},
		Replay: &Replay{}, WorkerDev: true},
	// Package scripts run as root.
	{Name: "ula-pkg-local", Tier: C, Area: root, Title: "Installs a local package file after inspecting it", Ask: Always, Rules: []Rule{{Sub: "inspect", Ask: Never}},
		Replay: &Replay{Subs: []string{"install"}}},
	// Firmware runs on devices that usually have DMA.
	{Name: "ula-fw-install", Tier: C, Area: root, Title: "Installs firmware files", Ask: Always, Rules: []Rule{{Sub: "inspect", Ask: Never}},
		Replay: &Replay{Subs: []string{"install"}}},
	// pubinfo reads public keys and fingerprints.
	{Name: "ula-cert-op", Tier: C, Area: root, Title: "Creates TLS, SSH and WireGuard keys; returns only public parts", Ask: AllPolicy, Rules: []Rule{{Sub: "pubinfo", Ask: Never}},
		Replay: &Replay{Subs: []string{"wireguard-gen", "tls-selfsigned", "tls-csr", "ssh-keygen"}}},
	// A repair can destroy data.
	{Name: "ula-fsck", Tier: C, Area: root, Title: "Checks and repairs ext, XFS and FAT", Ask: Always, Rules: []Rule{{Flag: "--dry-run", Ask: Never}, {Sub: "check", Ask: Never}, {Sub: "repair", Ask: Always}}},
	// Kernel code. A dry run asks too.
	{Name: "ula-kmod", Tier: C, Area: root, Title: "Loads and unloads installed kernel modules", Ask: Always, Replay: &Replay{Except: "--dry-run"}},
	// Read-only, only below /run/ula/mounts. Listing and unmounting expose nothing new.
	{Name: "ula-mount-ctl", Tier: C, Area: root, Title: "Mounts images and removable disks read-only", Ask: AllPolicy,
		Rules: []Rule{{Sub: "list", Ask: Never}, {Sub: "umount", Ask: Never}, {Flag: "--dry-run", Ask: Never}, {Sub: "mount", Ask: AllPolicy}}},
	// Reads a whole disk and stores it, with every private file on it.
	{Name: "ula-recover", Tier: C, Area: root, Title: "Copies a failing disk and finds files in the copy", Ask: Always,
		Rules: []Rule{{Flag: "--dry-run", Ask: Never}, {Sub: "status", Ask: Never}, {Sub: "stop", Ask: Never}, {Sub: "partitions", Ask: Never},
			{Sub: "image", Ask: Always}, {Sub: "retry", Ask: Always}, {Sub: "files", Ask: Always}}},

	// [fetch] decides what it may load; ask_unlisted can make it ask.
	{Name: "ula-fetch", Tier: Daemon, Area: work, Title: "Downloads files, within the [fetch] policy"},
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
