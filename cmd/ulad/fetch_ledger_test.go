package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestFetchLedgerProvenanceSurvivesRestart(t *testing.T) {
	dir := t.TempDir()
	sha := strings.Repeat("ab", 32)
	d := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d.loadFetchLedger()
	if p := d.provenance(sha); !strings.HasPrefix(p, "NOT downloaded by ula-fetch") {
		t.Fatalf("unknown file: got %q", p)
	}
	d.recordFetch(sha, "https://git.kernel.org/pub/firmware/x.bin\tinjected")
	if p := d.provenance(sha); !strings.HasPrefix(p, "downloaded by ula-fetch from https://git.kernel.org/pub/firmware/x.bin%09injected at ") {
		t.Fatalf("after fetch: got %q", p)
	}
	st, err := os.Stat(filepath.Join(dir, "fetch-ledger.tsv"))
	if err != nil || st.Mode().Perm() != 0o600 {
		t.Fatalf("ledger file: %v mode=%v", err, st.Mode())
	}
	d2 := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d2.loadFetchLedger()
	if p := d2.provenance(sha); !strings.Contains(p, "git.kernel.org") {
		t.Fatalf("after restart: got %q", p)
	}
}
