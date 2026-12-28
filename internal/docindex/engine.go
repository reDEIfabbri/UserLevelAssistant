package docindex

import (
	"bytes"
	"compress/bzip2"
	"compress/gzip"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode/utf8"
)

const (
	maxSourceBytes = 4 << 20   // uncompressed size of one page or package's docs
	maxCacheDocs   = 8         // rendered documents kept
	maxCacheBytes  = 512 << 10 // and their total size
	maxCandidates  = 40        // names a search may return before ranking is cut
)

// Exit codes returned to ula-doc (the helper contract in ula_sandbox.h).
const (
	CodeOK      = 0
	CodeErr     = 1
	CodeUsage   = 2
	CodePolicy  = 3
	CodeUnavail = 4
)

// Error carries the exit code ula-doc should use.
type Error struct {
	Code int
	Msg  string
}

func (e *Error) Error() string { return e.Msg }

func errf(code int, format string, args ...any) error {
	return &Error{Code: code, Msg: fmt.Sprintf(format, args...)}
}

// Request is one JSON line sent by ula-doc over doc-proxy.sock.
type Request struct {
	Op      string `json:"op"`            // man, info, doc, search or wiki (Engine.Wiki)
	Source  string `json:"src,omitempty"` // wiki source
	Topic   string `json:"topic"`
	Sec     string `json:"sec,omitempty"` // manual section, e.g. "5"
	Section string `json:"section,omitempty"`
	Match   string `json:"match,omitempty"`
	Lines   string `json:"lines,omitempty"`
}

// ParseRequest decodes and checks a request line.
func ParseRequest(line string) (Request, error) {
	var q Request
	dec := json.NewDecoder(strings.NewReader(line))
	dec.DisallowUnknownFields()
	if err := dec.Decode(&q); err != nil {
		return q, errf(CodeUsage, "malformed request")
	}
	for _, s := range []string{q.Op, q.Source, q.Topic, q.Sec, q.Section, q.Match, q.Lines} {
		if len(s) > 160 || strings.ContainsFunc(s, func(r rune) bool { return r < 0x20 || r == 0x7f || r == utf8.RuneError }) {
			return q, errf(CodeUsage, "argument too long or not printable")
		}
	}
	if q.Topic == "" {
		return q, errf(CodeUsage, "missing topic")
	}
	return q, nil
}

// Engine finds, renders and caches manuals. Nothing is read before the first
// request.
type Engine struct {
	ManRoots  []string
	InfoRoots []string
	DocRoots  []string
	Online    *Online // nil: no online pages

	mu    sync.Mutex
	cache []cached // most recently used last
}

type cached struct {
	key string
	doc *Document
}

// New returns an Engine for the standard manual directories.
func New() *Engine {
	return &Engine{
		ManRoots:  []string{"/usr/local/share/man", "/usr/local/man", "/usr/share/man"},
		InfoRoots: []string{"/usr/local/share/info", "/usr/share/info"},
		DocRoots:  []string{"/usr/local/share/doc", "/usr/share/doc"},
	}
}

var (
	pageName = regexp.MustCompile(`^[A-Za-z0-9_.+:@\[-]{1,128}$`)
	manSec   = regexp.MustCompile(`^[0-9n][a-z0-9]{0,8}$`)
)

// Handle answers a man, info, doc or search request.
func (e *Engine) Handle(q Request) (string, error) {
	if q.Op == "search" {
		return e.search(q.Topic)
	}
	if !pageName.MatchString(q.Topic) || strings.HasPrefix(q.Topic, ".") || strings.HasPrefix(q.Topic, "-") {
		return "", errf(CodeUsage, "invalid name %q (one page, node file or package name, no path)", q.Topic)
	}
	// One lookup at a time: rendering is short, and this bounds memory.
	e.mu.Lock()
	defer e.mu.Unlock()
	var d *Document
	var also string
	var err error
	switch q.Op {
	case "man":
		if q.Sec != "" && !manSec.MatchString(q.Sec) {
			return "", errf(CodeUsage, "invalid manual section %q", q.Sec)
		}
		d, also, err = e.man(q.Topic, q.Sec)
	case "info":
		d, err = e.info(q.Topic)
	case "doc":
		d, err = e.doc(q.Topic)
	default:
		return "", errf(CodeUsage, "unknown request %q", q.Op)
	}
	if err != nil {
		return "", err
	}
	return d.answer(q, also)
}

