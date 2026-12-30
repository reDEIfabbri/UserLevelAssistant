package helpers

import (
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"testing"
)

// Some files cannot read the table: the installer, the Dockerfile, the
// Makefile, the shell tests and the documents. These tests compare their
// copies with it.

func read(t *testing.T, file string) string {
	t.Helper()
	data, err := os.ReadFile("../../" + file)
	if err != nil {
		t.Fatal(err)
	}
	return string(data)
}

var helperName = regexp.MustCompile(`\bula-[a-z]+(?:-[a-z]+)*\b`)

func names(tiers ...Tier) []string {
	var out []string
	for _, h := range All() {
		for _, t := range tiers {
			if h.Tier == t {
				out = append(out, h.Name)
			}
		}
	}
	return out
}

// planned are the helpers with a specification and no program.
func planned(t *testing.T) []string {
	t.Helper()
	files, _ := filepath.Glob("../../plans/specs/0[123]_tier_*/ula-*.md")
	if len(files) < len(names(A, B, C)) {
		t.Fatalf("only %d helper specifications", len(files))
	}
	var out []string
	for _, f := range files {
		if n := strings.TrimSuffix(filepath.Base(f), ".md"); !Known(n) {
			out = append(out, n)
		}
	}
	return out
}

func same(t *testing.T, what string, got, want []string) {
	t.Helper()
	got, want = append([]string{}, got...), append([]string{}, want...)
	sort.Strings(got)
	sort.Strings(want)
	if strings.Join(got, " ") != strings.Join(want, " ") {
		t.Errorf("%s:\n  has  %v\n  want %v", what, got, want)
	}
}

// section returns the text matched by the first group of pattern.
func section(t *testing.T, file, text, pattern string) string {
	t.Helper()
	m := regexp.MustCompile(pattern).FindStringSubmatch(text)
	if m == nil {
		t.Fatalf("%s: %s not found; adapt this test", file, pattern)
	}
	return m[1]
}

func normCaps(caps string) string {
	list, set, _ := strings.Cut(caps, "=")
	parts := strings.Split(list, ",")
	sort.Strings(parts)
	return strings.Join(parts, ",") + "=" + set
}

// grants compares every setcap, chgrp, setgid mode and ACL in text with the table.
func grants(t *testing.T, what, text string, groups bool) {
	t.Helper()
	caps, group := map[string]string{}, map[string]string{}
	for _, m := range regexp.MustCompile(`setcap (cap_\S+) "?\S*/(ula-[a-z-]+)`).FindAllStringSubmatch(text, -1) {
		if caps[m[2]] != "" {
			t.Errorf("%s: %s gets capabilities twice", what, m[2])
		}
		caps[m[2]] = normCaps(m[1])
	}
	for _, m := range regexp.MustCompile(`chgrp (\S+) "?\S*/(ula-[a-z-]+)`).FindAllStringSubmatch(text, -1) {
		group[m[2]] = m[1]
	}
	var setgid []string
	for _, h := range All() {
		want := ""
		if h.Caps != "" {
			want = normCaps(h.Caps)
		}
		if caps[h.Name] != want {
			t.Errorf("%s: %s gets %q, the table says %q", what, h.Name, caps[h.Name], want)
		}
		delete(caps, h.Name)
		if h.Group != "" {
			setgid = append(setgid, h.Name)
		}
		if g := group[h.Name]; g != h.Group && (groups || g != "") {
			t.Errorf("%s: %s gets group %q, the table says %q", what, h.Name, g, h.Group)
		}
		delete(group, h.Name)
	}
	for n := range caps {
		t.Errorf("%s: capabilities for unknown helper %s", what, n)
	}
	for n := range group {
		t.Errorf("%s: a group for unknown helper %s", what, n)
	}
	for _, cmd := range []string{"chmod 2750", "setfacl -m u:ula:rx"} {
		var got []string
		for _, m := range regexp.MustCompile(cmd+`([^;&|\n\\]*)`).FindAllStringSubmatch(text, -1) {
			for _, f := range strings.Fields(m[1]) {
				got = append(got, strings.Trim(filepath.Base(f), `"`))
			}
		}
		same(t, what+": "+cmd, got, setgid)
	}
}

