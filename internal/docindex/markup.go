package docindex

import (
	"html"
	"regexp"
	"strings"
	"unicode"
)

// Converters for the online sources: MediaWiki source (Arch, Gentoo), MoinMoin
// source (Debian) and AsciiDoctor HTML (FreeBSD Handbook). They keep text,
// commands and headings, and drop navigation, styling and link targets.

// Characters of <nowiki> text and of code are moved to a private range while
// markup is processed, so that nothing in them is taken for markup.
const shieldBase = 0xE000

func shield(s string) string {
	return strings.Map(func(r rune) rune {
		if strings.ContainsRune("{}[]|'=*#:;<>&!`~", r) {
			return shieldBase + r
		}
		return r
	}, s)
}

func unshield(s string) string {
	return strings.Map(func(r rune) rune {
		if r >= shieldBase && r < shieldBase+0x80 {
			return r - shieldBase
		}
		return r
	}, s)
}

// cleanSource removes the characters the converters use internally.
func cleanSource(s string) string {
	return strings.Map(func(r rune) rune {
		if r == rune(codeMark[0]) || (r >= shieldBase && r < shieldBase+0x80) {
			return -1
		}
		return r
	}, s)
}

// cleanLines removes control and invisible format characters. Character
// references such as &#27; or &#8203; only turn into them during conversion.
func (b *builder) cleanLines() {
	clean := func(s string) string {
		return strings.Map(func(r rune) rune {
			if unicode.Is(unicode.Cc, r) || unicode.Is(unicode.Cf, r) {
				return -1
			}
			return r
		}, s)
	}
	for i := range b.lines {
		b.lines[i].Text = clean(b.lines[i].Text)
	}
	for i := range b.sections {
		b.sections[i].Name = clean(b.sections[i].Name)
	}
}

// codeMark starts a line that is preformatted.
const codeMark = "\x01"

func codeBlock(s string) string {
	s = strings.Trim(unshield(strings.ReplaceAll(s, codeMark, "")), "\n")
	if s == "" {
		return ""
	}
	return "\n" + codeMark + strings.ReplaceAll(shield(html.UnescapeString(s)), "\n", "\n"+codeMark) + "\n"
}

var (
	wikiComment  = regexp.MustCompile(`(?s)<!--.*?-->`)
	wikiNowiki   = regexp.MustCompile(`(?is)<nowiki>(.*?)</nowiki>`)
	wikiPre      = regexp.MustCompile(`(?is)<(?:pre|syntaxhighlight|source)\b[^>]*>(.*?)</(?:pre|syntaxhighlight|source)>`)
	wikiRef      = regexp.MustCompile(`(?is)<ref\b[^>]*/>|<ref\b[^>]*>.*?</ref>`)
	wikiTag      = regexp.MustCompile(`</?[A-Za-z][A-Za-z0-9]*(?:\s[^<>]*)?/?>`)
	wikiLangLink = regexp.MustCompile(`(?m)^\[\[(?:[a-z]{2,3}(?:-[a-z]+)?|Category|File|Image)(?:: ?)[^\]\n]*\]\]\s*$`)
	wikiFileLink = regexp.MustCompile(`(?i)^(file|image|category):`)
	wikiLink     = regexp.MustCompile(`\[\[([^\[\]|]*)(?:\|([^\[\]]*))?\]\]`)
	wikiExtLink  = regexp.MustCompile(`\[(https?://[^\s\]]+)(?:\s+([^\]]*))?\]`)
	wikiHeading  = regexp.MustCompile(`^(={1,6})\s*(.+?)\s*={1,6}\s*$`)
	wikiCellAttr = regexp.MustCompile(`^\s*(?:[a-z-]+\s*=\s*("[^"]*"|[^\s|]+)\s*)+\|`)
	wikiBold     = regexp.MustCompile(`'{2,5}`)
	wikiMagic    = regexp.MustCompile(`__[A-Z]+__`)
	namedArg     = regexp.MustCompile(`^\s*([A-Za-z0-9 _-]{1,24}?)\s*=`)
)

// Templates that carry navigation or page status, not content.
var dropTemplates = regexp.MustCompile(`(?i)^(related.*|infobox.*|lowercase.*|displaytitle.*|translationstatus|anchor|toc.*|metadata|see also|other languages|move|merge|archive|note navigation|clear|-|cleanup|stub|draft)$`)

