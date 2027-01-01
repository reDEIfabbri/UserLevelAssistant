package dlp

import (
	"bufio"
	"bytes"
	"crypto/rand"
	"encoding/base64"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"sync"
)

type patternEntry struct {
	pattern string
	token   string
}

type acNode struct {
	next   map[byte]int
	fail   int
	output *patternEntry // longest pattern ending at this node
}

// Scrubber implements Layer 3 DLP redaction across all egress channels
// (LLM prompts, replay logs, Asciinema casts, CLI output, and Web UI).
type Scrubber struct {
	mu      sync.RWMutex
	secrets map[string]string
	// runtime marks secrets that are scrubbed but never written by SaveVault
	// (e.g. the Web UI token, an API key taken from config/env at startup).
	runtime map[string]bool
	nodes   []acNode
}

var (
	rePEMBlock = regexp.MustCompile(`(?s)-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----.*?-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----`)
	// A block whose end was cut off: the first line and the key lines after it.
	rePEMCut = regexp.MustCompile(`-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----[ \t\r]*(?:\n[ \t]*(?:[A-Za-z-]+: [^\n]*|[A-Za-z0-9+/=]+)?[ \t\r]*)*`)
	// API keys that their prefix gives away, wherever they stand.
	reAPIKey = regexp.MustCompile(`\b(?:` + strings.Join([]string{
		`sk-[A-Za-z0-9_-]{20,}`, // OpenAI, Anthropic, OpenRouter
		`[sr]k_live_[A-Za-z0-9]{16,}`,
		`gsk_[A-Za-z0-9]{40,}`,
		`xai-[A-Za-z0-9]{40,}`,
		`hf_[A-Za-z0-9]{30,}`,
		`AIza[A-Za-z0-9_-]{35,}`, // Google
		`ya29\.[A-Za-z0-9_-]{20,}`,
		`GOCSPX-[A-Za-z0-9_-]{20,}`,
		`gh[opsur]_[A-Za-z0-9]{36,}`, // GitHub
		`github_pat_[A-Za-z0-9_]{50,}`,
		`glpat-[A-Za-z0-9_-]{20,}`,
		`npm_[A-Za-z0-9]{36,}`,
		`xox[abeoprs]-[A-Za-z0-9-]{10,}`, // Slack
		`(?:AKIA|ASIA)[A-Z0-9]{16}`,      // AWS
	}, "|") + `)`)
	reCrypt    = regexp.MustCompile(`\$(?:1|5|6|y|2[aby]\$\d+)\$[^\s:'",;\]}]+`)
	reJWT      = regexp.MustCompile(`\beyJ[A-Za-z0-9_-]{8,}\.eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\b`)
	reAuthHdr  = regexp.MustCompile(`(?i)((?:authorization\s*:\s*)?(?:bearer|basic)\s+)([A-Za-z0-9._~+/=-]{12,})`)
	reInlineKV = regexp.MustCompile(`(?im)(^|[^A-Za-z0-9_])((?:[A-Za-z0-9_.-]*_)?(?:password|passwd|psk|secret|api_key|apikey|access_token|auth_token|token|wpa_passphrase|passphrase|private_key))(\s*[:=]\s*)(?:"([^"\r\n]+)"|'([^'\r\n]+)'|([^\s,;}\]\r\n]+))`)
)

// NewScrubber initializes an empty DLP scrubber.
func NewScrubber() *Scrubber {
	s := &Scrubber{
		secrets: make(map[string]string),
		runtime: make(map[string]bool),
	}
	s.rebuildLocked()
	return s
}

// LoadVault replaces the persisted in-memory secrets with entries parsed from
// path (`name=secret` or `name:secret`); runtime-only secrets are kept.
// Missing vault files are treated as empty rather than fatal.
func (s *Scrubber) LoadVault(path string) error {
	parsed, err := parseVaultFile(path)
	if err != nil {
		return err
	}
	s.mu.Lock()
	for k := range s.runtime {
		if _, onDisk := parsed[k]; !onDisk {
			parsed[k] = s.secrets[k]
		} else {
			delete(s.runtime, k)
		}
	}
	s.secrets = parsed
	s.rebuildLocked()
	s.mu.Unlock()
	return nil
}

