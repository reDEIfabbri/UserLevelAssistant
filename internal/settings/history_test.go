package settings

import "testing"

func TestParseHistory(t *testing.T) {
	def := History{KeepDays: 30, MaxMB: 256}
	for in, want := range map[string]History{
		"":                         def,
		"[brain]\nprompts = maybe": def,
		"[history]\n# x\nprompts = true # audits\nkeep_days=7\nmax_mb = 10240\n[fetch]\nmode = \"off\"": {true, 7, 10240},
		"[history] # audits\nprompts = true": {true, 30, 256},
	} {
		if got, err := ParseHistory(in); err != nil || got != want {
			t.Errorf("%q: %+v, %v", in, got, err)
		}
	}
	for _, line := range []string{"prompts = yes", "prompts = True", "prompts =", "prompts", "prompt = true",
		"keep_days = 0", "keep_days = 3651", "keep_days = 1.5", "max_mb = -1", "max_mb = 256 MB", "max_mb = 10241"} {
		if h, err := ParseHistory("[history]\n" + line); err == nil {
			t.Errorf("%q was accepted: %+v", line, h)
		}
	}
	if _, warnings := Parse("[history]\nprompts = true"); len(warnings) != 0 {
		t.Errorf("warnings: %v", warnings)
	}
}
