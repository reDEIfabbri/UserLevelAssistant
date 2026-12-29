package main

import (
	"fmt"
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

func ledgerLine(n int, url string) string {
	return fmt.Sprintf("%064x\t%s\t2026-01-01T00:00:00Z\ttask-%d\n", n, url, n)
}

func TestFetchLedgerPrunedByEntries(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "fetch-ledger.tsv")
	var b strings.Builder
	for i := 0; i < ledgerMaxEntries; i++ {
		b.WriteString(ledgerLine(i, "https://example.org/f"))
	}
	if err := os.WriteFile(path, []byte(b.String()), 0o600); err != nil {
		t.Fatal(err)
	}
	d := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d.loadFetchLedger()
	unknown := strings.Repeat("ab", 32)
	if len(d.fetchLedger) != ledgerMaxEntries || !strings.HasPrefix(d.provenance(unknown), "NOT downloaded by ula-fetch: ") {
		t.Fatalf("pruned at the limit: %d entries, %q", len(d.fetchLedger), d.provenance(unknown))
	}
	newest := strings.Repeat("cd", 32)
	d.recordFetch(newest, "https://example.org/new", "task-new")

	check := func(d *Daemon, when string) {
		t.Helper()
		if len(d.fetchLedger) != ledgerKeepEntries || d.ledgerEntries != ledgerKeepEntries {
			t.Fatalf("%s: %d in memory, %d counted", when, len(d.fetchLedger), d.ledgerEntries)
		}
		if p := d.provenance(newest); !strings.HasPrefix(p, "downloaded by ula-fetch from https://example.org/new at ") {
			t.Fatalf("%s: newest entry lost: %q", when, p)
		}
		// A removed entry must not be reported as certainly made by the AI.
		p := d.provenance(fmt.Sprintf("%064x", 0))
		if !strings.HasPrefix(p, "NOT downloaded by ula-fetch since 2026-01-01T00:00:00Z ") || !strings.Contains(p, "or downloaded before that") {
			t.Fatalf("%s: removed entry: %q", when, p)
		}
		if l := d.FetchLog(); len(l) != fetchLogMax || l[0].SHA256 != newest {
			t.Fatalf("%s: fetch log has %d entries", when, len(l))
		}
	}
	check(d, "after pruning")
	d2 := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d2.loadFetchLedger()
	check(d2, "after restart")

	st, err := os.Stat(path)
	if err != nil || st.Mode().Perm() != 0o600 {
		t.Fatalf("ledger file: %v mode=%v", err, st.Mode())
	}
	if files, _ := os.ReadDir(dir); len(files) != 1 {
		t.Fatalf("temporary file left behind: %v", files)
	}
}

func TestFetchLedgerPrunedBySize(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "fetch-ledger.tsv")
	long := "https://example.org/" + strings.Repeat("x", 64<<10)
	var b strings.Builder
	n := 0
	for ; b.Len() <= 2*ledgerMaxBytes; n++ {
		b.WriteString(ledgerLine(n, long))
	}
	if err := os.WriteFile(path, []byte(b.String()), 0o600); err != nil {
		t.Fatal(err)
	}
	d := &Daemon{cfg: DaemonConfig{StateDir: dir}}
	d.loadFetchLedger()
	st, err := os.Stat(path)
	if err != nil || st.Size() > ledgerKeepBytes+100 || st.Size() < ledgerKeepBytes/2 {
		t.Fatalf("size after pruning: %v %d", err, st.Size())
	}
	if p := d.provenance(fmt.Sprintf("%064x", n-1)); !strings.HasPrefix(p, "downloaded by ula-fetch") {
		t.Fatal("newest entry lost")
	}

	// One entry over the limit is kept until a newer one replaces it.
	for i := 0; i < 2; i++ {
		d.recordFetch(fmt.Sprintf("%064x", 1<<20+i), "https://example.org/"+strings.Repeat("y", ledgerMaxBytes-1<<10), "t")
		if p := d.provenance(fmt.Sprintf("%064x", 1<<20+i)); !strings.HasPrefix(p, "downloaded by ula-fetch") {
			t.Fatal("large entry lost")
		}
	}
	if st, err = os.Stat(path); err != nil || st.Size() > ledgerMaxBytes {
		t.Fatalf("size after large entries: %v %d", err, st.Size())
	}
}