// MergeVault merges entries from path into the existing in-memory vault without discarding loaded secrets.
func (s *Scrubber) MergeVault(path string) error {
	parsed, err := parseVaultFile(path)
	if err != nil {
		return err
	}
	if len(parsed) == 0 {
		return nil
	}
	s.mu.Lock()
	for k, v := range parsed {
		s.secrets[k] = v
		delete(s.runtime, k)
	}
	s.rebuildLocked()
	s.mu.Unlock()
	return nil
}

func parseVaultFile(path string) (map[string]string, error) {
	f, err := os.Open(path)
	if err != nil {
		if os.IsNotExist(err) {
			return make(map[string]string), nil
		}
		return nil, err
	}
	defer f.Close()

	parsed := make(map[string]string)
	scanner := bufio.NewScanner(f)
	for scanner.Scan() {
		line := strings.TrimRight(scanner.Text(), "\r\n")
		trimmed := strings.TrimSpace(line)
		if trimmed == "" || strings.HasPrefix(trimmed, "#") {
			continue
		}
		idx := strings.IndexAny(line, "=:")
		if idx <= 0 {
			continue
		}
		name := strings.TrimSpace(line[:idx])
		val := line[idx+1:]
		if !validSecretName(name) || val == "" {
			continue
		}
		parsed[name] = val
	}
	if err := scanner.Err(); err != nil {
		return nil, err
	}
	return parsed, nil
}

// SaveVault writes secrets atomically with mode 0600.
func (s *Scrubber) SaveVault(path string) error {
	s.mu.RLock()
	names := make([]string, 0, len(s.secrets))
	for k := range s.secrets {
		if !s.runtime[k] {
			names = append(names, k)
		}
	}
	sort.Strings(names)
	var buf bytes.Buffer
	// Plaintext on purpose: protection is file mode 0600 + UID separation
	// (only ulad and root can read it). It is not encrypted at rest.
	buf.WriteString("# UserLevelAssistant secret vault: plaintext, mode 0600, owner ulad (not encrypted)\n")
	for _, k := range names {
		fmt.Fprintf(&buf, "%s=%s\n", k, s.secrets[k])
	}
	s.mu.RUnlock()

	dir := filepath.Dir(path)
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return err
	}
	tmp, err := os.CreateTemp(dir, ".vault-*")
	if err != nil {
		return err
	}
	tmpPath := tmp.Name()
	if err := tmp.Chmod(0o600); err != nil {
		tmp.Close()
		os.Remove(tmpPath)
		return err
	}
	if _, err := tmp.Write(buf.Bytes()); err != nil {
		tmp.Close()
		os.Remove(tmpPath)
		return err
	}
	if err := tmp.Close(); err != nil {
		os.Remove(tmpPath)
		return err
	}
	if err := os.Rename(tmpPath, path); err != nil {
		os.Remove(tmpPath)
		return err
	}
	return os.Chmod(path, 0o600)
}

// SetSecret registers or updates a named secret in memory and rebuilds the Aho-Corasick trie.
func (s *Scrubber) SetSecret(name, value string) error {
	if !validSecretName(name) {
		return fmt.Errorf("invalid secret name %q: must match [A-Za-z0-9_.-]+", name)
	}
	if value == "" {
		return fmt.Errorf("secret %q cannot be empty", name)
	}
	if strings.ContainsAny(value, "\r\n") {
		return fmt.Errorf("secret %q cannot contain newlines", name)
	}
	s.mu.Lock()
	s.secrets[name] = value
	delete(s.runtime, name)
	s.rebuildLocked()
	s.mu.Unlock()
	return nil
}

// SetRuntimeSecret registers a value for scrubbing and template injection
// without ever persisting it through SaveVault. A later SetSecret with the
// same name makes it persistent.
func (s *Scrubber) SetRuntimeSecret(name, value string) error {
	if err := s.SetSecret(name, value); err != nil {
		return err
	}
	s.mu.Lock()
	s.runtime[name] = true
	s.mu.Unlock()
	return nil
}

// RemoveSecret removes a secret by name and rebuilds the Aho-Corasick trie.
func (s *Scrubber) RemoveSecret(name string) bool {
	s.mu.Lock()
	_, ok := s.secrets[name]
	if ok {
		delete(s.secrets, name)
		delete(s.runtime, name)
		s.rebuildLocked()
	}
	s.mu.Unlock()
	return ok
}

// ListNames returns sorted secret names without exposing any secret values.
func (s *Scrubber) ListNames() []string {
	s.mu.RLock()
	names := make([]string, 0, len(s.secrets))
	for k := range s.secrets {
		names = append(names, k)
	}
	s.mu.RUnlock()
	sort.Strings(names)
	return names
}