// Templates whose text is a block of code, and those that are a remark.
var codeTemplates = map[string]bool{"bc": true, "hc": true, "rootcmd": true, "cmd": true, "usercmd": true, "gentoocmd": true, "genericcmd": true, "emerge": true, "filebox": true, "codebox": true, "kernelbox": true}
var noteTemplates = map[string]bool{"note": true, "warning": true, "tip": true, "important": true, "caution": true, "accuracy": true, "out of date": true, "expansion": true, "style": true, "remove": true}

func renderWikitext(src string) *builder {
	b := &builder{}
	s := wikiComment.ReplaceAllString(src, "")
	s = wikiNowiki.ReplaceAllStringFunc(s, func(m string) string { return shield(wikiNowiki.FindStringSubmatch(m)[1]) })
	s = wikiPre.ReplaceAllStringFunc(s, func(m string) string { return codeBlock(wikiPre.FindStringSubmatch(m)[1]) })
	s = wikiRef.ReplaceAllString(s, "")
	s = wikiLangLink.ReplaceAllString(s, "")
	s = expandTemplates(s, 0)
	renderWikiLines(b, strings.Split(s, "\n"), func(l string) string { return wikiInline(l) })
	return b
}

func wikiInline(s string) string {
	s = wikiMagic.ReplaceAllString(s, "")
	for i := 0; i < 3 && strings.Contains(s, "[["); i++ {
		s = wikiLink.ReplaceAllStringFunc(s, func(m string) string {
			p := wikiLink.FindStringSubmatch(m)
			if wikiFileLink.MatchString(p[1]) {
				return ""
			}
			if p[2] != "" {
				return p[2][strings.LastIndexByte(p[2], '|')+1:]
			}
			if _, after, ok := strings.Cut(p[1], "::"); ok { // Semantic MediaWiki property
				return after
			}
			return strings.TrimPrefix(p[1], "#")
		})
	}
	s = wikiExtLink.ReplaceAllStringFunc(s, func(m string) string {
		if p := wikiExtLink.FindStringSubmatch(m); p[2] != "" {
			return p[2]
		} else {
			return p[1]
		}
	})
	s = wikiBold.ReplaceAllString(s, "")
	s = wikiTag.ReplaceAllString(s, "")
	return unshield(html.UnescapeString(s))
}

// expandTemplates replaces {{name|args}} by its text, innermost first.
func expandTemplates(s string, depth int) string {
	if depth > 12 {
		return s
	}
	// Find all pairs in one pass, so unbalanced braces cost no rescans.
	var open []int
	end := map[int]int{}
	for i := 0; i+1 < len(s); i++ {
		switch s[i : i+2] {
		case "{{":
			open = append(open, i)
			i++
		case "}}":
			if len(open) > 0 {
				end[open[len(open)-1]] = i
				open = open[:len(open)-1]
			}
			i++
		}
	}
	var b strings.Builder
	for i := 0; i < len(s); {
		if j, ok := end[i]; ok {
			b.WriteString(template(s[i+2:j], depth))
			i = j + 2
			continue
		}
		b.WriteByte(s[i])
		i++
	}
	return b.String()
}

// splitTop splits at | outside nested {{ }} and [[ ]].
func splitTop(s string) []string {
	var out []string
	level, start := 0, 0
	for i := 0; i < len(s); i++ {
		switch {
		case strings.HasPrefix(s[i:], "{{"), strings.HasPrefix(s[i:], "[["):
			level++
			i++
		case strings.HasPrefix(s[i:], "}}"), strings.HasPrefix(s[i:], "]]"):
			level--
			i++
		case s[i] == '|' && level <= 0:
			out = append(out, s[start:i])
			start = i + 1
		}
	}
	return append(out, s[start:])
}