func TestInstaller(t *testing.T) {
	const file = "scripts/install.sh"
	s := read(t, file)
	same(t, file+": restricted to root", strings.Fields(section(t, file, s, `for tierc in ([^;]*);`)), names(C))

	// pgrep -x sees at most 15 characters of a name.
	var short []string
	for _, n := range names(C) {
		if len(n) > 15 {
			n = n[:15]
		}
		short = append(short, n)
	}
	same(t, file+": check_root_jobs", strings.Fields(section(t, file, s, `for job in ([^;]*);`)), short)

	// --dry-run prints its own list of commands.
	dry := section(t, file, s, `(?s)(\n        run_cmd setcap .*?)\n    else\n`)
	real := section(t, file, s, `(?s)\n    else\n(        \[ ! -x "\$LIBEXEC/.*?)\n    fi\n`)
	grants(t, file+" --dry-run", dry, false)
	grants(t, file, real, true)
}

func TestDockerfile(t *testing.T) {
	const file = "deploy/docker/Dockerfile"
	s := read(t, file)
	for _, cmd := range []string{"chown root:root", "chmod 0700"} {
		list := section(t, file, s, cmd+` ((?:/usr/local/libexec/ula/ula-\S+ ?)+)`)
		same(t, file+": "+cmd, helperName.FindAllString(strings.ReplaceAll(list, "/usr/local/libexec/ula/", ""), -1), names(C))
	}
	// The image has no journald, so ula-journal keeps group ula there.
	grants(t, file, s, false)
	for _, n := range []string{"ula-uinput", "ula-input-diag"} {
		h, _ := Get(n)
		if !strings.Contains(s, "chgrp "+h.Group+" /usr/local/libexec/ula/"+n) {
			t.Errorf("%s: %s does not get group %s", file, n, h.Group)
		}
	}
}

func TestBuildAndTestLists(t *testing.T) {
	mk := read(t, "Makefile")
	for _, tier := range []Tier{A, B, C} {
		list := section(t, "Makefile", mk, `(?s)TIER_`+string(tier)+`_BINS := (.*?)\n\n`)
		same(t, "Makefile: Tier "+string(tier), helperName.FindAllString(list, -1), names(tier))
	}
	const file = "tests/milestone1_helpers_test.sh"
	same(t, file+": HELPERS", helperName.FindAllString(section(t, file, read(t, file), `(?s)\nHELPERS=\((.*?)\n\)`), -1), names(A, B, C))
}

// Known gap (task T53): the AI is never told about these.
var notInPrompt = map[string]bool{"ula-pkg-local": true, "ula-fw-install": true, "ula-cert-op": true}

// The AI cannot use a helper that the prompt does not describe.
func TestPromptDescribesEveryHelper(t *testing.T) {
	prompt := read(t, "internal/context/prompt.go")
	for _, h := range All() {
		if described := strings.Contains(prompt, "- "+h.Name+": "); described == notInPrompt[h.Name] {
			t.Errorf("internal/context/prompt.go: %s has a line: %v; see notInPrompt", h.Name, described)
		}
	}
}

// matrix checks the rows of a table in a document: a row for every helper,
// "(not implemented)" for the others, and the right capabilities or group.
func matrix(t *testing.T, file, text string, want []string) {
	t.Helper()
	var rows []string
	for _, line := range strings.Split(text, "\n") {
		cells := strings.Split(line, " | ")
		if !strings.HasPrefix(line, "| ") || len(cells) < 3 {
			continue
		}
		n := strings.Trim(cells[0], "| `")
		if !strings.HasPrefix(n, "ula-") {
			n = strings.Trim(cells[1], "`")
		}
		if !strings.HasPrefix(n, "ula-") {
			continue
		}
		rows = append(rows, n)
		h, built := Get(n)
		if built == strings.Contains(line, "*(not implemented)*") {
			t.Errorf("%s: %s is built: %v, but the row says otherwise", file, n, built)
		}
		if !built {
			continue
		}
		var caps []string
		set := ""
		for _, m := range regexp.MustCompile("(cap_[a-z_,]+)=(ep|p)").FindAllStringSubmatch(line, -1) {
			caps, set = append(caps, strings.Split(m[1], ",")...), m[2]
		}
		got, wantCaps := "", ""
		if caps != nil {
			got = normCaps(strings.Join(caps, ",") + "=" + set)
		}
		if h.Caps != "" {
			wantCaps = normCaps(h.Caps)
		}
		if got != wantCaps {
			t.Errorf("%s: %s has %q, the table says %q", file, n, got, wantCaps)
		}
		if h.Group != "" && !strings.Contains(line, "`root:"+h.Group+"` `2750`") {
			t.Errorf("%s: %s should be root:%s 2750", file, n, h.Group)
		}
		if h.Tier == B && !strings.Contains(line, "`0750`") && h.Group == "" {
			t.Errorf("%s: %s should be 0750", file, n)
		}
	}
	same(t, file+": rows", rows, want)
}