// confine returns the resolved path of a regular, world-readable file, if it
// lies below one of the roots after following symlinks. ulad reads on behalf
// of UID ula, so it must not hand out files ula could not read itself.
func confine(path string, roots []string) (string, os.FileInfo, bool) {
	real, err := filepath.EvalSymlinks(path)
	if err != nil {
		return "", nil, false
	}
	inside := false
	for _, root := range roots {
		if rr, err := filepath.EvalSymlinks(root); err == nil && strings.HasPrefix(real, rr+string(filepath.Separator)) {
			inside = true
			break
		}
	}
	if !inside {
		return "", nil, false
	}
	fi, err := os.Stat(real)
	if err != nil || !fi.Mode().IsRegular() || fi.Mode().Perm()&0o004 == 0 {
		return "", nil, false
	}
	return real, fi, true
}

// readFile reads a confined file, decompressing .gz and .bz2.
func readFile(real string, limit int) (string, error) {
	f, err := os.Open(real)
	if err != nil {
		return "", errf(CodeUnavail, "cannot read %s", filepath.Base(real))
	}
	defer f.Close()
	var rd io.Reader = f
	switch filepath.Ext(real) {
	case ".gz":
		zr, err := gzip.NewReader(f)
		if err != nil {
			return "", errf(CodeErr, "%s: damaged gzip file", filepath.Base(real))
		}
		rd = zr
	case ".bz2":
		rd = bzip2.NewReader(f)
	case ".xz", ".zst", ".lzma":
		return "", errf(CodeUnavail, "%s: %s compression is not supported", filepath.Base(real), filepath.Ext(real))
	}
	data, err := io.ReadAll(io.LimitReader(rd, int64(limit)+1))
	if err != nil {
		return "", errf(CodeErr, "%s: %v", filepath.Base(real), err)
	}
	if len(data) > limit {
		return "", errf(CodeUnavail, "%s is larger than %d KiB", filepath.Base(real), limit>>10)
	}
	return toUTF8(data), nil
}

// toUTF8 keeps valid UTF-8 and reads anything else as Latin-1. Control
// characters except tab, newline and the info separator are dropped.
func toUTF8(data []byte) string {
	latin := !utf8.Valid(data)
	var b strings.Builder
	b.Grow(len(data))
	add := func(r rune) {
		if (r < 0x20 && r != '\n' && r != '\t' && r != 0x1f) || (r >= 0x7f && r < 0xa0) || (r >= 0x202a && r <= 0x202e) || (r >= 0x2066 && r <= 0x2069) {
			return
		}
		b.WriteRune(r)
	}
	if latin {
		for _, c := range data {
			add(rune(c))
		}
	} else {
		for _, r := range string(data) {
			add(r)
		}
	}
	return b.String()
}

func (e *Engine) cachedDoc(key string, build func() (*Document, error)) (*Document, error) {
	for i, c := range e.cache {
		if c.key == key {
			e.cache = append(append(e.cache[:i:i], e.cache[i+1:]...), c)
			return c.doc, nil
		}
	}
	d, err := build()
	if err != nil {
		return nil, err
	}
	if d.size <= maxCacheBytes {
		e.cache = append(e.cache, cached{key, d})
		total := 0
		for _, c := range e.cache {
			total += c.doc.size
		}
		for len(e.cache) > maxCacheDocs || total > maxCacheBytes {
			total -= e.cache[0].doc.size
			e.cache[0] = cached{}
			e.cache = e.cache[1:]
		}
	}
	return d, nil
}

