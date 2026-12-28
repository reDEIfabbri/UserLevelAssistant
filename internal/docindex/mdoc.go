package docindex

import "strings"

// Enclosing mdoc macros: {open, close}. Those in mdocLine close at the end of
// their line, the others are explicit Xo/Xc style pairs.
var mdocLine = map[string][2]string{
	"Op": {"[", "]"}, "Dq": {`"`, `"`}, "Sq": {"'", "'"}, "Ql": {"'", "'"}, "Qq": {`"`, `"`}, "Pq": {"(", ")"},
	"Bq": {"[", "]"}, "Brq": {"{", "}"}, "Aq": {"<", ">"}, "In": {"<", ">"},
}
var mdocOpen = map[string]string{"Oo": "[", "Do": `"`, "So": "'", "Qo": `"`, "Po": "(", "Bo": "[", "Bro": "{", "Ao": "<", "Eo": "", "Xo": ""}
var mdocClose = map[string]string{"Oc": "]", "Dc": `"`, "Sc": "'", "Qc": `"`, "Pc": ")", "Bc": "]", "Brc": "}", "Ac": ">", "Ec": "", "Xc": ""}

// Macros that print their arguments unchanged.
var mdocPlain = map[string]bool{
	"No": true, "Li": true, "Ic": true, "Cm": true, "Ev": true, "Va": true, "Pa": true, "Er": true, "Em": true, "Sy": true, "Dv": true, "Tn": true,
	"Ad": true, "Mt": true, "An": true, "Ar": true, "Fa": true, "Ft": true, "Vt": true, "Cd": true, "Fd": true, "Ms": true, "Lb": true, "St": true,
}
var mdocWords = map[string]string{"Ux": "UNIX", "Bx": "BSD", "Ox": "OpenBSD", "Nx": "NetBSD", "Fx": "FreeBSD", "Dx": "DragonFly", "At": "AT&T UNIX", "Bt": "is currently in beta test.", "Ud": "currently under development."}

func mdocCallable(s string) bool {
	_, a := mdocLine[s]
	_, b := mdocOpen[s]
	_, c := mdocClose[s]
	_, d := mdocWords[s]
	return a || b || c || d || mdocPlain[s] || s == "Fl" || s == "Nm" || s == "Xr" || s == "Ns" || s == "Pf" || s == "Ap" || s == "Fn" || s == "Lk" || s == "Ta"
}

func (r *roff) mdocMacro(name, rest string) {
	args, quoted := splitArgs(rest)
	arg := func(i int) string {
		if i < len(args) {
			return r.unescape(args[i])
		}
		return ""
	}
	joined := func() string { return r.inline(args, quoted) }
	switch name {
	case "Dd", "Os", "Bk", "Ek", "Rs", "Re", "Tg", "Db", "Fo", "Fc":
		return
	case "Dt":
		r.title, r.titleSec = arg(0), arg(1)
	case "Sh":
		r.startSection(joined(), false)
	case "Ss":
		r.startSection(joined(), true)
	case "Pp", "Lp":
		r.flush()
	case "Sm":
		r.smOff = arg(0) == "off"
		r.noSpace = false
	case "Nd":
		r.text("- " + joined())
	case "Bd":
		r.flush()
		for _, a := range args {
			if a == "-literal" || a == "-unfilled" {
				r.nofill = true
			}
		}
	case "Ed":
		r.flush()
		r.nofill = false
	case "D1", "Dl":
		r.flush()
		r.b.add(r.indent()+2, joined(), false, true)
	case "Bl":
		r.flush()
		kind := "-tag"
		for _, a := range args {
			switch a {
			case "-tag", "-bullet", "-dash", "-hyphen", "-enum", "-item", "-column", "-diag", "-hang", "-ohang", "-inset":
				kind = a
			}
		}
		if len(r.lists) > 0 {
			r.depth++
		}
		r.lists = append(r.lists, kind)
		r.body = false
	case "El":
		r.flush()
		if n := len(r.lists); n > 0 {
			r.lists = r.lists[:n-1]
			if n > 1 && r.depth > 0 {
				r.depth--
			}
		}
		r.body = len(r.lists) > 0
	case "It":
		r.flush()
		kind := "-tag"
		if n := len(r.lists); n > 0 {
			kind = r.lists[n-1]
		}
		switch kind {
		case "-bullet", "-dash", "-hyphen", "-enum":
			r.body = true
			r.bullet = "-"
		case "-item":
			r.body = true
		case "-column":
			r.body = false
			r.b.add(r.indent(), strings.Join(strings.Fields(strings.ReplaceAll(joined(), "\t", " | ")), " "), false, true)
		default:
			r.tag(joined())
		}
	default:
		if strings.HasPrefix(name, "%") {
			r.text(joined())
			return
		}
		if !mdocCallable(name) {
			return
		}
		if name == "Nm" && r.section == "SYNOPSIS" {
			r.flush()
		}
		if name == "Nm" && r.name == "" && len(args) > 0 {
			r.name = arg(0)
		}
		glue := name == "Ns" || r.noSpace || (r.smOff && len(r.fill) > 0) || mdocClose[name] != ""
		s := r.inline(append([]string{name}, args...), append([]bool{false}, quoted...))
		if glue && len(r.fill) > 0 && !r.tagNext && !r.nofill {
			r.fill[len(r.fill)-1] += s
			return
		}
		r.text(s)
	}
}

