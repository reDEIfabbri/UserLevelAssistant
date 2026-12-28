package docindex

import (
	"regexp"
	"strconv"
	"strings"
)

// roff renders man(7) and mdoc(7) source to a builder. It covers the macros
// and escapes manual pages use, not troff: no registers or traps. Macros a page
// defines itself are expanded, except those that replace a man(7) macro.
type roff struct {
	b        *builder
	mdoc     bool
	fill     []string // pending words of the current paragraph
	nofill   bool
	depth    int    // nesting of .RS / lists
	body     bool   // inside the body of a tagged entry
	tagNext  bool   // the next text is an entry head (.TP)
	bullet   string // prefix for the next paragraph (.IP \(bu)
	heading  string // "SH"/"SS" with its text on the next line
	lastOne  int    // index+1 of a one-line paragraph just written (docbook entry heads)
	strs     map[string]string
	macros   map[string][]string // .de bodies
	nargs    int                 // argument count of the macro being expanded
	level    int                 // macro and .so nesting
	expanded int
	steps    int    // source lines processed, macro bodies included
	hold     string // text whose line ended in \c
	include  func(name string) (string, bool)
	elseOK   []bool

	// mdoc state
	name     string
	section  string
	lists    []string
	smOff    bool
	noSpace  bool
	inTable  bool
	title    string
	titleSec string
}

const (
	maxSteps    = 400000 // stops macro and .so loops that grow without end
	maxLevel    = 10
	maxExpanded = 8 << 20 // bytes produced by macro expansion
)

// renderRoff renders a page. include returns the source of a ".so" file; it
// may be nil.
func renderRoff(src string, include func(string) (string, bool)) (*builder, string, string) {
	r := &roff{b: &builder{}, strs: map[string]string{"R": "(R)", "Tm": "(TM)", "lq": `"`, "rq": `"`, "C+": "C++", "--": "-", "L\"": `"`, "R\"": `"`, "C`": "", "C'": "", "Aq": "'"}, macros: map[string][]string{}, include: include}
	r.mdoc = isMdoc(src)
	lines := strings.Split(strings.ReplaceAll(src, "\r\n", "\n"), "\n")
	r.run(lines)
	r.flush()
	return r.b, r.title, r.titleSec
}

var mdocStart = regexp.MustCompile(`(?m)^\.\s*(Dd|Dt|TH)\b`)

func isMdoc(src string) bool {
	m := mdocStart.FindStringSubmatch(src)
	return m != nil && m[1] != "TH"
}

func (r *roff) run(lines []string) {
	for i := 0; i < len(lines); i++ {
		if r.steps++; r.steps > maxSteps {
			return
		}
		line := lines[i]
		// A trailing backslash continues the line.
		for strings.HasSuffix(line, `\`) && !strings.HasSuffix(line, `\\`) && i+1 < len(lines) {
			i++
			line = line[:len(line)-1] + lines[i]
		}
		if line == "" {
			if !r.nofill {
				r.flush()
			}
			continue
		}
		if line[0] != '.' && line[0] != '\'' {
			r.source(line)
			continue
		}
		body := strings.TrimLeft(line[1:], " \t")
		if body == "" || strings.HasPrefix(body, `\"`) || body == "." {
			continue
		}
		name, rest := splitMacro(body)
		switch name {
		case "de", "de1", "am", "am1", "ig", "dei", "ami":
			if c := strings.Index(rest, `\"`); c >= 0 {
				rest = rest[:c]
			}
			f := strings.Fields(rest)
			end := "."
			if name == "ig" {
				if len(f) > 0 {
					end = f[0]
				}
			} else {
				if len(f) > 1 {
					end = f[1]
				}
			}
			start := i + 1
			for i++; i < len(lines); i++ {
				if l := strings.TrimRight(lines[i], " \t"); strings.HasPrefix(l, ".") && strings.TrimSpace(l[1:]) == end {
					break
				}
			}
			if name != "ig" && len(f) > 0 {
				r.macros[f[0]] = lines[min(start, len(lines)):min(i, len(lines))]
			}
		case "if", "ie", "el":
			i = r.conditional(name, rest, lines, i)
		case "TS":
			i = r.table(lines, i+1)
		case "so":
			if f := strings.Fields(rest); len(f) > 0 && r.include != nil && r.level < maxLevel {
				if src, ok := r.include(f[0]); ok {
					r.level++
					r.run(strings.Split(src, "\n"))
					r.level--
				}
			}
		case "EQ":
			for i++; i < len(lines) && !strings.HasPrefix(lines[i], ".EN"); i++ {
			}
		default:
			r.macro(name, rest)
		}
	}
}