// InjectTemplate substitutes {{ULA_SECRET:<name>}} markers with vault values.
// Never pass its return value through logs or prompts.
func (s *Scrubber) InjectTemplate(tmpl string) (string, []string, error) {
	s.mu.RLock()
	defer s.mu.RUnlock()

	var missing []string
	var injected []string
	seen := make(map[string]bool)

	out := tmpl
	for {
		start := strings.Index(out, "{{ULA_SECRET:")
		if start < 0 {
			break
		}
		end := strings.Index(out[start:], "}}")
		if end < 0 {
			return "", nil, fmt.Errorf("unterminated secret placeholder")
		}
		name := out[start+len("{{ULA_SECRET:") : start+end]
		val, ok := s.secrets[name]
		if !ok {
			missing = append(missing, name)
			out = out[:start] + "[MISSING_SECRET:" + name + "]" + out[start+end+2:]
			continue
		}
		if !seen[name] {
			seen[name] = true
			injected = append(injected, name)
		}
		out = out[:start] + val + out[start+end+2:]
	}
	if len(missing) > 0 {
		return "", nil, fmt.Errorf("missing vault secret(s): %s", strings.Join(missing, ", "))
	}
	sort.Strings(injected)
	return out, injected, nil
}

// ContainsSecret reports whether input contains a registered secret (raw or
// Base64). Unlike Scrub it does not look for text that resembles a credential.
func (s *Scrubber) ContainsSecret(input string) bool {
	return s.replaceKnownSecrets(input) != input
}

// Scrub redacts registered vault secrets (raw + Base64) via Aho-Corasick and
// strips PEM and PGP private keys, API keys with a known prefix, crypt hashes, JWTs, auth bearer tokens, and inline KV passwords.
func (s *Scrubber) Scrub(input string) string {
	if input == "" {
		return ""
	}
	out := s.replaceKnownSecrets(input)
	out = rePEMBlock.ReplaceAllString(out, "[REDACTED_PRIVATE_KEY]")
	out = rePEMCut.ReplaceAllString(out, "[REDACTED_PRIVATE_KEY]\n")
	out = reAPIKey.ReplaceAllStringFunc(out, func(match string) string {
		if !strings.ContainsAny(match, "0123456789") {
			return match // words joined by hyphens, not a key
		}
		return "[REDACTED_API_KEY]"
	})
	out = reCrypt.ReplaceAllString(out, "[REDACTED_CRYPT_HASH]")
	out = reJWT.ReplaceAllString(out, "[REDACTED_JWT]")
	out = reAuthHdr.ReplaceAllStringFunc(out, func(match string) string {
		sub := reAuthHdr.FindStringSubmatch(match)
		if len(sub) < 3 {
			return "[REDACTED_TOKEN]"
		}
		val := sub[2]
		if strings.HasPrefix(val, "{{ULA_SECRET:") || strings.HasPrefix(val, "[REDACTED") {
			return match
		}
		return sub[1] + "[REDACTED_TOKEN]"
	})
	out = reInlineKV.ReplaceAllStringFunc(out, func(match string) string {
		sub := reInlineKV.FindStringSubmatch(match)
		if len(sub) < 7 {
			return match
		}
		prefix, key, sep := sub[1], sub[2], sub[3]
		if strings.EqualFold(key, "ULA_SECRET") {
			return match
		}
		var val string
		var quote string
		switch {
		case sub[4] != "":
			val = sub[4]
			quote = `"`
		case sub[5] != "":
			val = sub[5]
			quote = `'`
		default:
			val = sub[6]
		}
		if strings.Contains(val, "{{ULA_SECRET:") || strings.HasPrefix(val, "[REDACTED") || val == "***" || !hasAlphaNum(val) {
			return match
		}
		return prefix + key + sep + quote + "[REDACTED_SECRET]" + quote
	})
	return out
}

func hasAlphaNum(s string) bool {
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') {
			return true
		}
	}
	return false
}

// ScrubBytes is a convenience wrapper over Scrub for byte slices.
func (s *Scrubber) ScrubBytes(data []byte) []byte {
	if len(data) == 0 {
		return nil
	}
	return []byte(s.Scrub(string(data)))
}

