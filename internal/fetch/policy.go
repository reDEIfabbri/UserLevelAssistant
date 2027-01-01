// Package fetch implements the operator-configured download policy for the
// AI worker, whose own network egress is dropped by the Layer 4 firewall.
//
// ulad (GID ula-net, the only process allowed out) enforces one policy for
// two paths:
//
//   - Proxy: an HTTP forward proxy on loopback (default 127.0.0.1:3142) used
//     by root package jobs (apt, pacman) that ula-tierc-broker runs. The
//     firewall lets root processes in ula-worker.slice reach it; UID ula
//     (the AI) cannot.
//   - Download: the ula-fetch tool, which ulad executes itself and which
//     stores files under the worker workspace (AUR snapshots, sources,
//     firmware).
//
// Configured in the [fetch] section of /etc/ula/config.toml.
package fetch

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"net"
	"net/url"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

// Modes, from most to least restrictive.
const (
	ModeOff       = "off"       // no downloads at all
	ModeAllowlist = "allowlist" // only allowed_hosts (e.g. company mirrors)
	ModeSources   = "sources"   // hosts of configured apt/pacman sources + allowed_hosts
	ModeAny       = "any"       // any public host (internal addresses stay blocked)
)

// Config is the [fetch] section.
type Config struct {
	Mode           string
	AllowedHosts   []string // exact names, "*.example.com" (subdomains), or IP literals
	AllowedPorts   []int    // destination ports for both HTTP and CONNECT
	AllowPlainHTTP bool     // allow http:// (apt/pacman verify signatures; set false to require TLS)
	MaxBytes       int64    // per request/download cap
	ProxyListen    string   // "" disables the package proxy
	EtcRoot        string   // where to discover package sources (tests override)
	AskUnlisted    bool     // mode "any": ula-fetch asks the operator unless the host is in allowed_hosts
}

// DefaultConfig is used when config.toml has no [fetch] section.
func DefaultConfig() Config {
	return Config{
		Mode:           ModeSources,
		AllowedPorts:   []int{80, 443},
		AllowPlainHTTP: true,
		MaxBytes:       512 << 20,
		ProxyListen:    "127.0.0.1:3142",
		EtcRoot:        "/etc",
	}
}

// ParseConfigFile reads the [fetch] section of a TOML-like config file on top
// of base. Unknown keys are ignored; a missing file returns base unchanged.
func ParseConfigFile(path string, base Config) (Config, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return base, nil
		}
		return base, err
	}
	return ParseConfig(string(data), base)
}

// ParseConfig is ParseConfigFile for the text of a config file.
func ParseConfig(data string, base Config) (Config, error) {
	cfg := base
	section := ""
	for _, raw := range strings.Split(data, "\n") {
		line := strings.TrimSpace(raw)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
			section = strings.TrimSpace(line[1 : len(line)-1])
			continue
		}
		if section != "fetch" {
			continue
		}
		if i := strings.Index(line, " #"); i >= 0 {
			line = strings.TrimSpace(line[:i])
		}
		k, v, ok := strings.Cut(line, "=")
		if !ok {
			continue
		}
		k, v = strings.TrimSpace(k), strings.TrimSpace(v)
		switch k {
		case "mode":
			m := strings.ToLower(unquote(v))
			switch m {
			case ModeOff, ModeAllowlist, ModeSources, ModeAny:
				cfg.Mode = m
			default:
				return cfg, fmt.Errorf("[fetch] mode %q: want off, allowlist, sources or any", m)
			}
		case "allowed_hosts":
			cfg.AllowedHosts = nil
			for _, h := range parseList(v) {
				if h = normalizeHost(h); h != "" {
					cfg.AllowedHosts = append(cfg.AllowedHosts, h)
				}
			}
		case "allowed_ports":
			cfg.AllowedPorts = nil
			for _, p := range parseList(v) {
				n, err := strconv.Atoi(p)
				if err != nil || n <= 0 || n > 65535 {
					return cfg, fmt.Errorf("[fetch] allowed_ports: bad port %q", p)
				}
				cfg.AllowedPorts = append(cfg.AllowedPorts, n)
			}
		case "allow_plain_http":
			cfg.AllowPlainHTTP = strings.EqualFold(unquote(v), "true") || v == "1"
		case "ask_unlisted":
			// Strict: a typo must not silently turn the question off.
			switch v {
			case "true":
				cfg.AskUnlisted = true
			case "false":
				cfg.AskUnlisted = false
			default:
				return cfg, fmt.Errorf("[fetch] ask_unlisted: want true or false, got %q", v)
			}
		case "max_bytes":
			n, err := strconv.ParseInt(unquote(v), 10, 64)
			if err != nil || n <= 0 {
				return cfg, fmt.Errorf("[fetch] max_bytes: bad value %q", v)
			}
			cfg.MaxBytes = n
		case "proxy_listen":
			cfg.ProxyListen = unquote(v)
		}
	}
	return cfg, nil
}

