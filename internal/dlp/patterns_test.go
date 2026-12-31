package dlp

import (
	"strings"
	"testing"
)

// The samples are put together here so that secret scanners do not take this
// file for a leak.
func TestScrubberKeysWithoutAName(t *testing.T) {
	s := NewScrubber()
	body := strings.Repeat("a1B2c3D4", 6)
	for _, key := range []string{
		"sk-" + body, "sk-proj-" + body, "sk-ant-api03-" + body, "sk-or-v1-" + body,
		"sk" + "_live_" + body, "gsk_" + body, "xai-" + body, "hf_" + body,
		"AIza" + body[:35], "ya29." + body, "GOCSPX-" + body,
		"ghp_" + body, "gho_" + body, "github_pat_" + body + "_" + body, "glpat-" + body,
		"npm_" + body, "xoxb-" + body, "AKIA" + "ABCDEFGH12345678",
	} {
		for _, text := range []string{key, "key is " + key + ", keep it", "https://example.com/x?k=" + key, `{"v":"` + key + `"}`, "Bearer " + key, "api_key=" + key} {
			if out := s.Scrub(text); strings.Contains(out, key[len(key)-12:]) || !strings.Contains(out, "[REDACTED") {
				t.Errorf("%q -> %q", text, out)
			}
		}
	}
}

func TestScrubberPrivateKeyBlocks(t *testing.T) {
	s := NewScrubber()
	for _, kind := range []string{"", "RSA ", "EC ", "OPENSSH ", "ENCRYPTED ", "PGP "} {
		tail := " KEY-----"
		if kind == "PGP " {
			tail = " KEY BLOCK-----"
		}
		begin, end := "-----BEGIN "+kind+"PRIVATE"+tail, "-----END "+kind+"PRIVATE"+tail
		key := "\nVersion: x\n\nlQOYBGaa11+/bb22\nc3NoLWtleQ==\n=aB3d\n"
		whole := s.Scrub("before\n" + begin + key + end + "\nafter the key")
		cut := s.Scrub("before\n" + begin + key + "# after the key")
		for _, out := range []string{whole, cut} {
			if strings.Contains(out, "lQOY") || strings.Contains(out, "c3No") || strings.Contains(out, "aB3d") ||
				!strings.HasPrefix(out, "before\n[REDACTED_PRIVATE_KEY]") || !strings.HasSuffix(out, "after the key") {
				t.Errorf("%q -> %q", kind, out)
			}
		}
	}
}

func TestScrubberLeavesOrdinaryTextAlone(t *testing.T) {
	s := NewScrubber()
	for _, text := range []string{
		"task-0004-3458-with-a-rather-long-name-2026",
		"the class sk-loading-indicator-with-long-name",
		"-----BEGIN PUBLIC KEY-----\nMFkwEwYHKoZI\n-----END PUBLIC KEY-----",
		"-----BEGIN PGP PUBLIC KEY BLOCK-----\nmQENBF\n-----END PGP PUBLIC KEY BLOCK-----",
		"sha256 9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",
		"ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIabcdefghijklmnop user@host",
		"https://github.com/x/y/archive/0123456789abcdef0123456789abcdef01234567.tar.gz",
	} {
		if out := s.Scrub(text); out != text {
			t.Errorf("%q -> %q", text, out)
		}
	}
}
