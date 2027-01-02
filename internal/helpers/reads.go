package helpers

import "strings"

// Read-only calls, for ULA Connect: an AI app outside ULA may make these and
// no others. "Never asks" is not enough for that, because helpers such as
// ula-svc and ula-net-ctl change things without asking.
//
// An entry of Helper.Reads is one of
//
//	"*"       every call; the helper cannot change anything
//	"list *"  "list" as the first argument, and any after it
//	"--x"     exactly this one argument
//
// Tier C never has entries: nothing that runs as root is offered.

// ReadOnly reports whether a call changes nothing on the computer.
func ReadOnly(name string, args []string) bool {
	h := byName[name]
	if h.Tier != A && h.Tier != B {
		return false
	}
	for _, r := range h.Reads {
		first, rest := strings.CutSuffix(r, " *")
		switch {
		case r == "*", rest && len(args) > 0 && args[0] == first, !rest && len(args) == 1 && args[0] == r:
			return true
		}
	}
	return false
}

// Readers returns the helpers with at least one read-only call, by name.
func Readers() []Helper {
	var out []Helper
	for _, h := range All() {
		if len(h.Reads) > 0 {
			out = append(out, h)
		}
	}
	return out
}
