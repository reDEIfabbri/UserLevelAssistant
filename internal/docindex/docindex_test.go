package docindex

import (
	"compress/gzip"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const manPage = `.\" comment
.de Sh \" a macro definition whose first line carries a comment
.PP
..
.de OPT
\fB\-\-\\$1\fP\c
..
.TH IWTEST 4 "2026-01-01" "test"
.SH NAME
iwtest \- Intel Wireless test driver
.SH SYNOPSIS
.B iwtest
.RI [ option ...]
.SH OPTIONS
.TP
.B power_save (bool)
Enable Wi\-Fi power management
(default: disabled).
.TP
\fBpower_scheme\fR, \fB\-p\fR
Power scheme: 1\(enactive,\ 2-balanced.
An error here is not a failure of power_save.
.IP swcrypto
Use software crypto.
.PP
.OPT addtag
Tag
.if t \{\
typeset only
.\}
.ie n shown in nroff
.el hidden
.TS
tab(|);
l l.
name|T{
two
words
T}
.TE
.SH "SEE ALSO"
.BR modprobe.d (5)
`

const mdocPage = `.Dd January 1, 2026
.Dt MDTEST 1
.Os
.Sh NAME
.Nm mdtest
.Nd test remote client
.Sh SYNOPSIS
.Nm
.Op Fl 46A
.Op Fl J Ar destination
.Ar host Ns Oo : Ns Ar port Oc
.Sh DESCRIPTION
.Bl -tag -width Ds
.It Fl J Ar destination
Connect through a jump host, see
.Xr ssh_config 5 .
.It Fl Fl color Ns = Ns Ar when
Use
.Dq always
or
.Cm never .
.El
`

func write(t *testing.T, path, text string, mode os.FileMode) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	f, err := os.Create(path)
	if err != nil {
		t.Fatal(err)
	}
	if strings.HasSuffix(path, ".gz") {
		zw := gzip.NewWriter(f)
		_, _ = zw.Write([]byte(text))
		_ = zw.Close()
	} else {
		_, _ = f.WriteString(text)
	}
	_ = f.Close()
	if err := os.Chmod(path, mode); err != nil {
		t.Fatal(err)
	}
}

func testEngine(t *testing.T) (*Engine, string) {
	t.Helper()
	root := t.TempDir()
	e := &Engine{ManRoots: []string{root + "/man"}, InfoRoots: []string{root + "/info"}, DocRoots: []string{root + "/doc"}}
	write(t, root+"/man/man4/iwtest.4.gz", manPage, 0o644)
	write(t, root+"/man/man1/mdtest.1", mdocPage, 0o644)
	write(t, root+"/man/man1/alias.1", ".so man4/iwtest.4\n", 0o644)
	write(t, root+"/man/man5/iwtest.5", ".TH IWTEST 5\n.SH NAME\niwtest \\- file format\n", 0o644)
	write(t, root+"/info/tool.info.gz", "junk\n\x1f\nIndirect:\ntool.info-1: 1\n\x1f\nTag Table:\n", 0o644)
	write(t, root+"/info/tool.info-1.gz", "This is\n\x1f\nFile: tool.info,  Node: Top,  Next: Run it\n\n1 Tool\n******\n\nIntro.\n\x1f\nFile: tool.info,  Node: Run it,  Prev: Top\n\n'--fast'\n     Go fast.\n", 0o644)
	write(t, root+"/doc/pkg/README.md", "# Title\n\nHello.\n\n```\n# not a heading\n```\n\n## Setup\nRun it.\n", 0o644)
	write(t, root+"/doc/pkg/changelog.txt", "old\n", 0o644)
	return e, root
}

func ask(t *testing.T, e *Engine, line string) (string, int) {
	t.Helper()
	q, err := ParseRequest(line)
	if err == nil {
		var s string
		if s, err = e.Handle(q); err == nil {
			if n := strings.Count(s, "\n"); n > MaxOutputLines {
				t.Errorf("%s: %d lines, limit %d", line, n, MaxOutputLines)
			}
			return s, 0
		}
	}
	code, msg := AsError(err)
	return msg, code
}

