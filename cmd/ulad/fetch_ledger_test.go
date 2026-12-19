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
	d.recordFetch(sha, "https://git.kernel.org/pub/firmware/x.bin\tinjected", "task-0001-aa\tx/../y")
	if p := d.provenance(sha); !strings.HasPrefix(p, "downloaded by ula-fetch from https://git.kernel.org/pub/firmware/x.bin%09injected at ") {
		t.Fatalf("after fetch: got %q", p)
	}
	if l := d.FetchLog(); len(l) != 1 || l[0].Task != "task-0001-aaxy" {
		t.Fatalf("task id not sanitized: %+v", l)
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

func TestFetchLogNewestFirstWithTasks(t *testing.T) {
	dir := t.TempDir()
	old := strings.Repeat("aa", 32) + "\thttps://old.example/a.bin\t2026-01-01T00:00:00Z\n" // pre-task-column line
	junk := "not a ledger line\n"
	if err := os.WriteFile(filepath.Join(dir, "fetch-ledger.tsv"), []byte(old+junk), 0o600); err != nil {
		t.Fatal(err)
	}
	d := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d.loadFetchLedger()
	d.recordFetch(strings.Repeat("bb", 32), "https://new.example/b.bin", "task-0002-bb")
	log := d.FetchLog()
	if len(log) != 2 || log[0].URL != "https://new.example/b.bin" || log[0].Task != "task-0002-bb" ||
		log[1].URL != "https://old.example/a.bin" || log[1].Task != "" || log[1].Time != "2026-01-01T00:00:00Z" {
		t.Fatalf("fetch log: %+v", log)
	}
	if p := d.provenance(strings.Repeat("aa", 32)); !strings.Contains(p, "old.example") {
		t.Fatalf("old line not loaded: %q", p)
	}
	empty := &Daemon{cfg: DaemonConfig{StateDir: t.TempDir()}}
	if l := empty.FetchLog(); l == nil || len(l) != 0 {
		t.Fatalf("missing ledger: %#v", l)
	}
}