func fileKey(kind, real string, fi os.FileInfo) string {
	return kind + "\x00" + real + "\x00" + strconv.FormatInt(fi.Size(), 10) + "\x00" + fi.ModTime().UTC().Format(time.RFC3339Nano)
}

// manSections orders sections by how often they matter when configuring a host.
var manSections = []string{"1", "8", "5", "7", "4", "6", "9", "2", "3"}

func sectionRank(sec string) int {
	for i, s := range manSections {
		if sec == s {
			return i
		}
	}
	for i, s := range manSections {
		if strings.HasPrefix(sec, s) {
			return 10 + i
		}
	}
	return 30
}

type manFile struct{ path, sec string }

var manFileExt = regexp.MustCompile(`^\.([0-9n][a-z0-9_+-]*)(\.(gz|bz2|xz|zst|lzma))?$`)

func (e *Engine) manFiles(name, sec string) []manFile {
	var found []manFile
	seen := map[string]bool{}
	for _, root := range e.ManRoots {
		dirs, _ := os.ReadDir(root)
		for _, dir := range dirs {
			ds := strings.TrimPrefix(dir.Name(), "man")
			if ds == dir.Name() || !manSec.MatchString(ds) || (sec != "" && ds[0] != sec[0]) {
				continue
			}
			files, _ := os.ReadDir(filepath.Join(root, dir.Name()))
			i := sort.Search(len(files), func(i int) bool { return files[i].Name() >= name+"." })
			for ; i < len(files) && strings.HasPrefix(files[i].Name(), name+"."); i++ {
				m := manFileExt.FindStringSubmatch(files[i].Name()[len(name):])
				if m == nil || seen[m[1]] || (sec != "" && sec != m[1] && sec != ds) {
					continue
				}
				seen[m[1]] = true
				found = append(found, manFile{filepath.Join(root, dir.Name(), files[i].Name()), m[1]})
			}
		}
	}
	sort.SliceStable(found, func(i, j int) bool { return sectionRank(found[i].sec) < sectionRank(found[j].sec) })
	return found
}

func (e *Engine) man(name, sec string) (*Document, string, error) {
	files := e.manFiles(name, sec)
	if len(files) == 0 && sec == "" {
		// "sshd_config.5" is a common way to write a page.
		if i := strings.LastIndexByte(name, '.'); i > 0 && manSec.MatchString(name[i+1:]) {
			name, sec = name[:i], name[i+1:]
			files = e.manFiles(name, sec)
		}
	}
	if len(files) == 0 {
		what := name
		if sec != "" {
			what += "(" + sec + ")"
		}
		return nil, "", errf(CodeErr, "no manual page %s on this host%s", what, e.similar(name))
	}
	var lastErr error
	for i, f := range files {
		real, fi, ok := confine(f.path, e.ManRoots)
		if !ok {
			lastErr = errf(CodeUnavail, "manual page %s(%s) is not readable", name, f.sec)
			continue
		}
		d, err := e.cachedDoc(fileKey("man:"+name+"("+f.sec+")", real, fi), func() (*Document, error) {
			src, err := e.manSource(real, 0)
			if err != nil {
				return nil, err
			}
			b, _, _ := renderRoff(src, func(name string) (string, bool) {
				next, ok := e.soTarget(real, name)
				if !ok {
					return "", false
				}
				text, err := readFile(next, maxSourceBytes)
				return text, err == nil
			})
			if len(b.lines) == 0 {
				return nil, errf(CodeErr, "manual page %s(%s) has no readable text", name, f.sec)
			}
			return b.document("man:" + name + "(" + f.sec + ")"), nil
		})
		if err != nil {
			lastErr = err
			continue
		}
		var also []string
		for j, o := range files {
			if j != i && len(also) < 5 {
				also = append(also, o.sec)
			}
		}
		return d, strings.Join(also, ","), nil
	}
	return nil, "", lastErr
}

