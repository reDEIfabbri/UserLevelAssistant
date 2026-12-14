package main

import (
	"reflect"
	"strings"
	"testing"
)

var testSpecs = map[string]cmdSpec{
	"ask":     {"wait": false},
	"status":  {},
	"approve": {"deny": false},
	"export":  {"out": true},
}

func TestParseArgs(t *testing.T) {
	for _, c := range []struct {
		argv  string
		cmd   string
		json  bool
		sock  string
		flags map[string]string
		pos   []string
		err   string
	}{
		// Global options before or after the command (TODO: `ula status --json` was ignored).
		{argv: "--json status", cmd: "status", json: true},
		{argv: "status --json", cmd: "status", json: true},
		{argv: "status --sock /tmp/x.sock", cmd: "status", sock: "/tmp/x.sock"},
		{argv: "--sock=/tmp/y.sock status", cmd: "status", sock: "/tmp/y.sock"},
		// --wait after the goal no longer becomes part of the goal.
		{argv: "ask fix wifi --wait", cmd: "ask", flags: map[string]string{"wait": ""}, pos: []string{"fix", "wifi"}},
		{argv: "ask --wait fix wifi", cmd: "ask", flags: map[string]string{"wait": ""}, pos: []string{"fix", "wifi"}},
		// "--" keeps option-looking text literal.
		{argv: "ask -- explain --json", cmd: "ask", pos: []string{"explain", "--json"}},
		{argv: "ask --wait -- -x", cmd: "ask", flags: map[string]string{"wait": ""}, pos: []string{"-x"}},
		// Unknown options are errors, not goal text.
		{argv: "ask fix --wiat", err: "unknown option --wiat for 'ula ask'"},
		{argv: "status --verbose", err: "unknown option --verbose"},
		{argv: "--bogus status", err: "unknown option --bogus"},
		// Values.
		{argv: "export t-1 --out /var/log/ula/b.tgz", cmd: "export", flags: map[string]string{"out": "/var/log/ula/b.tgz"}, pos: []string{"t-1"}},
		{argv: "export --out=/a.tgz t-1 --json", cmd: "export", json: true, flags: map[string]string{"out": "/a.tgz"}, pos: []string{"t-1"}},
		{argv: "export t-1 --out", err: "--out needs a value"},
		{argv: "approve --deny=yes t-1", err: "--deny takes no value"},
		{argv: "approve t-1 --deny", cmd: "approve", flags: map[string]string{"deny": ""}, pos: []string{"t-1"}},
		// Commands that parse their own options get them untouched (globals still extracted).
		{argv: "secret set wifi_psk --stdin --json", cmd: "secret", json: true, pos: []string{"set", "wifi_psk", "--stdin"}},
		{argv: "auth login gh --device-url https://x/d --token-url https://x/t", cmd: "auth", pos: []string{"login", "gh", "--device-url", "https://x/d", "--token-url", "https://x/t"}},
	} {
		p, err := parseArgs(strings.Fields(c.argv), testSpecs)
		if c.err != "" {
			if err == nil || !strings.Contains(err.Error(), c.err) {
				t.Errorf("%q: err=%v, want %q", c.argv, err, c.err)
			}
			continue
		}
		if err != nil {
			t.Errorf("%q: unexpected error %v", c.argv, err)
			continue
		}
		if c.flags == nil {
			c.flags = map[string]string{}
		}
		if p.cmd != c.cmd || p.global.json != c.json || p.global.sock != c.sock ||
			!reflect.DeepEqual(p.flags, c.flags) || !reflect.DeepEqual(p.pos, c.pos) {
			t.Errorf("%q: got cmd=%q json=%v sock=%q flags=%v pos=%q", c.argv, p.cmd, p.global.json, p.global.sock, p.flags, p.pos)
		}
	}
}