// conditional handles .if/.ie/.el including \{ ... \} blocks and returns the
// index of the last line it consumed.
func (r *roff) conditional(name, rest string, lines []string, i int) int {
	var ok bool
	rest = strings.TrimLeft(rest, " \t")
	if name == "el" {
		if n := len(r.elseOK); n > 0 {
			ok = r.elseOK[n-1]
			r.elseOK = r.elseOK[:n-1]
		}
	} else {
		ok, rest = r.evalCondition(rest)
		if name == "ie" {
			r.elseOK = append(r.elseOK, !ok)
		}
	}
	rest = strings.TrimLeft(rest, " \t")
	if !strings.HasPrefix(rest, `\{`) {
		if ok && rest != "" {
			r.run([]string{rest})
		}
		return i
	}
	depth := 1
	var block []string
	line := strings.TrimSuffix(rest[2:], `\`)
	for {
		opens, closes := strings.Count(line, `\{`), strings.Count(line, `\}`)
		depth += opens - closes
		if depth <= 0 {
			block = append(block, strings.TrimRight(strings.TrimSuffix(strings.TrimSpace(line), `\}`), "."))
			break
		}
		block = append(block, line)
		i++
		if i >= len(lines) {
			break
		}
		line = lines[i]
	}
	if ok {
		r.run(block)
	}
	return i
}

var numCond = regexp.MustCompile(`^(\d+)(?:(>=|<=|>|<|==?)(\d+))?`)

func (r *roff) evalCondition(s string) (bool, string) {
	neg := false
	for strings.HasPrefix(s, "!") {
		neg = !neg
		s = s[1:]
	}
	val := false
	for _, reg := range []string{`\n(.$`, `\n[.$]`} {
		if strings.HasPrefix(s, reg) {
			s = strconv.Itoa(r.nargs) + s[len(reg):]
		}
	}
	switch {
	case s == "":
		return false, ""
	case strings.HasPrefix(s, `\n(.g`), strings.HasPrefix(s, `\n[.g]`):
		val = true // groff-compatible
		s = cutToken(s)
	case strings.HasPrefix(s, "n ") || strings.HasPrefix(s, `n\{`) || strings.HasPrefix(s, "n."):
		val, s = true, s[1:]
	case strings.HasPrefix(s, "t ") || strings.HasPrefix(s, `t\{`) || strings.HasPrefix(s, "t."):
		s = s[1:]
	case s[0] == '\'' || s[0] == '"':
		q := s[:1]
		if p := strings.SplitN(s[1:], q, 3); len(p) == 3 {
			val, s = p[0] == p[1], p[2]
		} else {
			s = cutToken(s)
		}
	case numCond.MatchString(s):
		m := numCond.FindStringSubmatch(s)
		a, _ := strconv.Atoi(m[1])
		b, _ := strconv.Atoi(m[3])
		switch m[2] {
		case ">":
			val = a > b
		case "<":
			val = a < b
		case ">=":
			val = a >= b
		case "<=":
			val = a <= b
		case "=", "==":
			val = a == b
		default:
			val = a > 0
		}
		s = s[len(m[0]):]
	default:
		s = cutToken(s)
	}
	return val != neg, s
}

func cutToken(s string) string {
	if i := strings.IndexAny(s, " \t"); i >= 0 {
		return s[i:]
	}
	return ""
}

func splitMacro(s string) (string, string) {
	i := strings.IndexAny(s, " \t\\")
	if i < 0 {
		return s, ""
	}
	if s[i] == '\\' {
		return s[:i], s[i:]
	}
	return s[:i], strings.TrimLeft(s[i+1:], " \t")
}

// splitArgs splits macro arguments, honoring double quotes. quoted reports
// which ones were quoted (mdoc does not call quoted macro names).
func splitArgs(s string) (args []string, quoted []bool) {
	for i := 0; i < len(s); {
		for i < len(s) && (s[i] == ' ' || s[i] == '\t') {
			i++
		}
		if i >= len(s) || strings.HasPrefix(s[i:], `\"`) {
			break
		}
		var b strings.Builder
		if s[i] == '"' {
			i++
			for i < len(s) {
				if s[i] == '"' {
					if i+1 < len(s) && s[i+1] == '"' {
						b.WriteByte('"')
						i += 2
						continue
					}
					i++
					break
				}
				b.WriteByte(s[i])
				i++
			}
			args, quoted = append(args, b.String()), append(quoted, true)
			continue
		}
		for i < len(s) && s[i] != ' ' && s[i] != '\t' {
			if s[i] == '\\' && i+1 < len(s) {
				b.WriteByte(s[i])
				i++
			}
			b.WriteByte(s[i])
			i++
		}
		args, quoted = append(args, b.String()), append(quoted, false)
	}
	return args, quoted
}

func (r *roff) indent() int {
	n := 2 + 2*r.depth
	if r.body {
		n += 2
	}
	return n
}

// source adds a text line. One that ends in \c continues without a space.
func (r *roff) source(line string) {
	if strings.HasSuffix(line, `\c`) {
		r.hold += r.unescape(line)
		return
	}
	r.text(r.unescape(line))
}

// expand runs a macro the page defined.
func (r *roff) expand(name string, args []string) {
	if r.level >= maxLevel {
		return
	}
	all := strings.Join(args, " ")
	var body []string
	for _, l := range r.macros[name] {
		l = macroArg.ReplaceAllStringFunc(l, func(m string) string {
			switch c := m[len(m)-1]; {
			case c == '*' || c == '@':
				return all
			case int(c-'0') <= len(args) && c != '0':
				return args[c-'1']
			}
			return ""
		})
		if r.expanded += len(l); r.expanded > maxExpanded {
			return
		}
		body = append(body, strings.ReplaceAll(l, `\\`, `\`))
	}
	saved := r.nargs
	r.nargs = len(args)
	r.level++
	r.run(body)
	r.level--
	r.nargs = saved
}

var macroArg = regexp.MustCompile(`\\{1,2}\$[0-9*@]`)

// text adds running text, already unescaped.
func (r *roff) text(s string) {
	if r.hold != "" {
		s = r.hold + s
		r.hold = ""
	}
	if r.heading != "" {
		h := r.heading
		r.heading = ""
		r.startSection(s, h == "SS")
		return
	}
	if r.tagNext {
		r.tagNext = false
		r.tag(s)
		return
	}
	if r.nofill {
		r.lastOne = 0
		r.b.add(r.indent(), strings.ReplaceAll(s, "\t", "    "), false, false)
		return
	}
	if strings.HasPrefix(s, " ") {
		r.flush() // a leading space breaks the line in roff
	}
	if strings.TrimSpace(s) != "" {
		r.fill = append(r.fill, s)
	}
}

func (r *roff) tag(s string) {
	r.flush()
	r.body = false
	r.b.add(r.indent(), strings.Join(strings.Fields(s), " "), true, true)
	r.lastOne = 0
	r.body = true
}

func (r *roff) flush() {
	if h := r.hold; h != "" {
		r.hold = ""
		r.text(h)
	}
	if len(r.fill) == 0 {
		return
	}
	text := strings.Join(r.fill, " ")
	r.fill = nil
	if r.bullet != "" {
		text = r.bullet + " " + text
		r.bullet = ""
	}
	before := len(r.b.lines)
	r.b.addWrapped(r.indent(), text)
	r.lastOne = 0
	if len(r.b.lines) == before+1 {
		r.lastOne = before + 1
	}
}

func (r *roff) startSection(name string, sub bool) {
	r.flush()
	r.depth, r.body, r.tagNext, r.nofill, r.bullet, r.lastOne = 0, false, false, false, "", 0
	r.lists = nil
	r.b.section(name, sub)
	if !sub {
		r.section = strings.ToUpper(strings.TrimSpace(name))
	}
}

// joined adds the text of a font macro, whose last argument may end in \c.
func (r *roff) joined(rest, s string) {
	if strings.HasSuffix(rest, `\c`) {
		r.hold += s
		return
	}
	r.text(s)
}

// builtin macros keep their man(7) meaning even if a page redefines them.
var builtin = map[string]bool{
	"TH": true, "SH": true, "SS": true, "PP": true, "P": true, "LP": true, "HP": true, "Sp": true, "TP": true, "TQ": true, "IP": true, "RS": true, "RE": true,
	"EX": true, "EE": true, "Vb": true, "Ve": true, "B": true, "I": true, "R": true, "SM": true, "SB": true, "BI": true, "BR": true, "IB": true, "IR": true,
	"RB": true, "RI": true, "SY": true, "OP": true, "YS": true, "UR": true, "UE": true, "MT": true, "ME": true, "MR": true, "IX": true, "URL": true, "MTO": true,
}

var bulletTag = regexp.MustCompile(`^([•*o·-]|\(?[0-9]{1,2}[.)]?|[a-z][.)])$`)

func (r *roff) macro(name, rest string) {
	switch name {
	case "ds":
		n, v := splitMacro(rest)
		r.strs[n] = r.unescape(strings.TrimPrefix(v, `"`))
		return
	case "br", "sp", "ce", "ti", "in", "bp":
		r.flush()
		return
	case "nf":
		r.flush()
		r.nofill = true
		return
	case "fi":
		r.flush()
		r.nofill = false
		return
	case "nop":
		r.text(r.unescape(rest))
		return
	}
	if r.mdoc {
		r.mdocMacro(name, rest)
		return
	}
	raw, _ := splitArgs(rest)
	if r.macros[name] != nil && !builtin[name] {
		r.expand(name, raw)
		return
	}
	args := make([]string, len(raw))
	for i, a := range raw {
		args[i] = r.unescape(a)
	}
	arg := func(i int) string {
		if i < len(args) {
			return args[i]
		}
		return ""
	}
	switch name {
	case "TH":
		r.title, r.titleSec = arg(0), arg(1)
	case "SH", "SS":
		if len(args) == 0 {
			r.heading = name
			return
		}
		r.startSection(strings.Join(args, " "), name == "SS")
	case "PP", "P", "LP", "HP":
		r.flush()
		r.body, r.tagNext, r.lastOne = false, false, 0
	case "Sp":
		r.flush()
	case "TP", "TQ":
		r.flush()
		r.tagNext = true
	case "IP":
		r.flush()
		r.lastOne = 0
		switch t := strings.TrimSpace(arg(0)); {
		case t == "":
			r.body = true
		case bulletTag.MatchString(t):
			r.body = true
			r.bullet = t
			if !strings.ContainsAny(t, "0123456789.)") {
				r.bullet = "-"
			}
		default:
			r.tag(t)
		}
	case "RS":
		r.flush()
		// DocBook writes an entry as a one-line paragraph followed by .RS.
		if n := r.lastOne; n > 0 && n == len(r.b.lines) && !r.body {
			r.b.lines[n-1].Tag = true
		}
		r.lastOne = 0
		r.depth++
		r.body = false
	case "RE":
		r.flush()
		if r.depth > 0 {
			r.depth--
		}
		r.body, r.lastOne = false, 0
	case "EX", "Vb":
		r.flush()
		r.nofill = true
	case "EE", "Ve":
		r.flush()
		r.nofill = false
	case "B", "I", "R", "SM", "SB":
		if len(args) > 0 {
			r.joined(rest, strings.Join(args, " "))
		}
	case "BI", "BR", "IB", "IR", "RB", "RI":
		if len(args) > 0 {
			r.joined(rest, strings.Join(args, ""))
		}
	case "SY":
		r.flush()
		r.text(arg(0))
	case "OP":
		r.text("[" + strings.Join(args, " ") + "]")
	case "YS":
		r.flush()
	case "UR", "MT":
		if arg(0) != "" {
			r.text("<" + arg(0) + ">")
		}
	case "URL", "MTO":
		if t := strings.TrimSpace(arg(1)); t != "" {
			r.text(t + " <" + arg(0) + ">" + arg(2))
		} else {
			r.text(arg(0) + arg(2))
		}
	case "UE", "ME":
		if arg(0) != "" {
			r.text(arg(0))
		}
	case "MR":
		r.text(arg(0) + "(" + arg(1) + ")" + arg(2))
	}
	// Anything else is ignored, as groff does with unknown requests.
}

// table renders tbl(1) rows as "a | b | c" and returns the index of .TE.
func (r *roff) table(lines []string, i int) int {
	r.flush()
	sep := "\t"
	inFormat := true
	var row string
	block := false
	for ; i < len(lines); i++ {
		l := lines[i]
		if strings.HasPrefix(l, ".TE") {
			return i
		}
		if strings.HasPrefix(l, ".T&") {
			inFormat = true
			continue
		}
		if inFormat {
			t := strings.TrimSpace(l)
			if strings.HasSuffix(t, ";") {
				if _, after, ok := strings.Cut(t, "tab("); ok && after != "" {
					sep = after[:1]
				}
			} else if strings.HasSuffix(t, ".") {
				inFormat = false
			}
			continue
		}
		if block {
			if strings.HasPrefix(l, "T}") {
				block = false
				row += l[2:]
			} else {
				if strings.HasPrefix(l, ".") {
					name, rest := splitMacro(l[1:])
					if len(name) > 2 || name != strings.ToUpper(name) || name == "PP" || name == "RS" || name == "RE" {
						continue
					}
					args, _ := splitArgs(rest)
					glue := " "
					if len(name) == 2 {
						glue = ""
					}
					l = strings.Join(args, glue)
				}
				row += " " + strings.ReplaceAll(l, sep, " ")
				continue
			}
		} else {
			if strings.HasPrefix(l, ".") || l == "_" || l == "=" {
				continue
			}
			row = l
		}
		if strings.HasSuffix(row, "T{") {
			row = strings.TrimSuffix(row, "T{")
			block = true
			continue
		}
		var cells []string
		for _, c := range strings.Split(row, sep) {
			if c = strings.Join(strings.Fields(r.unescape(c)), " "); c != "" && c != "_" && c != `\^` {
				cells = append(cells, c)
			}
		}
		r.b.add(r.indent(), strings.Join(cells, " | "), false, true)
		row = ""
	}
	return i
}

var glyphs = map[string]string{
	"aq": "'", "cq": "'", "oq": "'", "dq": `"`, "lq": `"`, "rq": `"`, "Lq": `"`, "Rq": `"`, "ga": "`", "ha": "^", "ti": "~",
	"rs": `\`, "sl": "/", "bu": "•", "em": "-", "en": "-", "hy": "-", "mi": "-", "ba": "|", "bv": "|", "or": "|", "at": "@", "sh": "#",
	"Do": "$", "co": "(C)", "rg": "(R)", "tm": "(TM)", "->": "->", "<-": "<-", "rA": "=>", "la": "<", "ra": ">", "lB": "[", "rB": "]",
	"lC": "{", "rC": "}", "<=": "<=", ">=": ">=", "!=": "!=", "==": "==", "+-": "+/-", "mu": "x", "di": "/", "de": "°", "ua": "^", "da": "v",
	"fo": "<", "fc": ">", "ff": "ff", "fi": "fi", "fl": "fl", "Fi": "ffi", "Fl": "ffl", "ss": "ß", "eu": "EUR", "Po": "GBP", "sc": "§", "if": "inf",
	"va": "|", "br": "|", "ul": "_", "ru": "_", "sq": "[]", "OK": "ok", "pl": "+", "eq": "=", "aa": "'", "u2010": "-", "u2013": "-", "u2014": "-",
	"*m": "u", "mc": "u", "12": "1/2", "14": "1/4", "34": "3/4",
}

var unicodeGlyph = regexp.MustCompile(`^u([0-9A-Fa-f]{4,6})$`)

// unescape resolves the escapes that produce text and drops the others.
func (r *roff) unescape(s string) string { return r.unescapeDepth(s, 0) }

func (r *roff) unescapeDepth(s string, depth int) string {
	if !strings.Contains(s, `\`) {
		return s
	}
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' {
			b.WriteByte(s[i])
			continue
		}
		i++
		if i >= len(s) {
			break
		}
		c := s[i]
		// name reads a one-character, (xx or [xxx] operand after the escape.
		name := func() string {
			if i+1 >= len(s) {
				return ""
			}
			i++
			switch s[i] {
			case '(':
				if i+2 < len(s) {
					i += 2
					return s[i-1 : i+1]
				}
				i = len(s)
				return ""
			case '[':
				end := strings.IndexByte(s[i:], ']')
				if end < 0 {
					i = len(s)
					return ""
				}
				n := s[i+1 : i+end]
				i += end
				return n
			}
			return s[i : i+1]
		}
		glyph := func(n string) {
			if g, ok := glyphs[n]; ok {
				b.WriteString(g)
			} else if m := unicodeGlyph.FindStringSubmatch(n); m != nil {
				b.WriteRune(parseHexRune(m[1]))
			}
		}
		switch c {
		case '"', '#':
			return b.String()
		case '-':
			b.WriteByte('-')
		case 'e', '\\':
			b.WriteByte('\\')
		case ' ', '~', '0':
			b.WriteByte(' ')
		case 't':
			b.WriteByte('\t')
		case '\'':
			b.WriteByte('\'')
		case '`':
			b.WriteByte('`')
		case '.':
			b.WriteByte('.')
		case '(', '[':
			i--
			glyph(name())
		case 'C':
			if q := quoted(s, &i); q != "" {
				glyph(q)
			}
		case 'N':
			if q := quoted(s, &i); q != "" {
				n := 0
				for _, ch := range q {
					if ch >= '0' && ch <= '9' && n < 1000 {
						n = n*10 + int(ch-'0')
					}
				}
				if n >= 32 && n < 127 {
					b.WriteByte(byte(n))
				}
			}
		case '*':
			if v := r.strs[name()]; depth < 4 {
				b.WriteString(r.unescapeDepth(v, depth+1))
			}
		case 'f', 'F', 'm', 'M', 'n', 'g', 'k', 'Y', 'V', 'O':
			if (c == 'n') && i+1 < len(s) && (s[i+1] == '+' || s[i+1] == '-') {
				i++
			}
			name()
		case 's':
			if i+1 < len(s) && (s[i+1] == '+' || s[i+1] == '-') {
				i++
			}
			if i+1 < len(s) && s[i+1] == '\'' {
				quoted(s, &i)
			} else {
				name()
			}
		case 'h', 'v', 'w', 'l', 'L', 'D', 'X', 'x', 'S', 'H', 'A', 'B', 'b', 'o', 'Z', 'R':
			quoted(s, &i)
		case '$':
			name()
		case 'E':
			b.WriteByte('\\')
		default:
			// \& \| \^ \/ \, \% \: \c \) \z \u \d \p \r \{ \} print nothing.
			if !strings.ContainsRune("&|^/,%:c)zudpr{}!?a", rune(c)) {
				b.WriteByte(c)
			}
		}
	}
	return b.String()
}

func parseHexRune(h string) rune {
	var v rune
	for _, c := range strings.ToLower(h) {
		v <<= 4
		if c >= 'a' {
			v += c - 'a' + 10
		} else {
			v += c - '0'
		}
	}
	if v < 0x20 || (v >= 0x7f && v < 0xa0) {
		return ' '
	}
	return v
}

// quoted reads the 'xxx' operand of an escape; *i is on the escape letter.
func quoted(s string, i *int) string {
	if *i+1 >= len(s) {
		return ""
	}
	q := s[*i+1]
	end := strings.IndexByte(s[*i+2:], q)
	if end < 0 {
		*i = len(s)
		return ""
	}
	out := s[*i+2 : *i+2+end]
	*i += 2 + end
	return out
}