func unquote(v string) string { return strings.Trim(strings.TrimSpace(v), `"'`) }

func parseList(v string) []string {
	v = strings.TrimSpace(v)
	v = strings.TrimPrefix(v, "[")
	v = strings.TrimSuffix(v, "]")
	var out []string
	for _, item := range strings.Split(v, ",") {
		if item = unquote(item); item != "" {
			out = append(out, item)
		}
	}
	return out
}

func normalizeHost(h string) string {
	h = strings.ToLower(strings.TrimSpace(h))
	h = strings.TrimSuffix(h, ".")
	h = strings.TrimPrefix(strings.TrimSuffix(h, "]"), "[")
	return h
}

// Scrubber is the subset of the DLP scrubber the policy needs.
type Scrubber interface {
	Scrub(string) string
	ContainsSecret(string) bool
}

// Policy decides which destinations may be fetched.
type Policy struct {
	cfg      Config
	scrubber Scrubber

	mu        sync.Mutex
	srcHosts  map[string]bool
	srcLoaded time.Time
}

// NewPolicy builds a policy. scrubber may be nil (no DLP check).
func NewPolicy(cfg Config, scrubber Scrubber) *Policy {
	if cfg.EtcRoot == "" {
		cfg.EtcRoot = "/etc"
	}
	if cfg.MaxBytes <= 0 {
		cfg.MaxBytes = DefaultConfig().MaxBytes
	}
	return &Policy{cfg: cfg, scrubber: scrubber}
}

// Config returns the effective configuration.
func (p *Policy) Config() Config { return p.cfg }

// SourceHosts lists, sorted, the hosts the system's package sources name
// (the hosts mode "sources" allows besides allowed_hosts).
func (p *Policy) SourceHosts() []string {
	hosts := p.sourceHosts()
	out := make([]string, 0, len(hosts))
	for h := range hosts {
		out = append(out, h)
	}
	sort.Strings(out)
	return out
}

// Enabled reports whether any fetching is allowed.
func (p *Policy) Enabled() bool { return p.cfg.Mode != ModeOff }

// ErrDenied wraps every policy refusal.
var ErrDenied = errors.New("FETCH_DENY")

func deny(format string, a ...any) error {
	return fmt.Errorf("%w: %s", ErrDenied, fmt.Sprintf(format, a...))
}

// Decision is the result of a successful Check.
type Decision struct {
	// Explicit is true when the host is named in allowed_hosts or in the
	// system package sources. Only explicit hosts may resolve to internal
	// (loopback/private/link-local) addresses.
	Explicit bool
}

