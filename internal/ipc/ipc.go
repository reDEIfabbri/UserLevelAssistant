package ipc

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"net"
	"net/http"
	"os"
	"os/user"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"ula/internal/docindex"
)

// PeerAuthPolicy restricts Unix socket clients using kernel SO_PEERCRED UID/GID checks.
type PeerAuthPolicy struct {
	AllowSelf     bool
	AllowedUsers  []string
	AllowedGroups []string
}

type peerAuthListener struct {
	inner       net.Listener
	allowSelf   bool
	selfUID     uint32
	allowedUIDs map[uint32]bool
	allowedGIDs map[uint32]bool
}

func resolvePeerAuth(policy PeerAuthPolicy) (allowedUIDs, allowedGIDs map[uint32]bool, hasCrossUser bool) {
	allowedUIDs = make(map[uint32]bool)
	allowedGIDs = make(map[uint32]bool)
	selfUID := uint32(os.Geteuid())

	for _, uname := range policy.AllowedUsers {
		u, err := user.Lookup(uname)
		if err != nil {
			continue
		}
		if uid64, err := strconv.ParseUint(u.Uid, 10, 32); err == nil {
			uid := uint32(uid64)
			allowedUIDs[uid] = true
			if uid != selfUID {
				hasCrossUser = true
			}
		}
	}
	for _, gname := range policy.AllowedGroups {
		g, err := user.LookupGroup(gname)
		if err != nil {
			continue
		}
		if gid64, err := strconv.ParseUint(g.Gid, 10, 32); err == nil {
			allowedGIDs[uint32(gid64)] = true
			hasCrossUser = true
		}
	}
	return allowedUIDs, allowedGIDs, hasCrossUser
}

func (l *peerAuthListener) Accept() (net.Conn, error) {
	for {
		conn, err := l.inner.Accept()
		if err != nil {
			return nil, err
		}
		if l.isAuthorized(conn) {
			return conn, nil
		}
		_ = conn.Close()
	}
}

func (l *peerAuthListener) Close() error {
	return l.inner.Close()
}

func (l *peerAuthListener) Addr() net.Addr {
	return l.inner.Addr()
}

func (l *peerAuthListener) isAuthorized(conn net.Conn) bool {
	uc, ok := conn.(*net.UnixConn)
	if !ok {
		return false
	}
	raw, err := uc.SyscallConn()
	if err != nil {
		return false
	}
	var uid, gid uint32
	var credErr error
	if cErr := raw.Control(func(fd uintptr) {
		uid, gid, credErr = peerCred(fd)
	}); cErr != nil || credErr != nil {
		return false
	}
	if uid == 0 {
		return true
	}
	if l.allowSelf && uid == l.selfUID {
		return true
	}
	if l.allowedUIDs[uid] || l.allowedGIDs[gid] {
		return true
	}
	if len(l.allowedGIDs) > 0 {
		if u, err := user.LookupId(strconv.FormatUint(uint64(uid), 10)); err == nil {
			if gids, err := u.GroupIds(); err == nil {
				for _, gs := range gids {
					if gid64, err := strconv.ParseUint(gs, 10, 32); err == nil {
						if l.allowedGIDs[uint32(gid64)] {
							return true
						}
					}
				}
			}
		}
	}
	return false
}

// DocEntry stores curated offline documentation outlines returned by doc-proxy.sock.
type DocEntry struct {
	Host     string
	URL      string
	Sections []string
	Summary  string
}

var allowedDocHosts = map[string]string{
	"arch":    "wiki.archlinux.org",
	"debian":  "wiki.debian.org",
	"gentoo":  "wiki.gentoo.org",
	"freebsd": "docs.freebsd.org",
}