func isCloser(s string) bool {
	switch s {
	case ".", ",", ":", ";", ")", "]", "?", "!":
		return true
	}
	return false
}

// inline formats a run of mdoc macros and words. r.noSpace is left set when
// the next line must join without a space.
func (r *roff) inline(args []string, quoted []bool) string {
	var b strings.Builder
	glue := true
	put := func(s string, closer bool) {
		if s == "" {
			return
		}
		if b.Len() > 0 && !glue && !closer && !r.smOff {
			b.WriteByte(' ')
		}
		b.WriteString(s)
		glue = false
	}
	var pending []string // closers owed at the end of the line
	mode := ""
	r.noSpace = false
	nargs := 0
	finish := func() {
		// Macros with a default when called without arguments.
		if nargs == 0 {
			switch mode {
			case "Fl":
				put("-", false)
			case "Nm":
				put(r.name, false)
			case "Ar":
				put("file ...", false)
			}
		}
		mode = ""
	}
	for i := 0; i < len(args); i++ {
		a := args[i]
		if !quoted[i] && mdocCallable(a) {
			if mode == "Fl" && nargs == 0 && a == "Fl" {
				put("-", false)
				glue = true
				nargs = 0
				continue
			}
			if mode == "Fl" && nargs == 0 && a != "Ns" {
				put("-", false)
				nargs = 1
			}
			finish()
			nargs = 0
			if p, ok := mdocLine[a]; ok {
				put(p[0], false)
				glue = true
				pending = append(pending, p[1])
				continue
			}
			if o, ok := mdocOpen[a]; ok {
				put(o, false)
				glue = true
				if o != "" {
					r.noSpace = i == len(args)-1
				}
				continue
			}
			if c, ok := mdocClose[a]; ok {
				put(c, true)
				continue
			}
			if w, ok := mdocWords[a]; ok {
				put(w, false)
				continue
			}
			switch a {
			case "Ns":
				glue = true
				r.noSpace = i == len(args)-1
			case "Ap":
				put("'", true)
				glue = true
			case "Ta":
				b.WriteString(" | ")
				glue = true
			case "Xr":
				if i+2 < len(args) && !isCloser(args[i+2]) {
					put(r.unescape(args[i+1])+"("+r.unescape(args[i+2])+")", false)
					i += 2
				}
			case "Pf":
				if i+1 < len(args) {
					put(r.unescape(args[i+1]), false)
					glue = true
					i++
				}
			case "Fn":
				if i+1 < len(args) {
					name := r.unescape(args[i+1])
					var ps []string
					j := i + 2
					for ; j < len(args) && !isCloser(args[j]) && (quoted[j] || !mdocCallable(args[j])); j++ {
						ps = append(ps, r.unescape(args[j]))
					}
					put(name+"("+strings.Join(ps, ", ")+")", false)
					i = j - 1
				}
			default:
				mode = a
			}
			continue
		}
		t := r.unescape(a)
		if !quoted[i] && isCloser(a) {
			finish()
			// Trailing punctuation goes outside [..] and quotes.
			last := true
			for _, x := range args[i:] {
				last = last && isCloser(x)
			}
			if last {
				for k := len(pending) - 1; k >= 0; k-- {
					put(pending[k], true)
				}
				pending = nil
			}
			put(t, true)
			continue
		}
		if !quoted[i] && (a == "(" || a == "[") {
			put(t, false)
			glue = true
			continue
		}
		if mode == "Fl" {
			t = "-" + t
		}
		nargs++
		put(t, false)
	}
	finish()
	for k := len(pending) - 1; k >= 0; k-- {
		put(pending[k], true)
	}
	return b.String()
}
