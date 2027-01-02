// Package settings reads the scalar settings of /etc/ula/config.toml. ulad
// applies them; "ula doctor" checks them.
package settings

import (
	"fmt"
	"strconv"
	"strings"
)

// Keys are the "section.key" settings ulad reads from config.toml
// (documented in ula-config(5)). The [fetch] section is parsed separately by
// internal/fetch, and [history] by ParseHistory.
var Keys = map[string]bool{
	"daemon.listen_http":        true,
	"daemon.approval_policy":    true,
	"brain.strict_local_llm":    true,
	"brain.quota_sleep_enabled": true,
	"display.display":           true,
	"doc_proxy.offline_only":    true,
	"connect.enabled":           true,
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
		if section == "fetch" || section == "history" {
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

// History is the [history] section.
type History struct {
	Prompts  bool // keep the complete prompts and answers of the AI model
	KeepDays int
	MaxMB    int
}

// ParseHistory reads the [history] section. Unlike Parse it refuses what it
// does not understand: a typo must not silently turn an audit record off.
func ParseHistory(data string) (History, error) {
	h := History{KeepDays: 30, MaxMB: 256}
	section := ""
	for n, rawLine := range strings.Split(data, "\n") {
		line := strings.TrimSpace(rawLine)
		if strings.HasPrefix(line, "[") {
			header, _, _ := strings.Cut(line, "#")
			section = strings.TrimSpace(strings.Trim(strings.TrimSpace(header), "[]"))
			continue
		}
		if section != "history" || line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		k, v, _ := strings.Cut(line, "=")
		k, v = strings.TrimSpace(k), scalar(v)
		number := func(max int) (int, error) {
			i, err := strconv.Atoi(v)
			if err != nil || i < 1 || i > max {
				return 0, fmt.Errorf("config line %d: [history] %s must be a number from 1 to %d, not %q", n+1, k, max, v)
			}
			return i, nil
		}
		var err error
		switch k {
		case "prompts":
			if v != "true" && v != "false" {
				err = fmt.Errorf("config line %d: [history] prompts must be true or false, not %q", n+1, v)
			}
			h.Prompts = v == "true"
		case "keep_days":
			h.KeepDays, err = number(3650)
		case "max_mb":
			h.MaxMB, err = number(10240)
		default:
			err = fmt.Errorf("config line %d: [history] has no setting %q (see ula-config(5))", n+1, k)
		}
		if err != nil {
			return h, err
		}
	}
	return h, nil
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
