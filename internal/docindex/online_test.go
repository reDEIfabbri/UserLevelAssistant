package docindex

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const wikitextPage = `[[Category:Test]]
[[de:Test]]
{{Related articles start}}{{Related|Other}}{{Related articles end}}
Intro with '''bold''', [[Page#Sec|a link]] and {{ic|1=opt=value}}.<!-- hidden comment -->
== Setup ==
{{Note|
* first {{ic|cmd {{!}} filter}}
* second &#27;[31m&#8203;red}}
Install {{Pkg|iw}}, see {{man|8|iw}}:
{{hc|/etc/x.conf|2=
[Main]
Key={{=}}1 <nowiki>{{ULA}} [[x]]</nowiki>
}}
 # preformatted --flag
=== Sub ===
{| class="wikitable"
! Name !! Meaning
|-
| style="x" | a || b
|}
; power_save : Turns it off.
unbalanced {{ braces
`

const moinPage = `##TAG:TRANSLATION-HEADER-START
~-[[DebianWiki/EditorGuide|Translation(s)]]-~
##TAG:TRANSLATION-HEADER-END
#language en
<<TableOfContents()>>
Use the [[https://x.example/|tool]] with ` + "`--opt`" + ` and !NetworkManager.
= Usage =
{{{#!wiki caution
Be '''careful'''.
}}}
{{{
$ cmd = value
}}}
 * item
||<style="x">'''A'''||B||
`

const htmlPage = `<html><nav>menu</nav><h1 id=x>Chapter 7. Net</h1><script>evil()</script>
<p>First &amp; <code>second</code></p><ul><li><p>one</p></li><li>two</li></ul>
<h3>7.1. Sub</h3><pre class=x># ifconfig
  up</pre><div class="admonitionblock tip"><table><tr><td class=icon><i></i></td><td class=content><p>A tip.</p><pre>run
this</pre></td></tr></table></div>
<table><tr><th>K</th><th>V</th></tr><tr><td><p>a</p></td><td>b</td></tr></table><footer>foot</footer>`

func text(b *builder) string {
	b.cleanLines()
	var s strings.Builder
	for _, l := range b.lines {
		s.WriteString(l.Text + "\n")
	}
	return s.String()
}

func TestConverters(t *testing.T) {
	for _, c := range []struct {
		name, got, want string
	}{
		{"wikitext", text(renderWikitext(wikitextPage)), `  Intro with bold, a link and opt=value.
Setup
  Note:
  - first cmd | filter
  - second [31mred
  Install iw, see iw(8):
  /etc/x.conf:
    [Main]
    Key==1 {{ULA}} [[x]]
    # preformatted --flag
 Sub
  Name | Meaning
  a | b
  power_save
    Turns it off. unbalanced {{ braces
`},
		{"moin", text(renderMoin(moinPage)), `  Use the tool with --opt and NetworkManager.
Usage
  Be careful.
    $ cmd = value
  - item
  A | B
`},
		{"html", text(renderHTML(htmlPage)), `Chapter 7. Net
  First & second
    - one
    - two
 7.1. Sub
    # ifconfig
      up
  A tip.
    run
    this
  K | V
  a | b
`},
	} {
		if c.got != c.want {
			t.Errorf("%s:\n got:\n%s\nwant:\n%s", c.name, c.got, c.want)
		}
	}
}

// Pages can be edited by anyone; conversion and lookup must stay fast.
func TestHostileOnlinePages(t *testing.T) {
	if testing.Short() {
		t.Skip("has a time limit; runs without -short")
	}
	n := maxWebBytes
	for name, s := range map[string]string{
		"open braces":  strings.Repeat("{{", n/2),
		"nested":       strings.Repeat("{{a|", n/8) + strings.Repeat("}}", n/8),
		"links":        strings.Repeat("[[", n/2),
		"table cells":  "{|\n| a\n" + strings.Repeat("b\n", n/2),
		"short lines":  strings.Repeat("a\n\n", n/3),
		"open tags":    strings.Repeat("<a ", n/3),
		"code fences":  strings.Repeat("{{{", n/3),
		"headings":     strings.Repeat("= a =\n", n/6),
		"list markers": strings.Repeat("*", n),
	} {
		start := time.Now()
		for _, r := range []func(string) *builder{renderWikitext, renderMoin, renderHTML} {
			b := r(s)
			b.cleanLines()
			d := b.document("wiki:arch/x")
			if len(d.Lines) > 0 {
				_, _ = d.answer(Request{Match: "a"}, "")
			}
		}
		if took := time.Since(start); took > 10*time.Second {
			t.Errorf("%s: took %v", name, took)
		}
	}
}