func template(body string, depth int) string {
	parts := splitTop(body)
	name := strings.ToLower(strings.TrimSpace(strings.ReplaceAll(parts[0], "_", " ")))
	switch name {
	case "!":
		return shield("|")
	case "=":
		return shield("=")
	}
	if dropTemplates.MatchString(name) || strings.HasPrefix(name, "#") {
		return ""
	}
	var args []string
	named := map[string]string{}
	for _, p := range parts[1:] {
		if m := namedArg.FindStringSubmatch(p); m != nil {
			v := p[len(m[0]):]
			if k := strings.ToLower(m[1]); k >= "0" && k <= "9~" && len(k) == 1 {
				args = append(args, v)
			} else if !codeTemplates[name] || k == "title" || k == "filename" || k == "output" {
				named[k] = v
			} else {
				args = append(args, p) // code that happens to contain "x ="
			}
			continue
		}
		args = append(args, p)
	}
	for i := range args {
		args[i] = expandTemplates(args[i], depth+1)
	}
	at := func(i int) string {
		if i < len(args) {
			return strings.TrimSpace(args[i])
		}
		return ""
	}
	switch {
	case name == "man":
		if at(0) != "" && at(1) != "" {
			return at(1) + "(" + at(0) + ")"
		}
		return at(1) + at(0)
	case name == "hc":
		out := "\n" + at(0) + shield(":")
		if len(args) > 1 {
			out += codeBlock(strings.Join(args[1:], shield("|")))
		}
		return out
	case codeTemplates[name]:
		head := named["filename"]
		if head == "" {
			head = named["title"]
		}
		if head != "" {
			head = "\n" + expandTemplates(head, depth+1) + shield(":")
		}
		if name == "emerge" && len(args) > 0 {
			args[0] = "emerge --ask " + strings.TrimSpace(args[0])
			args = args[:1]
		}
		text := strings.Join(args, "\n")
		if out := named["output"]; out != "" {
			text += "\n" + expandTemplates(out, depth+1)
		}
		return head + codeBlock(wikiBold.ReplaceAllString(text, ""))
	case noteTemplates[name]:
		text := strings.TrimSpace(strings.Join(args, " "))
		if strings.HasPrefix(text, "*") || strings.HasPrefix(text, "#") {
			text = "\n" + text
		}
		return "\n" + strings.ToUpper(name[:1]) + name[1:] + shield(":") + " " + text + "\n"
	case name == "link" && at(1) != "":
		return at(1)
	case len(args) == 0:
		return ""
	}
	// Inline code, package and path templates: the first argument is the text.
	return at(0)
}

// renderWikiLines handles the line structure shared by both wiki dialects:
// headings, lists, definition lists, tables and preformatted lines.
func renderWikiLines(b *builder, lines []string, inline func(string) string) {
	var para []string
	indent := 2
	flush := func() {
		if len(para) > 0 {
			b.addWrapped(indent, inline(strings.Join(para, " ")))
			para = nil
		}
		indent = 2
	}
	inTable := false
	var row []string
	endRow := func() {
		if len(row) > 0 {
			b.add(2, clip(strings.Join(row, " | "), 300), false, true)
			row = nil
		}
	}
	for _, l := range lines {
		if strings.HasPrefix(l, codeMark) {
			flush()
			b.add(4, strings.ReplaceAll(unshield(l[len(codeMark):]), "\t", "    "), false, false)
			continue
		}
		t := strings.TrimSpace(l)
		if inTable {
			switch {
			case strings.HasPrefix(t, "|}"):
				endRow()
				inTable = false
			case strings.HasPrefix(t, "|-"):
				endRow()
			case strings.HasPrefix(t, "|+"):
			case strings.HasPrefix(t, "|"), strings.HasPrefix(t, "!"):
				cells := strings.Split(strings.ReplaceAll(t[1:], "!!", "||"), "||")
				for _, c := range cells {
					if c = strings.Join(strings.Fields(inline(wikiCellAttr.ReplaceAllString(c, ""))), " "); c != "" {
						row = append(row, c)
					}
				}
			case t != "" && len(row) > 0 && len(row[len(row)-1]) < 300: // rows are clipped anyway
				row[len(row)-1] += " " + strings.Join(strings.Fields(inline(t)), " ")
			}
			continue
		}
		switch {
		case t == "" || strings.HasPrefix(t, "----"):
			flush()
		case strings.HasPrefix(t, "{|"):
			flush()
			inTable = true
		case wikiHeading.MatchString(t):
			flush()
			m := wikiHeading.FindStringSubmatch(t)
			b.section(inline(m[2]), len(m[1]) > 2)
		case strings.HasPrefix(l, " ") && !strings.HasPrefix(l, "  *"):
			flush()
			b.add(4, inline(l[1:]), false, false)
		case strings.ContainsRune("*#:;", rune(t[0])):
			flush()
			n := 0
			for n < len(t) && strings.ContainsRune("*#:;", rune(t[n])) {
				n++
			}
			text := strings.TrimSpace(t[n:])
			indent = 2 * n
			switch t[n-1] {
			case ';':
				if term, def, ok := strings.Cut(text, " : "); ok {
					b.add(indent, inline(term), true, true)
					indent += 2
					para = append(para, def)
				} else {
					b.add(indent, inline(text), true, true)
				}
			case ':':
				indent += 2
				para = append(para, text)
			default:
				para = append(para, "- "+text)
			}
		default:
			if len(para) == 0 {
				indent = 2
			}
			para = append(para, t)
		}
	}
	endRow()
	flush()
}