// Check validates one destination. rawURL is checked by the DLP scrubber so
// vault secrets cannot be smuggled out in a path or query string.
func (p *Policy) Check(scheme, host string, port int, rawURL string) (Decision, error) {
	if p.cfg.Mode == ModeOff {
		return Decision{}, deny("fetching is disabled ([fetch] mode = off)")
	}
	scheme = strings.ToLower(scheme)
	switch scheme {
	case "https":
	case "http":
		if !p.cfg.AllowPlainHTTP {
			return Decision{}, deny("plain http is disabled ([fetch] allow_plain_http = false)")
		}
	default:
		return Decision{}, deny("scheme %q is not allowed", scheme)
	}
	if !p.portAllowed(port) {
		return Decision{}, deny("port %d is not in [fetch] allowed_ports", port)
	}
	host = normalizeHost(host)
	if host == "" {
		return Decision{}, deny("empty host")
	}
	if p.scrubber != nil && rawURL != "" && p.scrubber.Scrub(rawURL) != rawURL {
		return Decision{}, deny("URL contains a vault secret or credential pattern")
	}
	explicit := matchHost(host, p.cfg.AllowedHosts)
	if !explicit && p.cfg.Mode == ModeSources {
		explicit = p.sourceHosts()[host]
	}
	switch {
	case explicit:
		return Decision{Explicit: true}, nil
	case p.cfg.Mode == ModeAny:
		if ip := net.ParseIP(host); ip != nil && isInternalIP(ip) {
			return Decision{}, deny("internal address %s is not allowed unless listed in allowed_hosts", host)
		}
		if host == "localhost" || strings.HasSuffix(host, ".localhost") {
			return Decision{}, deny("localhost is not allowed")
		}
		return Decision{}, nil
	default:
		return Decision{}, deny("host %s is not allowed by [fetch] mode = %s", host, p.cfg.Mode)
	}
}

func (p *Policy) portAllowed(port int) bool {
	for _, a := range p.cfg.AllowedPorts {
		if a == port {
			return true
		}
	}
	return false
}

// matchHost: exact match, or "*.example.com" matching any subdomain.
func matchHost(host string, patterns []string) bool {
	for _, pat := range patterns {
		if pat == host {
			return true
		}
		if strings.HasPrefix(pat, "*.") && strings.HasSuffix(host, pat[1:]) && len(host) > len(pat)-1 {
			return true
		}
	}
	return false
}

func isInternalIP(ip net.IP) bool {
	return ip.IsLoopback() || ip.IsPrivate() || ip.IsLinkLocalUnicast() || ip.IsLinkLocalMulticast() ||
		ip.IsUnspecified() || ip.IsMulticast() || ip.IsInterfaceLocalMulticast() ||
		// 100.64.0.0/10 carrier-grade NAT, often used for internal services
		(ip.To4() != nil && ip.To4()[0] == 100 && ip.To4()[1]&0xc0 == 64)
}

// sourceHosts returns the hosts named by the system's package sources,
// re-read at most every 30 s so operator edits take effect without a restart.
func (p *Policy) sourceHosts() map[string]bool {
	p.mu.Lock()
	defer p.mu.Unlock()
	if p.srcHosts != nil && time.Since(p.srcLoaded) < 30*time.Second {
		return p.srcHosts
	}
	p.srcHosts = DiscoverSourceHosts(p.cfg.EtcRoot)
	p.srcLoaded = time.Now()
	return p.srcHosts
}