var soRequest = regexp.MustCompile(`(?m)^\.so\s+(\S+)`)

// manSource reads a page, following a ".so man1/other.1" stub.
func (e *Engine) manSource(real string, depth int) (string, error) {
	src, err := readFile(real, maxSourceBytes)
	if err != nil {
		return "", err
	}
	m := soRequest.FindStringSubmatch(src)
	if m == nil || len(src) > 2048 || strings.Contains(src, "\n.SH") || strings.Contains(src, "\n.Sh") {
		return src, nil
	}
	if depth >= 4 {
		return "", errf(CodeErr, "too many .so redirects")
	}
	next, ok := e.soTarget(real, m[1])
	if !ok {
		return "", errf(CodeErr, "page redirects to %s, which is not installed", filepath.Base(m[1]))
	}
	return e.manSource(next, depth+1)
}

// soTarget finds the file a ".so" request names, relative to the manual root.
func (e *Engine) soTarget(real, name string) (string, bool) {
	target := filepath.Clean("/" + name)
	bases := append([]string{filepath.Dir(filepath.Dir(real)), filepath.Dir(real)}, e.ManRoots...)
	for _, base := range bases {
		for _, ext := range []string{"", ".gz", ".bz2"} {
			if next, _, ok := confine(filepath.Join(base, target)+ext, e.ManRoots); ok {
				return next, true
			}
		}
	}
	return "", false
}

// info reads <name>.info and its split parts; every node becomes a section.
func (e *Engine) info(name string) (*Document, error) {
	for _, root := range e.InfoRoots {
		for _, ext := range []string{".info.gz", ".info", ".gz", ".info.bz2"} {
			real, fi, ok := confine(filepath.Join(root, name+ext), e.InfoRoots)
			if !ok || name == "dir" {
				continue
			}
			return e.cachedDoc(fileKey("info", real, fi), func() (*Document, error) {
				src, err := readFile(real, maxSourceBytes)
				if err != nil {
					return nil, err
				}
				if strings.Contains(src, "\x1f\nIndirect:") {
					stem, suffix := name+".info", ""
					if e := filepath.Ext(ext); e != ".info" {
						suffix = e
					}
					var all strings.Builder
					for n := 1; ; n++ {
						part, _, ok := confine(filepath.Join(root, fmt.Sprintf("%s-%d%s", stem, n, suffix)), e.InfoRoots)
						if !ok {
							break
						}
						text, err := readFile(part, maxSourceBytes-all.Len())
						if err != nil {
							return nil, err
						}
						all.WriteString(text)
						all.WriteString("\n")
					}
					src = all.String()
				}
				b := renderInfo(src)
				if len(b.sections) == 0 {
					return nil, errf(CodeErr, "info file %s has no nodes", name)
				}
				return b.document("info:" + name), nil
			})
		}
	}
	return nil, errf(CodeErr, "no info file %s on this host (give the file name, e.g. coreutils, then --section \"<node>\")", name)
}

var (
	infoNode = regexp.MustCompile(`\bNode: ([^,\t\n]+)`)
	infoRule = regexp.MustCompile(`^[*=.-]{3,}$`)
)

func renderInfo(src string) *builder {
	b := &builder{}
	for _, chunk := range strings.Split(src, "\x1f") {
		head, body, _ := strings.Cut(strings.TrimLeft(chunk, "\n"), "\n")
		m := infoNode.FindStringSubmatch(head)
		if m == nil || !strings.HasPrefix(head, "File:") {
			continue
		}
		b.section(m[1], false)
		para := true
		for _, l := range strings.Split(body, "\n") {
			l = strings.ReplaceAll(strings.TrimRight(l, " \t"), "\t", "        ")
			t := strings.TrimLeft(l, " ")
			if t == "" {
				para = true
				continue
			}
			if infoRule.MatchString(t) {
				continue
			}
			in := len(l) - len(t)
			// Entry heads are quoted ('-v') or a definition (" -- Command: x").
			tag := in <= 1 && (strings.HasPrefix(t, "'") || strings.HasPrefix(t, "‘") || strings.HasPrefix(t, "-- "))
			b.add(1+in, t, tag, para)
			para = false
		}
	}
	return b
}