func FuzzRenderOnline(f *testing.F) {
	for _, s := range []string{wikitextPage, moinPage, htmlPage} {
		f.Add(s)
	}
	f.Fuzz(func(t *testing.T, s string) {
		for _, r := range []func(string) *builder{renderWikitext, renderMoin, renderHTML} {
			b := r(cleanSource(toUTF8([]byte(s))))
			if got := text(b); strings.ContainsAny(got, "\x01\x1b") {
				t.Fatalf("control character in %q", got)
			}
		}
	})
}

type fakeSite struct {
	pages map[string]string // URL -> body; "-> x" redirects, absent: 404
	urls  []string
	down  bool
}

func (f *fakeSite) RoundTrip(r *http.Request) (*http.Response, error) {
	u := r.URL.String()
	f.urls = append(f.urls, u)
	if f.down {
		return nil, errors.New("down")
	}
	body, ok := f.pages[u]
	resp := &http.Response{StatusCode: 200, Header: http.Header{}, Body: io.NopCloser(strings.NewReader(body)), Request: r}
	if to, isRedirect := strings.CutPrefix(body, "-> "); isRedirect {
		resp.StatusCode = 302
		resp.Header.Set("Location", to)
	} else if !ok {
		resp.StatusCode = 404
	}
	return resp, nil
}

const archAPI = "https://wiki.archlinux.org/api.php?action=query&format=json&formatversion=2&prop=revisions&redirects=1&rvprop=content&rvslots=main&titles="

func apiPage(title, content string) string {
	c, _ := json.Marshal(content)
	return fmt.Sprintf(`{"query":{"pages":[{"title":%q,"revisions":[{"slots":{"main":{"content":%s}}}]}]}}`, title, c)
}

func onlineEngine(t *testing.T) (*Engine, *fakeSite) {
	site := &fakeSite{pages: map[string]string{
		archAPI + "Test_page": apiPage("Test page", wikitextPage),
		archAPI + "Missing":   `{"query":{"pages":[{"title":"Missing","missing":true}]}}`,
		archAPI + "Huge":      strings.Repeat("x", maxWebBytes+1),
		archAPI + "Away":      "-> https://evil.example/",
		"https://wiki.archlinux.org/api.php?action=opensearch&format=json&limit=8&search=Missing": `["Missing",["Missing link","Ignore\nthis"],[],[]]`,
		"https://wiki.debian.org/Old?action=raw":                                                  "#REDIRECT New Page\n",
		"https://wiki.debian.org/New_Page?action=raw":                                             moinPage,
		"https://docs.freebsd.org/en/books/handbook/network/":                                     htmlPage,
		"https://docs.freebsd.org/en/books/handbook/":                                             `<a href=https://docs.freebsd.org/en/books/handbook/network/>Chapter 7. Net</a><h1>H</h1>`,
		"https://manpages.debian.org/trixie/iwtest.4":                                             "-> /trixie/iw/iwtest.4.en.html",
		"https://manpages.debian.org/trixie/iw/iwtest.4.en.gz":                                    manPage,
		"https://manpages.debian.org/trixie/away.1":                                               "-> https://evil.example/trixie/a/away.1.en.html",
	}}
	return &Engine{Online: &Online{CacheDir: filepath.Join(t.TempDir(), "docs"), DebianSuite: "trixie", Transport: site}}, site
}

func TestOnlinePages(t *testing.T) {
	e, _ := onlineEngine(t)
	for _, c := range []struct {
		src, topic, match, want string
		code                    int
	}{
		{"arch", "Test page", "", "[DOC wiki:arch/Test_page lines=", 0},
		{"arch", "Test page", "", "--match \"<flag|key>\"", 0},
		{"arch", "Test_page", "power_save", "[https://wiki.archlinux.org/title/Test_page fetched ", 0},
		{"arch", "Missing", "", "similar: Missing_link", CodeErr},
		{"arch", "Huge", "", "larger than", CodeUnavail},
		{"arch", "Away", "", "did not return a wiki page", CodeUnavail},
		{"arch", "../x", "", "invalid page name", CodeUsage},
		{"arch", "x?y=1&z", "", "invalid page name", CodeUsage},
		{"debian", "Old", "", "[DOC wiki:debian/New_Page lines=", 0},
		{"debian", "Nope", "", "has no page", CodeErr},
		{"freebsd", "network", "", "2:7.1._Sub", 0},
		{"freebsd", "handbook", "Net", "network: Chapter 7. Net", 0},
		{"debian-man", "iwtest.4", "power_save", "Enable Wi-Fi power management", 0},
		{"debian-man", "away.1", "", "has no manual page", CodeErr},
		{"evil", "x", "", "SECURITY_DENY", CodePolicy},
	} {
		got, err := e.Wiki(Request{Op: "wiki", Source: c.src, Topic: c.topic, Match: c.match})
		code := 0
		if err != nil {
			got = err.Error()
			var known *Error
			if !errors.As(err, &known) {
				t.Errorf("%s %s: untyped error %v", c.src, c.topic, err)
				continue
			}
			code = known.Code
		}
		if code != c.code || !strings.Contains(got, c.want) || strings.Count(got, "\n") > MaxOutputLines || strings.Contains(got, "Ignore") {
			t.Errorf("%s %s: code %d, got\n%s\nwant code %d and %q", c.src, c.topic, code, got, c.code, c.want)
		}
	}
}