var curatedDocs = map[string]DocEntry{
	"arch:pipewire": {
		Host: "wiki.archlinux.org",
		URL:  "https://wiki.archlinux.org/title/PipeWire",
		Sections: []string{
			"1 Installation",
			"2 Audio",
			"3 Configuration",
			"4 Troubleshooting",
		},
		Summary: "ArchWiki PipeWire guide: install pipewire, wireplumber, pipewire-alsa, pipewire-pulse; enable user services systemctl --user enable --now pipewire pipewire-pulse wireplumber.",
	},
	"arch:networkmanager": {
		Host: "wiki.archlinux.org",
		URL:  "https://wiki.archlinux.org/title/NetworkManager",
		Sections: []string{
			"1 Installation",
			"2 Usage",
			"3 Wi-Fi Configuration",
			"4 DNS and resolv.conf",
		},
		Summary: "ArchWiki NetworkManager guide: manage connections via nmcli; store PSK credentials protected via {{ULA_SECRET:*}} vault templates.",
	},
	"debian:systemd": {
		Host: "wiki.debian.org",
		URL:  "https://wiki.debian.org/systemd",
		Sections: []string{
			"1 Overview",
			"2 Managing Services",
			"3 Journald Logs",
		},
		Summary: "Debian systemd guide: inspect units with systemctl status and logs via journalctl -u <unit>.",
	},
}

// DocProxy serves worker requests over doc-proxy.sock while enforcing the doc host allowlist.
type DocProxy struct {
	sockPath string
	listener net.Listener
	wg       sync.WaitGroup
	engine   *docindex.Engine
	scrub    func(string) string
	slots    chan struct{}
}

// DocOptions configures the documentation proxy. Zero values are usable.
type DocOptions struct {
	// Engine reads the manuals installed on this host (default: docindex.New).
	Engine *docindex.Engine
	// Scrub is the DLP scrubber: a query it would change is refused, and
	// every answer passes through it.
	Scrub func(string) string
}

func StartDocProxy(ctx context.Context, sockPath string) (*DocProxy, error) {
	return StartDocProxyWithAuth(ctx, sockPath, PeerAuthPolicy{AllowSelf: true}, DocOptions{})
}

func StartDocProxyWithAuth(ctx context.Context, sockPath string, policy PeerAuthPolicy, opts DocOptions) (*DocProxy, error) {
	if err := os.MkdirAll(filepath.Dir(sockPath), 0o755); err != nil {
		return nil, err
	}
	_ = os.Remove(sockPath)
	ln, err := net.Listen("unix", sockPath)
	if err != nil {
		return nil, err
	}
	allowedUIDs, allowedGIDs, hasCrossUser := resolvePeerAuth(policy)
	mode := os.FileMode(0o660)
	if hasCrossUser {
		mode = 0o666
	}
	if err := os.Chmod(sockPath, mode); err != nil {
		ln.Close()
		return nil, err
	}
	authLn := &peerAuthListener{
		inner:       ln,
		allowSelf:   policy.AllowSelf,
		selfUID:     uint32(os.Geteuid()),
		allowedUIDs: allowedUIDs,
		allowedGIDs: allowedGIDs,
	}
	p := &DocProxy{sockPath: sockPath, listener: authLn, engine: opts.Engine, scrub: opts.Scrub, slots: make(chan struct{}, 8)}
	if p.engine == nil {
		p.engine = docindex.New()
	}
	if p.scrub == nil {
		p.scrub = func(s string) string { return s }
	}
	p.wg.Add(1)
	go p.serve(ctx)
	return p, nil
}

func (p *DocProxy) Close() error {
	err := p.listener.Close()
	p.wg.Wait()
	_ = os.Remove(p.sockPath)
	return err
}

func (p *DocProxy) serve(ctx context.Context) {
	defer p.wg.Done()
	go func() {
		<-ctx.Done()
		_ = p.listener.Close()
	}()
	for {
		conn, err := p.listener.Accept()
		if err != nil {
			return
		}
		p.wg.Add(1)
		go func(c net.Conn) {
			defer p.wg.Done()
			defer c.Close()
			p.slots <- struct{}{}
			defer func() { <-p.slots }()
			p.handleConn(c)
		}(conn)
	}
}

