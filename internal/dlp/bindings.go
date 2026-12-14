package dlp

import (
	"bufio"
	"bytes"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

// A Binding lets ula-etc-patch place secret Name only into an /etc file
// matching Target (a glob relative to /etc, fnmatch FNM_PATHNAME) and only in
// a Wi-Fi profile whose SSID is exactly SSID. Bindings are set by the
// operator; ula-etc-patch refuses secrets that have none, so the AI cannot
// put a stored password into a profile for a network it chose.
//
// Domain is required for enterprise (EAP) secrets: the profile must then
// verify the RADIUS server against the system CA store and pin this exact
// server domain, so a rogue access point with the same SSID cannot collect
// the password.
type Binding struct {
	Name   string `json:"name"`
	Target string `json:"target"`
	SSID   string `json:"ssid"`
	Domain string `json:"domain,omitempty"`
}

// BindingsPath returns the bindings file that belongs to a vault: the file
// "secrets.bind" in the vault's directory (/var/lib/ula/secrets.bind).
// ula-etc-patch derives the same path from the vault path.
func BindingsPath(vaultPath string) string {
	return filepath.Join(filepath.Dir(vaultPath), "secrets.bind")
}

// NormalizeBinding trims an optional leading "/etc/" from Target and checks
// every field. Fields are stored tab-separated, one binding per line.
func NormalizeBinding(b Binding) (Binding, error) {
	if !validSecretName(b.Name) || len(b.Name) > 47 {
		return b, fmt.Errorf("invalid secret name %q", b.Name)
	}
	b.Target = strings.TrimPrefix(b.Target, "/etc/")
	t := b.Target
	if t == "" || len(t) > 200 || strings.HasPrefix(t, "/") || strings.Contains(t, "//") {
		return b, fmt.Errorf("target must be a path or glob under /etc, e.g. NetworkManager/system-connections/Home.nmconnection")
	}
	for _, seg := range strings.Split(t, "/") {
		if seg == "" || seg == "." || seg == ".." {
			return b, fmt.Errorf("target %q has an empty, . or .. path component", t)
		}
	}
	for i := 0; i < len(t); i++ {
		c := t[i]
		if c < 0x20 || c == 0x7f || c == '\\' || c == '[' || c == ']' {
			return b, fmt.Errorf("target %q has a control character, backslash or bracket", t)
		}
	}
	// Every target that accepts secrets today is a Wi-Fi profile, so an SSID
	// is required: without it the AI could rewrite ssid= in the bound file.
	if b.SSID == "" || len(b.SSID) > 32 {
		return b, fmt.Errorf("an SSID of 1 to 32 bytes is required (secrets can only go into Wi-Fi profiles)")
	}
	for i := 0; i < len(b.SSID); i++ {
		if c := b.SSID[i]; c < 0x20 || c == 0x7f {
			return b, fmt.Errorf("SSID has a control character")
		}
	}
	if b.Domain != "" {
		if len(b.Domain) > 127 {
			return b, fmt.Errorf("EAP domain is longer than 127 bytes")
		}
		for i := 0; i < len(b.Domain); i++ {
			c := b.Domain[i]
			ok := c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '.' || c == '-'
			if !ok {
				return b, fmt.Errorf("EAP domain %q must be a host name (letters, digits, '.', '-')", b.Domain)
			}
		}
		if strings.HasPrefix(b.Domain, ".") || strings.Contains(b.Domain, "..") {
			return b, fmt.Errorf("EAP domain %q is not a host name", b.Domain)
		}
	}
	return b, nil
}

// LoadBindings reads a bindings file. A missing file means no bindings.
// Malformed lines are skipped (ula-etc-patch skips them too).
func LoadBindings(path string) ([]Binding, error) {
	f, err := os.Open(path)
	if err != nil {
		if os.IsNotExist(err) {
			return nil, nil
		}
		return nil, err
	}
	defer f.Close()
	var out []Binding
	sc := bufio.NewScanner(f)
	for sc.Scan() {
		line := strings.TrimRight(sc.Text(), "\r")
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		parts := strings.Split(line, "\t")
		if len(parts) != 3 && len(parts) != 4 {
			continue
		}
		b := Binding{Name: parts[0], Target: parts[1], SSID: parts[2]}
		if len(parts) == 4 {
			b.Domain = parts[3]
		}
		b, err := NormalizeBinding(b)
		if err != nil {
			continue
		}
		out = append(out, b)
	}
	return out, sc.Err()
}

// SaveBindings writes the bindings file atomically with mode 0600.
func SaveBindings(path string, bs []Binding) error {
	sorted := append([]Binding(nil), bs...)
	sort.Slice(sorted, func(i, j int) bool {
		if sorted[i].Name != sorted[j].Name {
			return sorted[i].Name < sorted[j].Name
		}
		return sorted[i].Target < sorted[j].Target
	})
	var buf bytes.Buffer
	buf.WriteString("# UserLevelAssistant secret bindings (operator-set; read by ula-etc-patch). name<TAB>/etc target glob<TAB>SSID[<TAB>EAP server domain]\n")
	for _, b := range sorted {
		if b.Domain != "" {
			fmt.Fprintf(&buf, "%s\t%s\t%s\t%s\n", b.Name, b.Target, b.SSID, b.Domain)
		} else {
			fmt.Fprintf(&buf, "%s\t%s\t%s\n", b.Name, b.Target, b.SSID)
		}
	}
	dir := filepath.Dir(path)
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return err
	}
	tmp, err := os.CreateTemp(dir, ".bind-*")
	if err != nil {
		return err
	}
	tmpPath := tmp.Name()
	err = tmp.Chmod(0o600)
	if err == nil {
		_, err = tmp.Write(buf.Bytes())
	}
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err == nil {
		err = os.Rename(tmpPath, path)
	}
	if err != nil {
		os.Remove(tmpPath)
	}
	return err
}

// AddBinding adds b (replacing an identical name+target entry) and saves.
func AddBinding(path string, b Binding) (Binding, error) {
	b, err := NormalizeBinding(b)
	if err != nil {
		return b, err
	}
	bs, err := LoadBindings(path)
	if err != nil {
		return b, err
	}
	kept := bs[:0]
	for _, x := range bs {
		if !(x.Name == b.Name && x.Target == b.Target) {
			kept = append(kept, x)
		}
	}
	return b, SaveBindings(path, append(kept, b))
}

// RemoveBindings drops the bindings of name (all of them when target is
// empty) and returns how many were removed.
func RemoveBindings(path, name, target string) (int, error) {
	bs, err := LoadBindings(path)
	if err != nil {
		return 0, err
	}
	target = strings.TrimPrefix(target, "/etc/")
	kept := bs[:0]
	n := 0
	for _, x := range bs {
		if x.Name == name && (target == "" || x.Target == target) {
			n++
			continue
		}
		kept = append(kept, x)
	}
	if n == 0 {
		return 0, nil
	}
	return n, SaveBindings(path, kept)
}