func TestAnswers(t *testing.T) {
	e, _ := testEngine(t)
	cases := []struct {
		req   string
		code  int
		wants []string
	}{
		{`{"op":"man","topic":"iwtest"}`, 0, []string{"[DOC man:iwtest(5)", "also in section 4"}},
		{`{"op":"man","topic":"iwtest","sec":"4"}`, 0, []string{"SYNOPSIS: Intel Wireless test driver | keys: power_save, power_scheme, swcrypto", "3:OPTIONS("}},
		{`{"op":"man","topic":"iwtest.4"}`, 0, []string{"[DOC man:iwtest(4)"}},
		{`{"op":"man","topic":"alias","match":"power_scheme"}`, 0, []string{"power_scheme, -p", "1-active, 2-balanced"}},
		{`{"op":"man","topic":"iwtest","sec":"4","match":"power_save|swcrypto"}`, 0,
			[]string{`match="power_save|swcrypto"] power_save (bool) Enable Wi-Fi power management (default: disabled).`, "swcrypto\n", "Use software crypto.", "2 of 3 matching lines shown | more: L"}},
		{`{"op":"man","topic":"iwtest","sec":"4","section":"options"}`, 0, []string{"--addtagTag", "shown in nroff", "name | two words"}},
		{`{"op":"man","topic":"iwtest","sec":"4","section":"see_also"}`, 0, []string{"modprobe.d(5)"}},
		{`{"op":"man","topic":"iwtest","sec":"4","section":"NOPE"}`, 1, []string{"sections: NAME, SYNOPSIS, OPTIONS"}},
		{`{"op":"man","topic":"iwtest","sec":"4","match":"nothing_here"}`, 1, []string{"no match"}},
		{`{"op":"man","topic":"iwtest","sec":"4","lines":"900:910"}`, 1, []string{"has only"}},
		{`{"op":"man","topic":"iwtest","match":"("}`, 2, []string{"invalid pattern"}},
		{`{"op":"man","topic":"iwtest","match":"x*"}`, 2, []string{"matches everything"}},
		{`{"op":"man","topic":"iwte"}`, 1, []string{"no manual page iwte", "similar: man iwtest"}},
		{`{"op":"man","topic":"mdtest","section":"SYNOPSIS"}`, 0, []string{"mdtest [-46A] [-J destination] host[:port]"}},
		{`{"op":"man","topic":"mdtest","match":"-J"}`, 0, []string{"] -J destination Connect through a jump host, see ssh_config(5)."}},
		{`{"op":"man","topic":"mdtest","match":"--color"}`, 0, []string{"--color=when", `Use "always" or never.`}},
		{`{"op":"info","topic":"tool","section":"run it"}`, 0, []string{"[DOC info:tool L", "Go fast."}},
		{`{"op":"info","topic":"tool","match":"--fast"}`, 0, []string{"'--fast'", "Go fast."}},
		{`{"op":"doc","topic":"pkg"}`, 0, []string{"1:README.md(", "2:Title(", "3:Setup("}},
		{`{"op":"search","topic":"iw|tool"}`, 0, []string{"names=3]", "man iwtest 5", "man iwtest 4", "info tool", "names only"}},
		{`{"op":"rm","topic":"x"}`, 2, []string{"unknown request"}},
		{`{"op":"man","topic":"x","extra":"y"}`, 2, []string{"malformed"}},
	}
	for _, c := range cases {
		got, code := ask(t, e, c.req)
		if code != c.code {
			t.Errorf("%s: code %d, want %d\n%s", c.req, code, c.code, got)
			continue
		}
		for _, w := range c.wants {
			if !strings.Contains(got, w) {
				t.Errorf("%s: missing %q in\n%s", c.req, w, got)
			}
		}
		if strings.Contains(got, "typeset only") || strings.Contains(got, "hidden") {
			t.Errorf("%s: shows text of a false condition\n%s", c.req, got)
		}
	}
}

