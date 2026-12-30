package helpers

import "strings"

// Catalog is the table as the dashboard shows it (GET /api/helpers). All
// rules are worked out here: the dashboard prints them and has no copy.
type Catalog struct {
	Helpers  []Entry   `json:"helpers"` // in the order to show them
	Approval Approvals `json:"approval"`
}

// Entry describes one helper.
type Entry struct {
	Name      string `json:"name"`
	Tier      Tier   `json:"tier"`
	Area      string `json:"area"`
	Title     string `json:"title"`
	Privilege string `json:"privilege"`
	Replay    bool   `json:"replay"`              // reproduce.sh repeats its changes
	Installed *bool  `json:"installed,omitempty"` // missing: not known
}

// Approvals lists what waits for the operator, as "helper" or "helper action".
type Approvals struct {
	Always []string `json:"always"` // under every policy
	// Policies: what each approval_policy adds to Always.
	Policies map[string][]string `json:"policies"`
	Never    []string            `json:"never"` // exceptions that only look
}

// Policies are the known values of approval_policy, the strictest first.
var Policies = []string{"tier_c_all", "tier_c_pkg", "auto"}

// Privilege says in words how the helper gets its rights.
func (h Helper) Privilege() string {
	switch {
	case h.Tier == C:
		return "root, through ula-tierc-broker"
	case h.Tier == Daemon:
		return "run by ulad"
	case h.Group != "":
		return "group " + h.Group
	case strings.HasSuffix(h.Caps, "=p"):
		return strings.ReplaceAll(strings.TrimSuffix(h.Caps, "=p"), ",", ", ") + " (raised only when needed)"
	case h.Caps != "":
		return strings.ReplaceAll(strings.TrimSuffix(h.Caps, "=ep"), ",", ", ")
	case h.Tier == B:
		return "polkit rule"
	default:
		return "none"
	}
}

// Describe returns the table for the dashboard.
func Describe() Catalog {
	c := Catalog{Approval: Approvals{Always: []string{}, Policies: map[string][]string{}, Never: []string{}}}
	for _, p := range Policies {
		c.Approval.Policies[p] = []string{}
	}
	add := func(call string, a Ask) {
		if a == Always {
			c.Approval.Always = append(c.Approval.Always, call)
			return
		}
		for _, p := range Policies {
			if a.Under(p) {
				c.Approval.Policies[p] = append(c.Approval.Policies[p], call)
			}
		}
	}
	for _, h := range table {
		c.Helpers = append(c.Helpers, Entry{Name: h.Name, Tier: h.Tier, Area: h.Area, Title: h.Title, Privilege: h.Privilege(), Replay: h.Replay != nil})
		named := false
		for _, r := range h.Rules {
			call := h.Name + " " + r.Sub + r.Flag
			if r.Ask == Never {
				c.Approval.Never = append(c.Approval.Never, call)
			} else {
				add(call, r.Ask)
				named = true
			}
		}
		if a := AskFor(h.Name, nil); !named && a != Never {
			add(h.Name, a)
		}
	}
	return c
}