var docFile = regexp.MustCompile(`(?i)^(readme|news|changes|faq|install|todo|howto|[^.].*\.(txt|md|rst))`)

// doc joins the text files directly below /usr/share/doc/<pkg>; every file
// becomes a section and every Markdown heading a subsection.
func (e *Engine) doc(pkg string) (*Document, error) {
	found := false
	for _, root := range e.DocRoots {
		dir := filepath.Join(root, pkg)
		entries, err := os.ReadDir(dir)
		if err != nil {
			continue
		}
		found = true
		type file struct {
			name, real string
			readme     bool
		}
		var files []file
		key := "doc:" + pkg
		for _, en := range entries {
			n := en.Name()
			if !docFile.MatchString(n) || strings.Contains(strings.ToLower(n), "changelog") {
				continue
			}
			real, fi, ok := confine(filepath.Join(dir, n), e.DocRoots)
			if !ok {
				continue
			}
			files = append(files, file{n, real, strings.HasPrefix(strings.ToLower(n), "readme")})
			key = fileKey(key, real, fi)
		}
		if len(files) == 0 {
			continue
		}
		sort.SliceStable(files, func(i, j int) bool { return files[i].readme && !files[j].readme })
		return e.cachedDoc(key, func() (*Document, error) {
			b := &builder{}
			left := maxSourceBytes / 4
			for _, f := range files {
				text, err := readFile(f.real, left)
				if err != nil {
					continue // too large or unsupported: leave it out
				}
				left -= len(text)
				renderText(b, f.name, text)
			}
			if len(b.lines) == 0 {
				return nil, errf(CodeUnavail, "documentation of %s has no text file that can be read", pkg)
			}
			return b.document("doc:" + pkg), nil
		})
	}
	if found {
		return nil, errf(CodeErr, "/usr/share/doc/%s has no README or text files", pkg)
	}
	return nil, errf(CodeErr, "no documentation directory for package %s", pkg)
}

func renderText(b *builder, name, text string) {
	b.section(name, false)
	para, fence := true, false
	for _, l := range strings.Split(text, "\n") {
		l = strings.ReplaceAll(strings.TrimRight(l, " \t\r"), "\t", "    ")
		t := strings.TrimLeft(l, " ")
		if t == "" {
			para = true
			continue
		}
		if strings.HasPrefix(t, "```") {
			fence = !fence
			continue
		}
		if h := strings.TrimLeft(t, "#"); !fence && len(h) < len(t) && strings.HasPrefix(h, " ") && len(l) == len(t) && isMarkdown(name) {
			b.section(h, true)
			para = true
			continue
		}
		if infoRule.MatchString(t) {
			continue
		}
		b.add(2+len(l)-len(t), t, false, para)
		para = false
	}
}

func isMarkdown(name string) bool { return strings.Contains(strings.ToLower(name), ".md") }