func (p *DocProxy) handleConn(conn net.Conn) {
	// A client that never finishes its line or never reads must not hold a slot.
	_ = conn.SetReadDeadline(time.Now().Add(5 * time.Second))
	sc := bufio.NewScanner(conn)
	sc.Buffer(make([]byte, 0, 1024), 4096)
	if !sc.Scan() {
		return
	}
	resp := p.answer(strings.TrimSpace(sc.Text()))
	_ = conn.SetWriteDeadline(time.Now().Add(5 * time.Second))
	_, _ = conn.Write(resp)
}

// answer handles both framings: one JSON object per line from ula-doc,
// answered with "DOC <exit code>\n<text>", and the older "WIKI ..." line.
func (p *DocProxy) answer(line string) []byte {
	if !strings.HasPrefix(line, "{") {
		if p.scrub(line) != line {
			return []byte("ERR query contains a protected value\n")
		}
		return []byte(p.scrub(HandleDocQuery(line)))
	}
	q, err := docindex.ParseRequest(line)
	if err != nil {
		return docindex.Reply("", err)
	}
	for _, s := range []string{q.Source, q.Topic, q.Sec, q.Section, q.Match, q.Lines} {
		if p.scrub(s) != s {
			return docindex.Reply("", &docindex.Error{Code: docindex.CodePolicy, Msg: "SECURITY_DENY: query contains a protected value"})
		}
	}
	var text string
	if q.Op == "wiki" {
		text, err = p.wikiAnswer(q)
	} else {
		text, err = p.engine.Handle(q)
	}
	return []byte(p.scrub(string(docindex.Reply(text, err))))
}

// wikiAnswer serves a page of a documentation site. If it is not cached and
// cannot be fetched, the curated outline is used where there is one.
func (p *DocProxy) wikiAnswer(q docindex.Request) (string, error) {
	if _, ok := docindex.WebHost(q.Source); !ok {
		return "", &docindex.Error{Code: docindex.CodePolicy, Msg: fmt.Sprintf("SECURITY_DENY: doc source %q is not on the allowlist", q.Source)}
	}
	text, err := p.engine.Wiki(q)
	if err == nil {
		return text, nil
	}
	var known *docindex.Error
	if errors.As(err, &known) && known.Code != docindex.CodeUnavail {
		return "", err
	}
	topic := strings.Join(strings.Fields(q.Topic), "_")
	if _, ok := curatedDocs[q.Source+":"+strings.ToLower(topic)]; ok && q.Match == "" && q.Lines == "" {
		section := q.Section
		if section == "" {
			section = "TOC"
		}
		resp := HandleDocQuery("WIKI " + q.Source + " " + topic + " " + section)
		if msg, isErr := strings.CutPrefix(resp, "ERR "); isErr {
			return "", &docindex.Error{Code: docindex.CodeErr, Msg: strings.TrimSpace(msg)}
		}
		return resp + "[built-in summary only: " + strings.TrimPrefix(err.Error(), "UNAVAILABLE: ") + "]\n", nil
	}
	if errors.Is(err, docindex.ErrNotCached) {
		return "", &docindex.Error{Code: docindex.CodeUnavail, Msg: fmt.Sprintf("UNAVAILABLE: %s page %q is %v; use man, info or doc", q.Source, topic, err)}
	}
	return "", err
}

