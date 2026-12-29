package main

import (
	"io"
	"log"
	"os"
	"path/filepath"
	"strings"

	"ula/internal/webui"
)

// The fetch ledger is bounded: when it has more than ledgerMaxEntries lines
// or ledgerMaxBytes bytes, the oldest are dropped until at most
// ledgerKeepEntries and ledgerKeepBytes are left. Keeping half means that the
// file is rewritten once per few thousand downloads, not at every one.
const (
	ledgerMaxEntries  = 10000
	ledgerKeepEntries = 5000
	ledgerMaxBytes    = 4 << 20
	ledgerKeepBytes   = 2 << 20
)

// ledgerPrunedMark starts the first line of a pruned ledger; the time of the
// oldest entry kept follows. It has no tabs, so older versions skip the line.
const ledgerPrunedMark = "# pruned, complete since "

// ledgerPath is where the fetch ledger persists, one download per line:
// sha256 TAB url TAB time [TAB task-id]. Lines without the task id come
// from older versions.
func (d *Daemon) ledgerPath() string { return filepath.Join(d.cfg.StateDir, "fetch-ledger.tsv") }

// parseLedgerLine splits one ledger line; ok is false for malformed lines.
func parseLedgerLine(line string) (e webui.FetchLogEntry, ok bool) {
	f := strings.SplitN(line, "\t", 4)
	if len(f) < 3 || len(f[0]) != 64 {
		return e, false
	}
	e = webui.FetchLogEntry{SHA256: f[0], URL: f[1], Time: f[2]}
	if len(f) == 4 {
		e.Task = f[3]
	}
	return e, true
}

// readLedgerTail returns the lines in the last ledgerMaxBytes of the ledger,
// so that a file of any size costs bounded memory. cut says that the file is
// larger than that.
func (d *Daemon) readLedgerTail() (lines []string, cut bool, err error) {
	f, err := os.Open(d.ledgerPath())
	if err != nil {
		return nil, false, err
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil {
		return nil, false, err
	}
	if st.Size() > ledgerMaxBytes {
		cut = true
		if _, err := f.Seek(st.Size()-ledgerMaxBytes, io.SeekStart); err != nil {
			return nil, false, err
		}
	}
	data, err := io.ReadAll(io.LimitReader(f, ledgerMaxBytes))
	if err != nil {
		return nil, false, err
	}
	lines = strings.Split(string(data), "\n")
	if cut {
		lines = lines[1:] // most likely the end of a longer line
	}
	return lines, cut, nil
}

func (d *Daemon) loadFetchLedger() {
	d.ledgerMu.Lock()
	defer d.ledgerMu.Unlock()
	d.loadFetchLedgerLocked()
}

// loadFetchLedgerLocked reads the ledger into memory and prunes it if it is
// over a limit. d.ledgerMu must be held.
func (d *Daemon) loadFetchLedgerLocked() {
	d.fetchLedger = map[string]string{}
	d.ledgerEntries, d.ledgerSince = 0, ""
	lines, cut, err := d.readLedgerTail()
	if err != nil {
		if !os.IsNotExist(err) {
			log.Printf("fetch ledger: %v", err)
		}
		return
	}
	if len(lines) > 0 {
		if since, ok := strings.CutPrefix(lines[0], ledgerPrunedMark); ok {
			d.ledgerSince = since
		}
	}
	var kept []string
	var entries []webui.FetchLogEntry
	size := 0
	for _, line := range lines {
		if e, ok := parseLedgerLine(line); ok {
			kept, entries = append(kept, line), append(entries, e)
			size += len(line) + 1
		}
	}
	if cut || len(kept) > ledgerMaxEntries {
		first := 0
		for first < len(kept)-1 && (len(kept)-first > ledgerKeepEntries || size > ledgerKeepBytes) {
			size -= len(kept[first]) + 1
			first++
		}
		kept, entries = kept[first:], entries[first:]
		if len(entries) > 0 {
			d.ledgerSince = entries[0].Time
			if err := d.writeLedger(kept); err != nil {
				log.Printf("fetch ledger: cannot prune: %v", err)
			}
		}
	}
	for _, e := range entries {
		d.fetchLedger[e.SHA256] = e.URL + " at " + e.Time
	}
	d.ledgerEntries = len(entries)
}

// writeLedger replaces the ledger with these lines in one step, so that a
// crash leaves either the old or the new file.
func (d *Daemon) writeLedger(lines []string) error {
	tmp, err := os.CreateTemp(d.cfg.StateDir, ".fetch-ledger-*") // 0600
	if err != nil {
		return err
	}
	defer os.Remove(tmp.Name()) // fails after the rename
	_, err = io.WriteString(tmp, ledgerPrunedMark+d.ledgerSince+"\n"+strings.Join(lines, "\n")+"\n")
	if err == nil {
		err = tmp.Sync()
	}
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		return err
	}
	return os.Rename(tmp.Name(), d.ledgerPath())
}