func TestDocumentTables(t *testing.T) {
	const index, tiers = "plans/specs/README.md", "PRIVILEGE_TIERS.md"
	plan := planned(t) // all Tier B
	// These two are Tier C, but listed with their domain as well.
	tierB := append(append(names(B), plan...), "ula-kmod", "ula-mount-ctl")

	s := read(t, index)
	matrix(t, index+" B", section(t, index, s, `(?s)\n### B\. (.*?)\n### C\. `), names(A))
	matrix(t, index+" C", section(t, index, s, `(?s)\n### C\. (.*?)\n### D\. `), tierB)
	matrix(t, index+" D", section(t, index, s, `(?s)\n### D\. (.*?)\n### E\. `), names(C))
	for _, m := range regexp.MustCompile(`\]\((0[^)]+\.md)\)`).FindAllStringSubmatch(s, -1) {
		if _, err := os.Stat("../../plans/specs/" + m[1]); err != nil {
			t.Errorf("%s: %v", index, err)
		}
	}
	s = read(t, tiers)
	matrix(t, tiers+" §3.1", section(t, tiers, s, `(?s)\n### 3\.1 (.*?)\n###? `), tierB)
	matrix(t, tiers+" §4.2", section(t, tiers, s, `(?s)\n### 4\.2 (.*?)\n###? `), names(C))

	line := section(t, "AGENT.md", read(t, "AGENT.md"), `(\*\*\d+ compiled C11 helpers\*\*.*)`)
	same(t, "AGENT.md: compiled helpers", regexp.MustCompile("`(ula-[a-z-]+)`").FindAllString(line, -1), quoted(names(A, B, C)))
}

func quoted(in []string) []string {
	out := make([]string, len(in))
	for i, n := range in {
		out[i] = "`" + n + "`"
	}
	return out
}

// Counts of the present state in the documents. POC_PLAN and presentation/
// keep the numbers of their time.
func TestDocumentCounts(t *testing.T) {
	plan := len(planned(t))
	count := map[string]int{"A": len(names(A)), "B": len(names(B)), "C": len(names(C))}
	all := len(names(A, B, C))
	check := func(where, got string, allowed ...int) {
		t.Helper()
		for _, n := range allowed {
			if got == strconv.Itoa(n) {
				return
			}
		}
		t.Errorf("%s: want one of %v (or write it without a number)", where, allowed)
	}
	left := regexp.MustCompile(`(?i)remaining (\d+) (?:domain|Tier B) helpers`)
	total := regexp.MustCompile(`\b(\d+)[ -](?:compiled |narrow |Landlock/\S+ )?(?:(?:C11|C|Tier A/B/C) )?helpers?\b`)
	// Not "2.5 Tier A ..." (a heading) and not "6 Tier B domains".
	tier := regexp.MustCompile(`(?:^|[^.\d])\b(\d+) (?:[a-z-]+ )?Tier ([ABC])\b( domains)?`)
	seen := 0
	for _, file := range []string{"AGENT.md", "ARCHITECTURE.md", "PRIVILEGE_TIERS.md", "PROMPT_AND_CONTEXT.md", "README.md", "plans/README.md", "plans/specs/README.md"} {
		for i, line := range strings.Split(read(t, file), "\n") {
			if strings.Contains(line, "POC_PLAN.md") {
				continue
			}
			where := file + ":" + strconv.Itoa(i+1) + ": "
			for _, m := range left.FindAllStringSubmatch(line, -1) {
				check(where+m[0], m[1], plan)
				seen++
			}
			line = left.ReplaceAllString(line, "")
			for _, m := range total.FindAllStringSubmatch(line, -1) {
				check(where+m[0], m[1], all, all+plan)
				seen++
			}
			for _, m := range tier.FindAllStringSubmatch(line, -1) {
				if m[3] != "" {
					continue
				}
				seen++
				if m[2] == "B" { // the planned ones are all Tier B
					check(where+m[0], m[1], count["B"], count["B"]+plan)
				} else {
					check(where+m[0], m[1], count[m[2]])
				}
			}
		}
	}
	if seen < 5 {
		t.Errorf("only %d counts found: the patterns no longer fit the documents", seen)
	}
	const mvp = "plans/MVP_PLAN.md"
	check(mvp+": Milestone 3 helpers done", section(t, mvp, read(t, mvp), `(\d+) of 15 helpers done`), 15-plan)
}
