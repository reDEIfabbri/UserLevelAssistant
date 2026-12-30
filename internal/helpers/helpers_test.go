package helpers

import (
	"encoding/json"
	"flag"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

// Every program in helpers/ has a row in its tier, and every row a program.
func TestTableMatchesSources(t *testing.T) {
	built := map[string]Tier{}
	for dir, tier := range map[string]Tier{"tier_a": A, "tier_b": B, "tier_c": C} {
		files, err := filepath.Glob("../../helpers/" + dir + "/*.c")
		if err != nil || len(files) == 0 {
			t.Fatalf("no helpers in %s (%v)", dir, err)
		}
		for _, f := range files {
			n := strings.TrimSuffix(filepath.Base(f), ".c")
			built[n] = tier
			if h, ok := Get(n); !ok {
				t.Errorf("%s: not in the table", n)
			} else if h.Tier != tier {
				t.Errorf("%s: tier %s in the table, but in %s", n, h.Tier, dir)
			}
		}
	}
	for _, h := range All() {
		if h.Tier != Daemon && built[h.Name] == "" {
			t.Errorf("%s: in the table, but not in helpers/", h.Name)
		}
	}
	if len(byName) != len(table) {
		t.Error("a helper is in the table twice")
	}
}

func TestRowsAreComplete(t *testing.T) {
	for _, h := range All() {
		if h.Tier == C && h.Ask == unset {
			t.Errorf("%s: a Tier C helper must say when it asks", h.Name)
		}
		if h.Tier != B && (h.Caps != "" || h.Group != "") {
			t.Errorf("%s: only Tier B has capabilities or a group", h.Name)
		}
		if h.Area == "" || h.Title == "" {
			t.Errorf("%s: no area or title", h.Name)
		}
		if h.WorkerDev && h.Tier != C {
			t.Errorf("%s: WorkerDev is for Tier C", h.Name)
		}
		for _, r := range h.Rules {
			if (r.Sub == "") == (r.Flag == "") || r.Ask == unset {
				t.Errorf("%s: bad rule %+v", h.Name, r)
			}
		}
	}
}

// The files that cannot read the table must agree with it.
func TestInstallerAndBrokerSet(t *testing.T) {
	data, err := os.ReadFile("../../scripts/install.sh")
	if err != nil {
		t.Fatal(err)
	}
	for _, h := range All() {
		root := regexp.MustCompile(`for tierc in [^;]*\b` + h.Name + `\b`).Match(data)
		if root != IsTierC(h.Name) {
			t.Errorf("%s: Tier C %v, but install.sh restricts it to root: %v", h.Name, IsTierC(h.Name), root)
		}
	}
}

func TestUnknownFailsSafe(t *testing.T) {
	if Known("ula-nope") || IsTierC("ula-nope") || WorkerRuns("ula-nope") || Replays("ula-nope", nil) {
		t.Error("an unknown tool is accepted")
	}
	if AskFor("ula-nope", nil) != Always {
		t.Error("an unknown tool does not ask")
	}
	for _, p := range []string{"", "bogus", "tier_c_all"} {
		if !AllPolicy.Under(p) || Never.Under(p) {
			t.Errorf("policy %q is not the strictest", p)
		}
	}
}

func TestWorkerRuns(t *testing.T) {
	for n, want := range map[string]bool{"ula-dmesg": true, "ula-see": true, "ula-etc-patch": true, "ula-pkg-local": false, "ula-kmod": false, "ula-fetch": false} {
		if WorkerRuns(n) != want {
			t.Errorf("WorkerRuns(%s) = %v", n, !want)
		}
	}
}

func TestReplays(t *testing.T) {
	for call, want := range map[string]bool{
		"ula-etc-patch --target x": true, "ula-etc-patch --diff --target x": false,
		"ula-etc-snapshot commit": true, "ula-etc-snapshot rollback x": false, "ula-etc-snapshot": false,
		"ula-kmod load x": true, "ula-kmod load --dry-run x": false,
		"ula-pkg-local install x": true, "ula-pkg-local inspect x": false,
		"ula-cert-op tls-csr": true, "ula-cert-op pubinfo": false,
		"ula-fs write": true, "ula-fs read": false, "ula-fs": false,
		"ula-svc restart x": true, "ula-fsck repair x": false, "ula-usb-ctl reset 1-2": false, "ula-power-thermal --governor x": false,
	} {
		f := strings.Fields(call)
		if Replays(f[0], f[1:]) != want {
			t.Errorf("Replays(%s) = %v", call, !want)
		}
	}
}

var update = flag.Bool("update", false, "rewrite testdata/catalog.golden.json")

// What the dashboard shows. After an intended change run with -update; the
// dashboard's mock daemon uses a copy of this file.
func TestDescribeGolden(t *testing.T) {
	got, err := json.MarshalIndent(Describe(), "", "  ")
	if err != nil {
		t.Fatal(err)
	}
	got = append(got, '\n')
	const file = "testdata/catalog.golden.json"
	if *update {
		if err := os.WriteFile(file, got, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	want, err := os.ReadFile(file)
	if err != nil {
		t.Fatal(err)
	}
	if string(got) != string(want) {
		t.Errorf("the catalog changed; if intended, run with -update. got:\n%s", got)
	}
}

// Every line shown to the operator must be what AskFor really decides.
func TestDescribeTellsTheTruth(t *testing.T) {
	c := Describe().Approval
	asks := func(call, policy string) bool {
		f := strings.Fields(call)
		return AskFor(f[0], f[1:]).Under(policy)
	}
	listed := map[string]bool{}
	for _, p := range Policies {
		for _, call := range c.Always {
			listed[strings.Fields(call)[0]] = true
			if !asks(call, p) {
				t.Errorf("%s: listed as always, but does not ask under %s", call, p)
			}
		}
		for _, call := range c.Never {
			if asks(call, p) {
				t.Errorf("%s: listed as never, but asks under %s", call, p)
			}
		}
		for _, q := range Policies {
			for _, call := range c.Policies[q] {
				listed[strings.Fields(call)[0]] = true
				want := false
				for _, x := range c.Policies[p] {
					want = want || x == call
				}
				if asks(call, p) != want {
					t.Errorf("%s under %s: asks %v, listed %v", call, p, !want, want)
				}
			}
		}
	}
	for _, h := range All() {
		max := AskFor(h.Name, nil)
		for _, r := range h.Rules {
			if r.Ask > max {
				max = r.Ask
			}
		}
		if (max > Never) != listed[h.Name] {
			t.Errorf("%s: can ask %v, listed %v", h.Name, max > Never, listed[h.Name])
		}
		// A default that asks more than every named action would stay hidden.
		if len(h.Rules) > 0 && max == AskFor(h.Name, nil) {
			named, top := false, false
			for _, r := range h.Rules {
				named = named || r.Ask > Never
				top = top || r.Ask == max
			}
			if named && !top {
				t.Errorf("%s: name the action that asks most", h.Name)
			}
		}
	}
}