// names lists installed manuals whose name satisfies ok, best matches first.
func (e *Engine) names(want string, ok func(string) bool) []string {
	type hit struct {
		show string
		rank int
	}
	var hits []hit
	seen := map[string]bool{}
	add := func(name, show string, extra int) {
		if !ok(name) || seen[show] {
			return
		}
		seen[show] = true
		rank := 3
		switch n := strings.ToLower(name); {
		case n == want:
			rank = 0
		case strings.HasPrefix(n, want):
			rank = 1
		case strings.HasSuffix(n, want):
			rank = 2
		}
		hits = append(hits, hit{show, rank*100 + extra})
	}
	for _, root := range e.ManRoots {
		dirs, _ := os.ReadDir(root)
		for _, dir := range dirs {
			ds := strings.TrimPrefix(dir.Name(), "man")
			if ds == dir.Name() || !manSec.MatchString(ds) {
				continue
			}
			files, _ := os.ReadDir(filepath.Join(root, dir.Name()))
			for _, f := range files {
				n := f.Name()
				for _, x := range []string{".gz", ".bz2", ".xz", ".zst", ".lzma"} {
					n = strings.TrimSuffix(n, x)
				}
				if i := strings.LastIndexByte(n, '.'); i > 0 {
					add(n[:i], "man "+n[:i]+" "+n[i+1:], sectionRank(n[i+1:]))
				}
			}
		}
	}
	for _, root := range e.InfoRoots {
		files, _ := os.ReadDir(root)
		for _, f := range files {
			if name, rest, ok := strings.Cut(f.Name(), ".info"); ok && !strings.HasPrefix(rest, "-") {
				add(name, "info "+name, 40)
			}
		}
	}
	for _, root := range e.DocRoots {
		dirs, _ := os.ReadDir(root)
		for _, f := range dirs {
			add(f.Name(), "doc "+f.Name(), 50)
		}
	}
	sort.Slice(hits, func(i, j int) bool {
		if hits[i].rank != hits[j].rank {
			return hits[i].rank < hits[j].rank
		}
		return hits[i].show < hits[j].show
	})
	out := make([]string, len(hits))
	for i, h := range hits {
		out[i] = h.show
	}
	return out
}

func (e *Engine) similar(name string) string {
	want := strings.ToLower(name)
	hits := e.names(want, func(n string) bool { return strings.Contains(strings.ToLower(n), want) })
	if len(hits) == 0 {
		return ""
	}
	if len(hits) > 5 {
		hits = hits[:5]
	}
	return "; similar: " + strings.Join(hits, ", ")
}

func (e *Engine) search(pat string) (string, error) {
	re, err := compile(pat)
	if err != nil {
		return "", err
	}
	e.mu.Lock()
	defer e.mu.Unlock()
	hits := e.names(strings.ToLower(pat), re.MatchString)
	if len(hits) == 0 {
		return "", errf(CodeErr, "no manual, info file or package documentation with a name matching %q (descriptions are not searched)", pat)
	}
	total := len(hits)
	if total > maxCandidates {
		hits = hits[:maxCandidates]
	}
	var b strings.Builder
	fmt.Fprintf(&b, "[DOC search %q names=%d] first: %s\n", pat, total, hits[0])
	line := ""
	for _, h := range hits {
		if line != "" && len(line)+len(h)+3 > wrapWidth {
			b.WriteString(line + "\n")
			line = ""
		}
		if line != "" {
			line += " | "
		}
		line += h
	}
	b.WriteString(line + "\n")
	fmt.Fprintf(&b, "[%d of %d; matches names only, not descriptions | read one: ula-doc %s]\n", len(hits), total, hits[0])
	return b.String(), nil
}

func compile(pat string) (*regexp.Regexp, error) {
	re, err := regexp.Compile("(?i)" + pat)
	if err != nil {
		return nil, errf(CodeUsage, "invalid pattern %q", pat)
	}
	if re.MatchString("") {
		return nil, errf(CodeUsage, "pattern %q matches everything", pat)
	}
	return re, nil
}

// AsError returns the exit code and message for an error from this package.
func AsError(err error) (int, string) {
	var e *Error
	if errors.As(err, &e) {
		return e.Code, e.Msg
	}
	return CodeErr, "documentation lookup failed"
}

// Reply frames an answer for doc-proxy.sock: "DOC <exit code>\n" and the text.
func Reply(text string, err error) []byte {
	if err != nil {
		code, msg := AsError(err)
		return []byte(fmt.Sprintf("DOC %d\n%s\n", code, msg))
	}
	var b bytes.Buffer
	b.WriteString("DOC 0\n")
	b.WriteString(text)
	return b.Bytes()
}
