package main

import (
	"fmt"
	"strings"
)

// Option parsing for ula. Global options (--json, --sock) and a command's own
// options may appear anywhere on the command line; "--" ends option parsing,
// so `ula ask -- "explain the --json flag"` keeps the text literally. Unknown
// options are errors instead of silently becoming part of a goal.

// globalOpts are the options every command accepts.
type globalOpts struct {
	sock    string
	sockSet bool
	json    bool
}

// cmdSpec lists a command's own options: name -> takes a value.
type cmdSpec map[string]bool

// parsedArgs is the result for one command.
type parsedArgs struct {
	global globalOpts
	cmd    string
	flags  map[string]string // option name -> value ("" for booleans)
	pos    []string          // positional arguments, in order
}

func (p parsedArgs) has(name string) bool { _, ok := p.flags[name]; return ok }

// parseArgs splits argv (without the program name). specs maps a command to
// its options; a command missing from specs takes no options of its own and
// passes everything else through as positional (used by secret/auth, which
// parse their own options).
func parseArgs(argv []string, specs map[string]cmdSpec) (parsedArgs, error) {
	p := parsedArgs{flags: map[string]string{}}
	var spec cmdSpec
	ownParsing := false
	literal := false
	for i := 0; i < len(argv); i++ {
		a := argv[i]
		if literal || a == "-" || !strings.HasPrefix(a, "-") {
			if p.cmd == "" && !literal {
				p.cmd = a
				var ok bool
				spec, ok = specs[a]
				ownParsing = !ok
				continue
			}
			p.pos = append(p.pos, a)
			continue
		}
		if a == "--" {
			literal = true
			if ownParsing {
				p.pos = append(p.pos, a)
			}
			continue
		}
		name, value, hasValue := strings.Cut(strings.TrimLeft(a, "-"), "=")
		switch name {
		case "json":
			if hasValue {
				return p, fmt.Errorf("--json takes no value")
			}
			p.global.json = true
			continue
		case "sock":
			if !hasValue {
				if i+1 >= len(argv) {
					return p, fmt.Errorf("--sock needs a path")
				}
				i++
				value = argv[i]
			}
			p.global.sock, p.global.sockSet = value, true
			continue
		case "h", "help":
			return p, errHelp
		}
		if ownParsing {
			p.pos = append(p.pos, a)
			continue
		}
		takesValue, known := spec[name]
		if !known {
			if p.cmd == "" {
				return p, fmt.Errorf("unknown option %s", a)
			}
			return p, fmt.Errorf("unknown option %s for 'ula %s' (use -- before text that starts with -)", a, p.cmd)
		}
		switch {
		case takesValue && !hasValue:
			if i+1 >= len(argv) {
				return p, fmt.Errorf("--%s needs a value", name)
			}
			i++
			value = argv[i]
		case !takesValue && hasValue:
			return p, fmt.Errorf("--%s takes no value", name)
		}
		p.flags[name] = value
	}
	return p, nil
}

var errHelp = fmt.Errorf("help requested")