var (
	moinCode    = regexp.MustCompile(`(?s)\{\{\{(.*?)\}\}\}`)
	moinMacro   = regexp.MustCompile(`<<[^<>]*>>`)
	moinLink    = regexp.MustCompile(`\[\[([^\[\]|]*)(?:\|([^\[\]|]*))?(?:\|[^\[\]]*)?\]\]`)
	moinImage   = regexp.MustCompile(`\{\{[^{}]*\}\}`)
	moinAttr    = regexp.MustCompile(`<[a-z-]*(?:style|width|bg|#|:|\(|\)|\||-)[^<>]*>`)
	moinInter   = regexp.MustCompile(`\b(?:DebianPkg|DebianMan|DebianBug|AliothList|WikiPedia):`)
	moinBang    = regexp.MustCompile(`(^|\W)!([A-Z])`)
	moinHeading = regexp.MustCompile(`^(=+)\s+(.+?)\s+=+\s*$`)
	moinItem    = regexp.MustCompile(`^( +)(\*|[0-9aAiI]+\.|\.)\s+(.*)$`)
	moinDef     = regexp.MustCompile(`^( +)(\S.*?)::(?:\s+(.*))?$`)
)

func renderMoin(src string) *builder {
	b := &builder{}
	src = strings.ReplaceAll(src, "\r\n", "\n")
	src = moinCode.ReplaceAllStringFunc(src, func(m string) string {
		body := m[3 : len(m)-3]
		first, rest, multi := strings.Cut(body, "\n")
		if !multi {
			return shield(body)
		}
		if strings.HasPrefix(strings.TrimSpace(first), "#!wiki") {
			return "\n" + rest + "\n" // a styled box with normal markup
		}
		if !strings.HasPrefix(strings.TrimSpace(first), "#!") && strings.TrimSpace(first) != "" {
			rest = first + "\n" + rest
		}
		return codeBlock(rest)
	})
	inline := func(s string) string {
		s = moinMacro.ReplaceAllString(s, "")
		s = moinImage.ReplaceAllString(s, "")
		s = moinLink.ReplaceAllStringFunc(s, func(m string) string {
			p := moinLink.FindStringSubmatch(m)
			if strings.TrimSpace(p[2]) != "" {
				return p[2]
			}
			return p[1]
		})
		s = moinInter.ReplaceAllString(s, "")
		s = moinBang.ReplaceAllString(s, "$1$2")
		s = wikiBold.ReplaceAllString(s, "")
		s = strings.NewReplacer("`", "", "~-", "", "-~", "", "__", "", ",,", "").Replace(s)
		return unshield(s)
	}
	var para []string
	indent := 2
	flush := func() {
		if len(para) > 0 {
			b.addWrapped(indent, inline(strings.Join(para, " ")))
			para = nil
		}
		indent = 2
	}
	header := false
	for _, l := range strings.Split(src, "\n") {
		t := strings.TrimSpace(l)
		switch {
		case strings.HasPrefix(l, "##TAG:TRANSLATION-HEADER"):
			header = strings.HasSuffix(t, "START")
		case header, strings.HasPrefix(l, "#"):
		case strings.HasPrefix(l, codeMark):
			flush()
			b.add(4, strings.ReplaceAll(unshield(l[len(codeMark):]), "\t", "    "), false, false)
		case t == "", strings.HasPrefix(t, "----"):
			flush()
		case moinHeading.MatchString(t):
			flush()
			m := moinHeading.FindStringSubmatch(t)
			b.section(inline(m[2]), len(m[1]) > 1)
		case strings.HasPrefix(t, "||"):
			flush()
			var row []string
			for _, c := range strings.Split(strings.Trim(t, "|"), "||") {
				if c = strings.Join(strings.Fields(inline(moinAttr.ReplaceAllString(c, ""))), " "); c != "" {
					row = append(row, c)
				}
			}
			b.add(2, clip(strings.Join(row, " | "), 300), false, true)
		case moinItem.MatchString(l):
			flush()
			m := moinItem.FindStringSubmatch(l)
			indent = 2 + 2*min(len(m[1])-1, 6)
			para = append(para, "- "+m[3])
		case moinDef.MatchString(l):
			flush()
			m := moinDef.FindStringSubmatch(l)
			b.add(2, inline(m[2]), true, true)
			indent = 4
			if m[3] != "" {
				para = append(para, m[3])
			}
		default:
			para = append(para, t)
		}
	}
	flush()
	return b
}

