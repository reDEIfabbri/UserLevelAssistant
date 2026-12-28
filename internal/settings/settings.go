// Package settings reads the scalar settings of /etc/ula/config.toml. ulad
// applies them; "ula doctor" checks them.
package settings

import (
	"fmt"
	"strings"
)

// Keys are the "section.key" settings ulad reads from config.toml
// (documented in ula-config(5)). The [fetch] section is parsed separately by
// internal/fetch.
var Keys = map[string]bool{
	"daemon.listen_http":        true,
	"daemon.approval_policy":    true,
	"brain.strict_local_llm":    true,
	"brain.quota_sleep_enabled": true,
	"display.display":           true,
	"doc_proxy.offline_only":    true,
}

// Parse reads the scalar settings of config.toml as
// "section.key" -> value, and returns a warning for every key ulad does not
// use, so a typo or an outdated key is visible in the journal.
func Parse(data string) (map[string]string, []string) {
	values := map[string]string{}
	var warnings []string
	section := ""
	for n, rawLine := range strings.Split(data, "\n") {
		line := strings.TrimSpace(rawLine)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		if strings.HasPrefix(line, "[") {
			section = strings.TrimSpace(strings.Trim(line, "[]"))
			continue
		}
		k, v, ok := strings.Cut(line, "=")
		if !ok || strings.TrimSpace(k) == "" {
			warnings = append(warnings, fmt.Sprintf("config line %d: expected key = value", n+1))
			continue
		}
		if section == "fetch" {
			continue
		}
		key := section + "." + strings.TrimSpace(k)
		if !Keys[key] {
			warnings = append(warnings, fmt.Sprintf("config line %d: [%s] %s is not used by ulad (see ula-config(5))", n+1, section, strings.TrimSpace(k)))
			continue
		}
		values[key] = scalar(v)
	}
	return values, warnings
}

// scalar returns a scalar value without quotes or a trailing comment.
func scalar(v string) string {
	v = strings.TrimSpace(v)
	if strings.HasPrefix(v, `"`) {
		if end := strings.IndexByte(v[1:], '"'); end >= 0 {
			return v[1 : end+1]
		}
		return strings.TrimPrefix(v, `"`)
	}
	if idx := strings.IndexByte(v, '#'); idx >= 0 {
		v = v[:idx]
	}
	return strings.TrimSpace(v)
}