// HandleDocQuery processes `WIKI <src> <topic> <section|TOC>` safely within the host allowlist.
func HandleDocQuery(line string) string {
	fields := strings.Fields(line)
	if len(fields) < 3 || strings.ToUpper(fields[0]) != "WIKI" {
		return "ERR expected: WIKI <src> <topic> [section|TOC]\n"
	}
	src := strings.ToLower(fields[1])
	_, ok := allowedDocHosts[src]
	if !ok {
		return fmt.Sprintf("ERR doc source %q rejected by doc-proxy allowlist\n", fields[1])
	}
	topic := strings.ToLower(strings.Trim(fields[2], `"`))
	section := "TOC"
	if len(fields) >= 4 {
		section = strings.Join(fields[3:], " ")
	}

	key := src + ":" + topic
	entry, found := curatedDocs[key]
	if !found {
		// Only curated outlines exist; never pretend there is more.
		return fmt.Sprintf("ERR no curated page for %s %q; available: %s\n", src, topic, curatedTopics(src))
	}
	if strings.EqualFold(section, "TOC") || section == "" {
		return fmt.Sprintf("OK host=%s url=%s\nTOC:\n- %s\nSummary: %s\n",
			entry.Host, entry.URL, strings.Join(entry.Sections, "\n- "), entry.Summary)
	}
	name, ok := matchSection(entry.Sections, section)
	if !ok {
		return fmt.Sprintf("ERR %s %q has no section %q; sections: %s\n", src, topic, section, strings.Join(entry.Sections, "; "))
	}
	// Section text is not cached, only the page summary.
	return fmt.Sprintf("OK host=%s url=%s section=%q cached=summary-only\n%s\n",
		entry.Host, entry.URL, name, entry.Summary)
}

// curatedTopics lists the curated topics of one source, for error messages.
func curatedTopics(src string) string {
	var topics []string
	for key := range curatedDocs {
		if s, t, ok := strings.Cut(key, ":"); ok && s == src {
			topics = append(topics, t)
		}
	}
	if len(topics) == 0 {
		return "(none)"
	}
	sort.Strings(topics)
	return strings.Join(topics, ", ")
}

// matchSection accepts a section number ("3") or a case-insensitive name or
// full heading ("Configuration", "3 Configuration").
func matchSection(sections []string, want string) (string, bool) {
	want = strings.TrimSpace(want)
	for _, sec := range sections {
		num, name, _ := strings.Cut(sec, " ")
		if want == num || strings.EqualFold(want, name) || strings.EqualFold(want, sec) {
			return sec, true
		}
	}
	return "", false
}

// UnixHTTPServer binds an HTTP handler onto a dedicated Unix domain socket.
type UnixHTTPServer struct {
	sockPath string
	listener net.Listener
	srv      *http.Server
}

func StartUnixHTTP(sockPath string, mode os.FileMode, handler http.Handler) (*UnixHTTPServer, error) {
	return StartUnixHTTPWithAuth(sockPath, mode, PeerAuthPolicy{AllowSelf: true}, handler)
}

func StartUnixHTTPWithAuth(sockPath string, defaultMode os.FileMode, policy PeerAuthPolicy, handler http.Handler) (*UnixHTTPServer, error) {
	if err := os.MkdirAll(filepath.Dir(sockPath), 0o750); err != nil {
		return nil, err
	}
	_ = os.Remove(sockPath)
	ln, err := net.Listen("unix", sockPath)
	if err != nil {
		return nil, err
	}
	allowedUIDs, allowedGIDs, hasCrossUser := resolvePeerAuth(policy)
	mode := defaultMode
	if hasCrossUser {
		mode = 0o666
	}
	if err := os.Chmod(sockPath, mode); err != nil {
		ln.Close()
		return nil, err
	}
	authLn := &peerAuthListener{
		inner:       ln,
		allowSelf:   policy.AllowSelf,
		selfUID:     uint32(os.Geteuid()),
		allowedUIDs: allowedUIDs,
		allowedGIDs: allowedGIDs,
	}
	srv := &http.Server{Handler: handler}
	go func() {
		_ = srv.Serve(authLn)
	}()
	return &UnixHTTPServer{
		sockPath: sockPath,
		listener: authLn,
		srv:      srv,
	}, nil
}

func (u *UnixHTTPServer) Close(ctx context.Context) error {
	err := u.srv.Shutdown(ctx)
	_ = os.Remove(u.sockPath)
	return err
}

// NewUnixClient returns an HTTP client configured to dial a specific Unix socket path.
func NewUnixClient(sockPath string) *http.Client {
	return &http.Client{
		Transport: &http.Transport{
			DialContext: func(ctx context.Context, _, _ string) (net.Conn, error) {
				var d net.Dialer
				return d.DialContext(ctx, "unix", sockPath)
			},
		},
	}
}