// DiscoverSourceHosts collects hostnames from apt one-line (.list) and deb822
// (.sources) files, the pacman mirrorlist and pacman.conf Server= lines.
//
// apt's mirror method is followed one level: for mirror+file:///etc/... the
// list file (under etcRoot) is read and each mirror's host allowed, as Debian
// cloud images use (URIs: mirror+file:///etc/apt/mirrors/debian.list). For
// mirror://, mirror+http:// and mirror+https:// the list itself is downloaded,
// so its host is allowed; the mirrors it names are not known here and need
// allowed_hosts.
func DiscoverSourceHosts(etcRoot string) map[string]bool {
	hosts := make(map[string]bool)
	addHTTP := func(raw string) {
		u, err := url.Parse(strings.TrimSpace(raw))
		if err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Hostname() == "" {
			return
		}
		hosts[normalizeHost(u.Hostname())] = true
	}
	addURL := func(raw string) {
		raw = strings.TrimSpace(raw)
		switch {
		case strings.HasPrefix(raw, "mirror+file:"):
			if u, err := url.Parse(strings.TrimPrefix(raw, "mirror+")); err == nil {
				addMirrorList(etcRoot, u.Path, addHTTP)
			}
		case strings.HasPrefix(raw, "mirror+http://"), strings.HasPrefix(raw, "mirror+https://"):
			addHTTP(strings.TrimPrefix(raw, "mirror+"))
		case strings.HasPrefix(raw, "mirror://"):
			addHTTP("http://" + strings.TrimPrefix(raw, "mirror://"))
		default:
			addHTTP(raw)
		}
	}
	var files []string
	files = append(files, filepath.Join(etcRoot, "apt", "sources.list"))
	for _, pat := range []string{"apt/sources.list.d/*.list", "apt/sources.list.d/*.sources"} {
		m, _ := filepath.Glob(filepath.Join(etcRoot, pat))
		files = append(files, m...)
	}
	files = append(files, filepath.Join(etcRoot, "pacman.d", "mirrorlist"), filepath.Join(etcRoot, "pacman.conf"))
	for _, f := range files {
		fh, err := os.Open(f)
		if err != nil {
			continue
		}
		sc := bufio.NewScanner(fh)
		for sc.Scan() {
			line := strings.TrimSpace(sc.Text())
			if line == "" || strings.HasPrefix(line, "#") {
				continue
			}
			fields := strings.Fields(line)
			switch {
			case fields[0] == "deb" || fields[0] == "deb-src":
				rest := fields[1:]
				if len(rest) > 0 && strings.HasPrefix(rest[0], "[") {
					for len(rest) > 0 && !strings.HasSuffix(rest[0], "]") {
						rest = rest[1:]
					}
					if len(rest) > 0 {
						rest = rest[1:]
					}
				}
				if len(rest) > 0 {
					addURL(rest[0])
				}
			case strings.HasPrefix(strings.ToLower(line), "uris:"):
				for _, u := range strings.Fields(line[5:]) {
					addURL(u)
				}
			case strings.HasPrefix(line, "Server"):
				if _, v, ok := strings.Cut(line, "="); ok {
					addURL(v)
				}
			}
		}
		fh.Close()
	}
	return hosts
}

// addMirrorList reads an apt mirror list (one URL per line, optionally
// followed by tab-separated metadata) at path, which must be under /etc/;
// it is read from etcRoot so tests and chroots work.
func addMirrorList(etcRoot, path string, add func(string)) {
	clean := filepath.Clean(path)
	if !strings.HasPrefix(clean, "/etc/") {
		return
	}
	fh, err := os.Open(filepath.Join(etcRoot, strings.TrimPrefix(clean, "/etc/")))
	if err != nil {
		return
	}
	defer fh.Close()
	sc := bufio.NewScanner(fh)
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		add(strings.Fields(line)[0])
	}
}

type ctxKey struct{}

// DialContext connects to address. Unless the Decision in ctx says the host
// was explicitly allowed, it refuses internal (loopback/private/link-local)
// addresses. The check runs on the resolved IP at connect time, which also
// defeats public names that resolve to 127.0.0.1 (e.g. ulad's Web UI).
func (p *Policy) DialContext(ctx context.Context, network, address string) (net.Conn, error) {
	explicit, _ := ctx.Value(ctxKey{}).(bool)
	d := &net.Dialer{Timeout: 15 * time.Second, KeepAlive: 30 * time.Second}
	d.Control = func(_, addr string, _ syscall.RawConn) error {
		host, _, err := net.SplitHostPort(addr)
		if err != nil {
			return err
		}
		if ip := net.ParseIP(host); ip != nil && isInternalIP(ip) && !explicit {
			return deny("%s resolves to internal address %s", address, host)
		}
		return nil
	}
	return d.DialContext(ctx, network, address)
}

// withDecision attaches a Decision to ctx for DialContext.
func withDecision(ctx context.Context, d Decision) context.Context {
	return context.WithValue(ctx, ctxKey{}, d.Explicit)
}

// URLTarget splits a URL into scheme, host and port (with defaults).
func URLTarget(u *url.URL) (scheme, host string, port int, err error) {
	scheme = strings.ToLower(u.Scheme)
	host = u.Hostname()
	ps := u.Port()
	switch {
	case ps != "":
		port, err = strconv.Atoi(ps)
		if err != nil {
			return "", "", 0, fmt.Errorf("bad port %q", ps)
		}
	case scheme == "https":
		port = 443
	case scheme == "http":
		port = 80
	}
	return scheme, host, port, nil
}
