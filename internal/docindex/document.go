// Package docindex turns the manuals installed on this host (man(7), mdoc(7),
// info, /usr/share/doc) and pages of a few documentation sites into numbered
// plain-text lines with a section index, and answers ula-doc requests with
// excerpts of at most MaxOutputLines lines. It reads only files below its
// configured roots; only Online uses the network.
package docindex

import (
	"strings"
	"unicode/utf8"
)

// Line is one rendered line. Tag marks the head of an option or directive
// entry, Para the first line of a paragraph; both delimit --match excerpts.
type Line struct {
	Text   string
	Indent int
	Tag    bool
	Para   bool
}

// Section is a heading and its 1-based, inclusive line range. The range of a
// top-level section includes its subsections.
type Section struct {
	Name       string
	Sub        bool
	Start, End int
}

// Document is one rendered manual.
type Document struct {
	ID       string // e.g. "man:iwlwifi(4)"
	Synopsis string // one-line description
	Lines    []Line
	Sections []Section
	Keys     []string // first few option/directive names
	size     int
}

const wrapWidth = 96

// builder collects lines and sections. Blank lines are dropped: they cost
// output budget and carry no information once entries are indented.
type builder struct {
	lines    []Line
	sections []Section
}

func (b *builder) add(indent int, text string, tag, para bool) {
	text = strings.TrimRight(text, " \t")
	if strings.TrimSpace(text) == "" {
		return
	}
	b.lines = append(b.lines, Line{Text: strings.Repeat(" ", indent) + text, Indent: indent, Tag: tag, Para: para || tag})
}

// addWrapped fills text to wrapWidth columns.
func (b *builder) addWrapped(indent int, text string) {
	words := strings.Fields(text)
	cur, width, first := "", 0, true
	for _, w := range words {
		n := utf8.RuneCountInString(w)
		if cur != "" && indent+width+1+n > wrapWidth {
			b.add(indent, cur, false, first)
			cur, width, first = "", 0, false
		}
		if cur != "" {
			cur += " "
			width++
		}
		cur += w
		width += n
	}
	b.add(indent, cur, false, first)
}

func (b *builder) section(name string, sub bool) {
	name = strings.Join(strings.Fields(name), " ")
	if name == "" {
		return
	}
	b.sections = append(b.sections, Section{Name: name, Sub: sub, Start: len(b.lines) + 1})
	indent := 0
	if sub {
		indent = 1
	}
	b.add(indent, name, false, true)
}

func (b *builder) document(id string) *Document {
	d := &Document{ID: id, Lines: b.lines}
	for i, s := range b.sections {
		s.End = len(b.lines)
		for _, next := range b.sections[i+1:] {
			if s.Sub || !next.Sub {
				s.End = next.Start - 1
				break
			}
		}
		d.Sections = append(d.Sections, s)
	}
	for _, l := range d.Lines {
		d.size += len(l.Text) + 48
	}
	d.Synopsis = d.nameLine()
	d.Keys = d.findKeys(6)
	return d
}

// nameLine returns the description from the NAME section, without the name.
func (d *Document) nameLine() string {
	for _, s := range d.Sections {
		if !strings.EqualFold(s.Name, "NAME") {
			continue
		}
		var parts []string
		for n := s.Start + 1; n <= s.End && n <= s.Start+3; n++ {
			parts = append(parts, strings.TrimSpace(d.Lines[n-1].Text))
		}
		text := strings.Join(parts, " ")
		if _, desc, ok := strings.Cut(text, " - "); ok {
			return desc
		}
		return text
	}
	return ""
}

// findKeys collects the first words of entry heads, from sections that
// document options or directives if there are any.
func (d *Document) findKeys(max int) []string {
	wanted := func(name string) bool {
		n := strings.ToUpper(name)
		for _, w := range []string{"OPTION", "PARAMETER", "DIRECTIVE", "COMMAND", "SETTING", "CONFIGURATION"} {
			if strings.Contains(n, w) {
				return true
			}
		}
		return false
	}
	collect := func(all bool) []string {
		var keys []string
		seen := map[string]bool{}
		for _, s := range d.Sections {
			if !all && !wanted(s.Name) {
				continue
			}
			for n := s.Start; n <= s.End && len(keys) < max; n++ {
				l := d.Lines[n-1]
				if !l.Tag {
					continue
				}
				f := strings.Fields(l.Text)
				k := strings.Trim(f[0], ",;:\"'")
				if i := strings.IndexByte(k, '='); i > 0 {
					k = k[:i]
				}
				if len(k) < 2 || len(k) > 40 || seen[k] {
					continue
				}
				seen[k] = true
				keys = append(keys, k)
			}
		}
		return keys
	}
	if keys := collect(false); len(keys) > 0 {
		return keys
	}
	return collect(true)
}

// sectionOf returns the innermost section containing a 1-based line.
func (d *Document) sectionOf(line int) string {
	name := ""
	for _, s := range d.Sections {
		if s.Start <= line {
			name = s.Name
		}
	}
	return name
}