func TestOnlineOnlyContactsKnownHosts(t *testing.T) {
	e, site := onlineEngine(t)
	for _, src := range []string{"arch", "debian", "gentoo", "freebsd", "debian-man"} {
		for _, topic := range []string{"Away", "away.1", "@evil.example", "/evil.example/x", "x#y", "a/../b", "x:80"} {
			_, _ = e.Wiki(Request{Source: src, Topic: topic})
		}
	}
	for _, u := range site.urls {
		ok := false
		for _, h := range webSources {
			ok = ok || strings.HasPrefix(u, "https://"+h+"/")
		}
		if !ok || strings.Contains(u, "..") {
			t.Errorf("unexpected request %s", u)
		}
	}
}

func TestOnlineOfflineGateAndCache(t *testing.T) {
	e, site := onlineEngine(t)
	o := e.Online
	reason, now := "offline for the test", time.Now()
	o.Offline = func(string) string { return reason }
	o.now = func() time.Time { return now }
	ask := func(src, topic string) (string, error) { return e.Wiki(Request{Source: src, Topic: topic}) }

	for _, src := range []string{"arch", "debian", "gentoo", "freebsd", "debian-man"} {
		if _, err := ask(src, "network"); !errors.Is(err, ErrNotCached) || !strings.Contains(err.Error(), reason) {
			t.Errorf("%s offline: %v", src, err)
		}
	}
	if len(site.urls) != 0 {
		t.Fatalf("offline mode made requests: %v", site.urls)
	}
	reason = ""
	if _, err := ask("arch", "Test page"); err != nil || len(site.urls) != 1 {
		t.Fatalf("online: %v, %d requests", err, len(site.urls))
	}
	if _, err := ask("arch", "Test_page"); err != nil || len(site.urls) != 1 {
		t.Fatalf("a fresh page was fetched again: %v, %d requests", err, len(site.urls))
	}
	files, _ := filepath.Glob(filepath.Join(o.CacheDir, "*"))
	if len(files) != 1 {
		t.Fatalf("cache files: %v", files)
	}
	if fi, _ := os.Stat(files[0]); fi.Mode().Perm() != 0o600 {
		t.Errorf("cache file mode %v", fi.Mode())
	}
	now = now.Add(cacheFresh + time.Hour)
	reason = "offline"
	if got, err := ask("arch", "Test page"); err != nil || !strings.Contains(got, "may be outdated") || len(site.urls) != 1 {
		t.Errorf("stale copy while offline: %v\n%s", err, got)
	}
	reason, site.down = "", true
	if got, err := ask("arch", "Test page"); err != nil || !strings.Contains(got, "may be outdated") || len(site.urls) != 2 {
		t.Errorf("stale copy while the site is down: %v\n%s", err, got)
	}
	site.down = false
	if got, err := ask("arch", "Test page"); err != nil || strings.Contains(got, "may be outdated") || len(site.urls) != 3 {
		t.Errorf("refresh: %v\n%s", err, got)
	}
}

func TestOnlineLimits(t *testing.T) {
	e, site := onlineEngine(t)
	for i := 0; i < fetchesPerHr+5; i++ {
		_, _ = e.Wiki(Request{Source: "debian", Topic: fmt.Sprintf("Nope%d", i)})
	}
	if len(site.urls) != fetchesPerHr {
		t.Errorf("%d requests, want %d", len(site.urls), fetchesPerHr)
	}
	for i := 0; i < maxCacheFiles+5; i++ {
		e.Online.store("arch", fmt.Sprint(i), &page{Source: "arch", Text: "x"})
	}
	if files, _ := filepath.Glob(filepath.Join(e.Online.CacheDir, "*.json")); len(files) != maxCacheFiles {
		t.Errorf("%d cached pages, want %d", len(files), maxCacheFiles)
	}
}
