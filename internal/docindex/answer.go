package docindex

import (
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"unicode/utf8"
)

const (
	// MaxOutputLines keeps every answer below ulad's 30-line output slicer.
	MaxOutputLines = 28
	maxContent     = 25  // numbered lines per answer
	maxSynopsis    = 160 // line 1; this much survives in the action ledger
	maxLineWidth   = 160
	maxStanza      = 400 // lines searched around a match for its entry
)

func clip(s string, n int) string {
	if utf8.RuneCountInString(s) <= n {
		return s
	}
	return string([]rune(s)[:n-3]) + "..."
}

// command is the ula-doc call that reads this document again.
func (d *Document) command() string {
	kind, name, _ := strings.Cut(d.ID, ":")
	if i := strings.LastIndexByte(name, '('); kind == "man" && i > 0 {
		return "ula-doc man " + name[:i] + " " + strings.Trim(name[i:], "()")
	}
	if kind == "wiki" {
		name = strings.Replace(name, "/", " ", 1)
	}
	return "ula-doc " + kind + " " + name
}

func (d *Document) numbered(b *strings.Builder, from, to int) {
	for n := from; n <= to; n++ {
		fmt.Fprintf(b, "%d: %s\n", n, clip(d.Lines[n-1].Text, maxLineWidth))
	}
}

func (d *Document) answer(q Request, also string) (string, error) {
	given := 0
	for _, s := range []string{q.Match, q.Lines} {
		if s != "" {
			given++
		}
	}
	if given > 1 || (q.Lines != "" && q.Section != "") {
		return "", errf(CodeUsage, "use one of --lines, --section, --match (--section and --match may be combined)")
	}
	from, to, sec := 1, len(d.Lines), ""
	if q.Section != "" {
		s, err := d.findSection(q.Section)
		if err != nil {
			return "", err
		}
		from, to, sec = s.Start, s.End, s.Name
	}
	switch {
	case q.Match != "":
		return d.match(q.Match, from, to)
	case q.Lines != "":
		a, z, err := parseRange(q.Lines)
		if err != nil {
			return "", err
		}
		if a > len(d.Lines) {
			return "", errf(CodeErr, "%s has only %d lines", d.ID, len(d.Lines))
		}
		return d.slice(a, min(z, a+maxContent-1, len(d.Lines)), len(d.Lines), d.sectionOf(a)), nil
	case q.Section != "":
		return d.slice(from, min(to, from+maxContent-1), to, sec), nil
	}
	return d.toc(also), nil
}

func parseRange(s string) (int, int, error) {
	x, y, ok := strings.Cut(s, ":")
	a, err1 := strconv.Atoi(x)
	z, err2 := strconv.Atoi(y)
	if !ok || err1 != nil || err2 != nil || a < 1 || z < a {
		return 0, 0, errf(CodeUsage, "--lines needs A:B with 1 <= A <= B")
	}
	return a, z, nil
}

func normName(s string) string {
	return strings.ToUpper(strings.Join(strings.Fields(strings.ReplaceAll(s, "_", " ")), " "))
}

func (d *Document) findSection(want string) (Section, error) {
	if n, err := strconv.Atoi(want); err == nil {
		if n >= 1 && n <= len(d.Sections) {
			return d.Sections[n-1], nil
		}
		return Section{}, errf(CodeErr, "%s has sections 1-%d", d.ID, len(d.Sections))
	}
	w := normName(want)
	for _, test := range []func(string) bool{
		func(n string) bool { return n == w },
		func(n string) bool { return strings.HasPrefix(n, w) },
		func(n string) bool { return strings.Contains(n, w) },
	} {
		for _, s := range d.Sections {
			if test(normName(s.Name)) {
				return s, nil
			}
		}
	}
	var names []string
	for _, s := range d.Sections {
		if !s.Sub && len(names) < 15 {
			names = append(names, s.Name)
		}
	}
	return Section{}, errf(CodeErr, "%s has no section %q; sections: %s", d.ID, want, strings.Join(names, ", "))
}

func (d *Document) toc(also string) string {
	head := fmt.Sprintf("[DOC %s lines=%d]", d.ID, len(d.Lines))
	if d.Synopsis != "" {
		head += " SYNOPSIS: " + clip(d.Synopsis, 70)
	}
	if len(d.Keys) > 0 {
		head += " | keys: " + strings.Join(d.Keys, ", ")
	}
	var b strings.Builder
	b.WriteString(clip(head, maxSynopsis) + "\n")

	subs := len(d.Sections) <= 60
	line, rows, left := "", 0, 0
	for i, s := range d.Sections {
		if s.Sub && !subs {
			continue
		}
		item := fmt.Sprintf("%d:%s(%d-%d)", i+1, clip(strings.ReplaceAll(s.Name, " ", "_"), 60), s.Start, s.End)
		if line != "" && len(line)+1+len(item) > wrapWidth+20 {
			b.WriteString(line + "\n")
			line = ""
			rows++
		}
		if rows >= MaxOutputLines-5 {
			left++
			continue
		}
		if line != "" {
			line += " "
		}
		line += item
	}
	if line != "" {
		b.WriteString(line + "\n")
	}
	if left > 0 {
		fmt.Fprintf(&b, "[%d more sections; find them with --match or --section \"<name>\"]\n", left)
	}
	fmt.Fprintf(&b, "Hint: %s --match \"<flag|key>\" or --section <n|name> or --lines <A:B>", d.command())
	if also != "" {
		fmt.Fprintf(&b, " | also in section %s", also)
	}
	b.WriteByte('\n')
	return b.String()
}