// ulad reads files for UID ula, so names must not lead out of the manual
// directories or to files that are not world-readable.
func TestConfinement(t *testing.T) {
	e, root := testEngine(t)
	secret := root + "/secret"
	write(t, secret, ".SH NAME\nTOPSECRET\n", 0o644)
	write(t, root+"/man/man1/private.1", ".SH NAME\nTOPSECRET\n", 0o600)
	write(t, root+"/man/man1/include.1", ".TH X 1\n.SH NAME\nx \\- y\n.so ../../secret\n", 0o644)
	write(t, root+"/man/man1/stub.1", ".so ../../secret\n", 0o644)
	if err := os.Symlink(secret, root+"/man/man1/link.1"); err != nil {
		t.Skip(err)
	}
	_ = os.MkdirAll(root+"/doc/evil", 0o755)
	_ = os.Symlink(secret, root+"/doc/evil/README")
	for _, req := range []string{
		`{"op":"man","topic":"link"}`, `{"op":"man","topic":"private"}`, `{"op":"man","topic":"stub"}`,
		`{"op":"man","topic":"include","lines":"1:20"}`, `{"op":"doc","topic":"evil"}`,
		`{"op":"man","topic":"../../secret"}`, `{"op":"doc","topic":".."}`, `{"op":"info","topic":"/etc/passwd"}`,
	} {
		got, code := ask(t, e, req)
		if strings.Contains(got, "TOPSECRET") {
			t.Errorf("%s leaked a file outside the manual directories:\n%s", req, got)
		}
		if code == 0 && !strings.Contains(req, "include") {
			t.Errorf("%s succeeded:\n%s", req, got)
		}
	}
}

func TestLargeAndHostilePages(t *testing.T) {
	e, root := testEngine(t)
	var big strings.Builder
	big.WriteString(".TH BIG 1\n.SH NAME\nbig \\- many options\n.SH OPTIONS\n")
	for i := 0; i < 300; i++ {
		fmt.Fprintf(&big, ".TP\n.B opt%d\n%s\n", i, strings.Repeat("common words fill this line. ", 12))
	}
	for i := 0; i < 200; i++ {
		fmt.Fprintf(&big, ".SH SECTION NUMBER %d WITH A LONG NAME\ntext\n", i)
	}
	write(t, root+"/man/man1/big.1.gz", big.String(), 0o644)
	for _, req := range []string{
		`{"op":"man","topic":"big"}`, `{"op":"man","topic":"big","match":"common"}`, `{"op":"man","topic":"big","match":"opt"}`,
		`{"op":"man","topic":"big","section":"OPTIONS"}`, `{"op":"man","topic":"big","lines":"1:5000"}`,
	} {
		if got, code := ask(t, e, req); code != 0 { // ask checks the line limit
			t.Errorf("%s: code %d: %s", req, code, got)
		}
	}
	write(t, root+"/man/man1/bomb.1.gz", strings.Repeat("a", maxSourceBytes+10), 0o644)
	if got, code := ask(t, e, `{"op":"man","topic":"bomb"}`); code != CodeUnavail {
		t.Errorf("oversized page: code %d %s", code, got)
	}
	// Self-expanding macros and includes must end.
	write(t, root+"/man/man1/loop.1", ".de A\n.B1 x\n.B1 x\n..\n.de B1\n.A\n.A\n..\n.TH L 1\n.SH NAME\nl \\- m\n.A\n.so man1/loop.1\n", 0o644)
	ask(t, e, `{"op":"man","topic":"loop"}`)
}

func TestCacheIsBoundedAndNoticesChanges(t *testing.T) {
	e, root := testEngine(t)
	for i := 0; i < 20; i++ {
		write(t, fmt.Sprintf("%s/man/man1/p%d.1", root, i), ".TH P 1\n.SH NAME\np \\- q\n", 0o644)
		ask(t, e, fmt.Sprintf(`{"op":"man","topic":"p%d"}`, i))
	}
	if len(e.cache) != maxCacheDocs {
		t.Errorf("cache holds %d documents, want %d", len(e.cache), maxCacheDocs)
	}
	write(t, root+"/man/man1/p19.1", ".TH P 1\n.SH NAME\np \\- changed description\n", 0o644)
	if got, _ := ask(t, e, `{"op":"man","topic":"p19"}`); !strings.Contains(got, "changed description") {
		t.Errorf("stale page served after an update:\n%s", got)
	}
}

func FuzzRenderRoff(f *testing.F) {
	f.Add(manPage)
	f.Add(mdocPage)
	f.Add(".ie n \\{\n.el \\{\\\n.TS\nT{\n\\*(")
	f.Fuzz(func(t *testing.T, src string) {
		b, _, _ := renderRoff(toUTF8([]byte(src)), nil)
		d := b.document("man:f(1)")
		if n := strings.Count(d.toc(""), "\n"); n > MaxOutputLines {
			t.Fatalf("toc has %d lines", n)
		}
		if len(d.Lines) > 0 {
			_, _ = d.match("[a-z]", 1, len(d.Lines))
		}
	})
}