// GenerateRandomSecret creates an alphanumeric random secret for tests or initial tokens.
func GenerateRandomSecret(nBytes int) (string, error) {
	if nBytes <= 0 {
		nBytes = 24
	}
	b := make([]byte, nBytes)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	return base64.RawURLEncoding.EncodeToString(b), nil
}

func validSecretName(name string) bool {
	if name == "" || len(name) > 64 {
		return false
	}
	for i := 0; i < len(name); i++ {
		c := name[i]
		isAlphaNum := (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		if !isAlphaNum && c != '_' && c != '-' && c != '.' {
			return false
		}
	}
	return true
}

func (s *Scrubber) rebuildLocked() {
	var patterns []patternEntry
	seen := make(map[string]bool)

	// Sort names for deterministic tie-breaking if two secrets share a value.
	names := make([]string, 0, len(s.secrets))
	for name := range s.secrets {
		names = append(names, name)
	}
	sort.Strings(names)

	for _, name := range names {
		val := s.secrets[name]
		if len(val) < 3 {
			continue
		}
		token := fmt.Sprintf("{{ULA_SECRET:%s}}", name)
		candidates := []string{
			val,
			base64.StdEncoding.EncodeToString([]byte(val)),
			base64.RawStdEncoding.EncodeToString([]byte(val)),
		}
		for _, cand := range candidates {
			if len(cand) < 4 || seen[cand] {
				continue
			}
			seen[cand] = true
			patterns = append(patterns, patternEntry{pattern: cand, token: token})
		}
	}

	nodes := []acNode{{next: make(map[byte]int)}}
	for i := range patterns {
		entry := &patterns[i]
		cur := 0
		for j := 0; j < len(entry.pattern); j++ {
			b := entry.pattern[j]
			nxt, ok := nodes[cur].next[b]
			if !ok {
				nxt = len(nodes)
				nodes[cur].next[b] = nxt
				nodes = append(nodes, acNode{next: make(map[byte]int)})
			}
			cur = nxt
		}
		if nodes[cur].output == nil || len(entry.pattern) > len(nodes[cur].output.pattern) {
			nodes[cur].output = entry
		}
	}

	// Build Aho-Corasick failure links via BFS.
	queue := make([]int, 0, len(nodes))
	for _, child := range nodes[0].next {
		nodes[child].fail = 0
		queue = append(queue, child)
	}
	for head := 0; head < len(queue); head++ {
		u := queue[head]
		for b, v := range nodes[u].next {
			f := nodes[u].fail
			for f != 0 {
				if _, ok := nodes[f].next[b]; ok {
					break
				}
				f = nodes[f].fail
			}
			if nxt, ok := nodes[f].next[b]; ok && nxt != v {
				nodes[v].fail = nxt
			} else {
				nodes[v].fail = 0
			}
			if nodes[v].output == nil && nodes[nodes[v].fail].output != nil {
				nodes[v].output = nodes[nodes[v].fail].output
			}
			queue = append(queue, v)
		}
	}
	s.nodes = nodes
}

type acMatch struct {
	start int
	end   int
	token string
}

func (s *Scrubber) replaceKnownSecrets(input string) string {
	s.mu.RLock()
	nodes := s.nodes
	hasSecrets := len(s.secrets) > 0
	s.mu.RUnlock()

	if !hasSecrets || len(nodes) <= 1 {
		return input
	}

	var matches []acMatch
	cur := 0
	for i := 0; i < len(input); i++ {
		b := input[i]
		for cur != 0 {
			if _, ok := nodes[cur].next[b]; ok {
				break
			}
			cur = nodes[cur].fail
		}
		if nxt, ok := nodes[cur].next[b]; ok {
			cur = nxt
		}
		if nodes[cur].output != nil {
			out := nodes[cur].output
			matches = append(matches, acMatch{
				start: i - len(out.pattern) + 1,
				end:   i + 1,
				token: out.token,
			})
		}
	}
	if len(matches) == 0 {
		return input
	}

	// Earliest start wins; for ties at the same start, longest match wins.
	sort.Slice(matches, func(i, j int) bool {
		if matches[i].start != matches[j].start {
			return matches[i].start < matches[j].start
		}
		return matches[i].end > matches[j].end
	})

	var b strings.Builder
	b.Grow(len(input))
	pos := 0
	for _, m := range matches {
		if m.start < pos {
			continue
		}
		b.WriteString(input[pos:m.start])
		b.WriteString(m.token)
		pos = m.end
	}
	b.WriteString(input[pos:])
	return b.String()
}