func (d *Document) slice(from, to, end int, sec string) string {
	var b strings.Builder
	first := strings.TrimSpace(d.Lines[from-1].Text)
	if from < to && normName(first) == normName(sec) {
		first = strings.TrimSpace(d.Lines[from].Text)
	}
	b.WriteString(clip(fmt.Sprintf("[DOC %s L%d-%d sec=%s] %s", d.ID, from, to, strings.ReplaceAll(sec, " ", "_"), first), maxSynopsis) + "\n")
	d.numbered(&b, from, to)
	if to < end {
		fmt.Fprintf(&b, "[Showing L%d-%d of L%d-%d -> next: %s --lines %d:%d]\n", from, to, from, end, d.command(), to+1, min(end, to+maxContent))
	}
	return b.String()
}

type stanza struct{ from, to, hit int }

// stanzaAt returns the entry around a line: an option head with its body, or
// the paragraph and the head it belongs to.
func (d *Document) stanzaAt(hit, lo, hi int) stanza {
	start := hit
	if !d.Lines[hit-1].Tag {
		for n := hit; n >= max(lo, hit-maxStanza); n-- {
			l := d.Lines[n-1]
			if l.Tag && l.Indent < d.Lines[hit-1].Indent {
				start = n
				break
			}
			if l.Indent < 2 { // a heading: plain paragraph text
				break
			}
		}
	}
	if start == hit && !d.Lines[hit-1].Tag {
		for start > max(lo, hit-maxStanza) && !d.Lines[start-1].Para {
			start--
		}
		end := hit
		for end < min(hi, hit+maxStanza) && !d.Lines[end].Para {
			end++
		}
		return stanza{start, end, hit}
	}
	base := d.Lines[start-1].Indent
	end := start
	// Heads that directly follow each other share the body ("-a" / "--all").
	for end < hi && d.Lines[end].Tag && d.Lines[end].Indent == base {
		end++
	}
	for end < min(hi, hit+maxStanza) && d.Lines[end].Indent > base {
		end++
	}
	if end == start {
		return stanza{start, start, hit}
	}
	return stanza{start, end, hit}
}

func (d *Document) match(pat string, lo, hi int) (string, error) {
	re, err := compile(pat)
	if err != nil {
		return "", err
	}
	whole, err := regexp.Compile(`(?i)(^|[^\w-])(?:` + pat + `)($|[^\w-])`)
	if err != nil {
		whole = re
	}
	// Best first: heads that contain the pattern as a word, other heads,
	// then running text.
	var ranked [3][]int
	total := 0
	for n := lo; n <= hi; n++ {
		l := d.Lines[n-1]
		if !re.MatchString(l.Text) {
			continue
		}
		total++
		switch {
		case l.Tag && whole.MatchString(l.Text):
			ranked[0] = append(ranked[0], n)
		case l.Tag:
			ranked[1] = append(ranked[1], n)
		default:
			ranked[2] = append(ranked[2], n)
		}
	}
	if total == 0 {
		where := d.ID
		if lo > 1 || hi < len(d.Lines) {
			where += " section " + d.sectionOf(lo)
		}
		return "", errf(CodeErr, "no match for %q in %s", pat, where)
	}
	const budget = maxContent
	var picked []stanza
	used, shown := 0, 0
	covered := func(n int) bool {
		for _, s := range picked {
			if n >= s.from && n <= s.to {
				return true
			}
		}
		return false
	}
	var more []string
	for rank, group := range ranked {
		for _, n := range group {
			if covered(n) {
				shown++
				continue
			}
			s := d.stanzaAt(n, lo, hi)
			size := s.to - s.from + 1
			if len(picked) == 0 && size > budget {
				// A long entry: keep the matching line in view.
				if n-s.from >= budget {
					s.from = n - 2
				}
				s.to = min(s.to, s.from+budget-1)
				size = s.to - s.from + 1
			}
			// With the entry itself found, passing mentions are only listed.
			if used+size > budget || (rank > 0 && len(ranked[0]) > 0) {
				if len(more) < 8 {
					more = append(more, "L"+strconv.Itoa(n))
				}
				continue
			}
			picked = append(picked, s)
			used += size
			shown++
		}
	}
	best := picked[0]
	head := strings.TrimSpace(d.Lines[best.from-1].Text)
	if best.from < best.to {
		head += " " + strings.TrimSpace(d.Lines[best.from].Text)
	}
	var b strings.Builder
	b.WriteString(clip(fmt.Sprintf("[DOC %s L%d-%d sec=%s match=%q] %s", d.ID, best.from, best.to,
		strings.ReplaceAll(clip(d.sectionOf(best.from), 30), " ", "_"), clip(pat, 40), head), maxSynopsis) + "\n")
	for _, s := range picked {
		d.numbered(&b, s.from, s.to)
	}
	fmt.Fprintf(&b, "[%d of %d matching lines shown", shown, total)
	if len(more) > 0 {
		fmt.Fprintf(&b, " | more: %s", strings.Join(more, " "))
	}
	fmt.Fprintf(&b, " | around: %s --lines %d:%d]\n", d.command(), max(1, best.from-8), min(len(d.Lines), max(1, best.from-8)+maxContent-1))
	return b.String(), nil
}
