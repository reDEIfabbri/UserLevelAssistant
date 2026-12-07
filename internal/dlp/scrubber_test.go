package dlp

import (
	"encoding/base64"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestScrubberVaultRawAndBase64(t *testing.T) {
	s := NewScrubber()
	if err := s.SetSecret("wifi_psk", "MyUltraSecretPassphrase99!"); err != nil {
		t.Fatalf("SetSecret failed: %v", err)
	}
	if err := s.SetSecret("api_tok", "sk-demo-abc1234567890xyz"); err != nil {
		t.Fatalf("SetSecret failed: %v", err)
	}

	b64 := base64.StdEncoding.EncodeToString([]byte("MyUltraSecretPassphrase99!"))
	raw := "psk=\"MyUltraSecretPassphrase99!\" encoded=" + b64 + " header=sk-demo-abc1234567890xyz"
	scrubbed := s.Scrub(raw)

	if strings.Contains(scrubbed, "MyUltraSecretPassphrase99!") {
		t.Fatalf("raw wifi_psk leaked in scrubbed output: %s", scrubbed)
	}
	if strings.Contains(scrubbed, b64) {
		t.Fatalf("base64 wifi_psk leaked in scrubbed output: %s", scrubbed)
	}
	if strings.Contains(scrubbed, "sk-demo-abc1234567890xyz") {
		t.Fatalf("api_tok leaked in scrubbed output: %s", scrubbed)
	}
	if strings.Count(scrubbed, "{{ULA_SECRET:wifi_psk}}") != 2 {
		t.Fatalf("expected 2 wifi_psk markers, got: %s", scrubbed)
	}
	if !strings.Contains(scrubbed, "{{ULA_SECRET:api_tok}}") {
		t.Fatalf("expected api_tok marker, got: %s", scrubbed)
	}
}

func TestScrubberPatternsPEMCryptJWTInline(t *testing.T) {
	s := NewScrubber()
	sample := strings.Join([]string{
		"-----BEGIN OPENSSH PRIVATE KEY-----",
		"b3BlbnNzaC1rZXktdjEAAAAABG5vbmU=",
		"-----END OPENSSH PRIVATE KEY-----",
		"root:$6$rounds=5000$saltsalt$abcdefghijklmnop1234567890:19000:0:99999:7:::",
		"Authorization: Bearer abcdefghijklmnop123456",
		"jwt=eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJ1bGEtdGVzdCJ9.signatureValueHere123",
		"db_password=correcthorsebatterystaple",
		"already_safe={{ULA_SECRET:db_pass}}",
		"=== Task task-0004-3458 started | goal=patch wifi config using secret ===",
	}, "\n")

	out := s.Scrub(sample)
	for _, forbidden := range []string{
		"b3BlbnNzaC1rZXktdjE",
		"saltsalt$abcdefghijklmnop",
		"abcdefghijklmnop123456",
		"signatureValueHere123",
		"correcthorsebatterystaple",
	} {
		if strings.Contains(out, forbidden) {
			t.Fatalf("sensitive material %q survived Scrub:\n%s", forbidden, out)
		}
	}
	if !strings.Contains(out, "[REDACTED_PRIVATE_KEY]") {
		t.Fatalf("expected [REDACTED_PRIVATE_KEY], got:\n%s", out)
	}
	if !strings.Contains(out, "[REDACTED_CRYPT_HASH]") {
		t.Fatalf("expected [REDACTED_CRYPT_HASH], got:\n%s", out)
	}
	if !strings.Contains(out, "[REDACTED_JWT]") {
		t.Fatalf("expected [REDACTED_JWT], got:\n%s", out)
	}
	if !strings.Contains(out, "{{ULA_SECRET:db_pass}}") {
		t.Fatalf("existing vault placeholder should stay intact, got:\n%s", out)
	}
	if !strings.Contains(out, "=== Task task-0004-3458 started | goal=patch wifi config using secret ===") {
		t.Fatalf("expected banner ending with 'secret ===' not to be falsely redacted, got:\n%s", out)
	}
}

func TestVaultSaveLoadInject(t *testing.T) {
	dir := t.TempDir()
	vaultPath := filepath.Join(dir, "secrets.vault")

	s := NewScrubber()
	if err := s.SetSecret("wg_priv", "TestPrivateKeyValue=="); err != nil {
		t.Fatal(err)
	}
	if err := s.SaveVault(vaultPath); err != nil {
		t.Fatalf("SaveVault failed: %v", err)
	}

	info, err := os.Stat(vaultPath)
	if err != nil {
		t.Fatal(err)
	}
	if info.Mode().Perm() != 0o600 {
		t.Fatalf("expected vault mode 0600, got %#o", info.Mode().Perm())
	}

	s2 := NewScrubber()
	if err := s2.LoadVault(vaultPath); err != nil {
		t.Fatalf("LoadVault failed: %v", err)
	}
	rendered, injected, err := s2.InjectTemplate("[Interface]\nPrivateKey = {{ULA_SECRET:wg_priv}}\n")
	if err != nil {
		t.Fatalf("InjectTemplate failed: %v", err)
	}
	if !strings.Contains(rendered, "TestPrivateKeyValue==") {
		t.Fatalf("expected injected secret, got %s", rendered)
	}
	if len(injected) != 1 || injected[0] != "wg_priv" {
		t.Fatalf("unexpected injected list: %v", injected)
	}
}

func TestRuntimeSecretsAreScrubbedButNeverPersisted(t *testing.T) {
	dir := t.TempDir()
	vault := filepath.Join(dir, "secrets.vault")
	s := NewScrubber()
	if err := s.SetRuntimeSecret("ula_web_operator_token", "RuntimeOnlyToken123456"); err != nil {
		t.Fatal(err)
	}
	if err := s.SetSecret("wifi_psk", "PersistedPassphrase99"); err != nil {
		t.Fatal(err)
	}
	if err := s.SaveVault(vault); err != nil {
		t.Fatal(err)
	}
	raw, err := os.ReadFile(vault)
	if err != nil {
		t.Fatal(err)
	}
	if strings.Contains(string(raw), "RuntimeOnlyToken123456") || !strings.Contains(string(raw), "wifi_psk=PersistedPassphrase99") {
		t.Fatalf("vault content wrong:\n%s", raw)
	}
	if strings.Contains(strings.ToLower(string(raw)), "encrypted/") {
		t.Fatalf("vault header must not claim encryption:\n%s", raw)
	}
	// Reloading from disk keeps the runtime secret for scrubbing.
	if err := s.LoadVault(vault); err != nil {
		t.Fatal(err)
	}
	if out := s.Scrub("tok=RuntimeOnlyToken123456"); strings.Contains(out, "RuntimeOnlyToken123456") {
		t.Fatalf("runtime secret not scrubbed after LoadVault: %q", out)
	}
	// Promoting a runtime secret with SetSecret makes it persistent.
	if err := s.SetSecret("ula_web_operator_token", "RuntimeOnlyToken123456"); err != nil {
		t.Fatal(err)
	}
	_ = s.SaveVault(vault)
	raw, _ = os.ReadFile(vault)
	if !strings.Contains(string(raw), "ula_web_operator_token=") {
		t.Fatalf("promoted secret not persisted:\n%s", raw)
	}
}