var (
	htmlToken = regexp.MustCompile(`(?s)<!--.*?-->|<(/?)([a-zA-Z][a-zA-Z0-9]*)((?:[^<>"']|"[^"]*"|'[^']*')*)>`)
	htmlHide  = map[string]bool{"script": true, "style": true, "nav": true, "footer": true, "aside": true, "head": true, "svg": true}
)

// renderHTML converts the main content of a page: everything from the first
// <h1> to the end, without navigation.
func renderHTML(src string) *builder {
	b := &builder{}
	if i := strings.Index(src, "<h1"); i >= 0 {
		src = src[i:]
	}
	var text strings.Builder
	hidden, list, pre := "", 0, false
	block, skipItem := "", false
	flush := func() {
		s := html.UnescapeString(text.String())
		text.Reset()
		if pre {
			for _, l := range strings.Split(strings.Trim(s, "\n"), "\n") {
				b.add(4+2*list, strings.ReplaceAll(l, "\t", "    "), false, false)
			}
			return
		}
		s = strings.Join(strings.Fields(s), " ")
		if s == "" {
			return
		}
		switch block {
		case "h1", "h2":
			b.section(s, false)
		case "h3", "h4", "h5", "h6":
			b.section(s, true)
		case "dt":
			b.add(2+2*list, s, true, true)
		case "tr":
			b.add(2, clip(strings.Trim(strings.ReplaceAll(s, "| |", "|"), "| "), 300), false, true)
		default:
			if skipItem {
				s, skipItem = "- "+s, false
			}
			b.addWrapped(2+2*list, s)
		}
	}
	pos := 0
	for _, m := range htmlToken.FindAllStringSubmatchIndex(src, -1) {
		if hidden == "" {
			text.WriteString(src[pos:m[0]])
		}
		pos = m[1]
		if m[4] < 0 { // comment
			continue
		}
		closing, tag := m[3] > m[2], strings.ToLower(src[m[4]:m[5]])
		if hidden != "" {
			if closing && tag == hidden {
				hidden = ""
			}
			continue
		}
		if htmlHide[tag] {
			if !closing {
				flush()
				hidden = tag
			}
			continue
		}
		switch tag {
		case "h1", "h2", "h3", "h4", "h5", "h6", "dt", "tr", "p", "li", "dd", "div", "table", "blockquote":
			if block == "tr" && tag != "tr" && tag != "table" {
				text.WriteByte(' ') // blocks inside a table cell
				continue
			}
			flush()
			block = ""
			if !closing {
				block = tag
				skipItem = skipItem || tag == "li"
			}
		case "ul", "ol", "dl":
			flush()
			if closing {
				list = max(0, list-1)
			} else {
				list = min(6, list+1)
			}
			block = ""
		case "td", "th":
			if !closing && strings.Contains(src[m[6]:m[7]], "content") { // body of a note
				text.Reset()
				block = ""
			} else if !closing && block == "tr" {
				text.WriteString(" | ")
			}
		case "pre":
			if block == "tr" {
				continue
			}
			flush()
			pre = !closing
		case "br":
			text.WriteByte('\n')
		}
	}
	if hidden == "" {
		text.WriteString(src[pos:])
	}
	flush()
	return b
}

var bsdChapterLink = regexp.MustCompile(`<a href="?https://docs\.freebsd\.org/en/books/handbook/([a-z0-9-]+)/"?>([^<]*)</a>`)

// renderHandbookIndex lists the chapters of the FreeBSD Handbook with the
// names under which ula-doc finds them.
func renderHandbookIndex(src string) *builder {
	b := &builder{}
	b.section("Chapters", false)
	seen := map[string]bool{}
	for _, m := range bsdChapterLink.FindAllStringSubmatch(src, -1) {
		if !seen[m[1]] {
			seen[m[1]] = true
			b.add(2, m[1]+": "+html.UnescapeString(m[2]), false, true)
		}
	}
	return b
}
