// Package timehint gives ula-time-ctl a reference time that the AI worker
// cannot forge (plans/specs/02_tier_b/ula-time-ctl.md §5).
//
// ulad takes the time from HTTPS responses of the LLM backend and writes it,
// with the CLOCK_BOOTTIME reading of that moment, to <run-dir>/time-hint. The
// boot clock keeps counting when the wall clock is wrong or changed, so
// epoch + (boottime now - boottime in the file) is the current time.
package timehint

import (
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

// Hint is one time reference.
type Hint struct {
	Time   time.Time     // from the server, whole seconds
	Boot   time.Duration // CLOCK_BOOTTIME when the response arrived
	BootID string        // the boot that Boot belongs to
	Source string        // host name of the server
}

var safeHost = regexp.MustCompile(`^[A-Za-z0-9.:_-]{1,253}$`)

// FromResponse reads the time from a response that has just arrived. ok is
// false unless the certificate was verified, for the host that was asked:
// anyone on the network can choose the time of any other response. A cached
// response (Age) has an old time. The time must also lie within the
// certificate's validity, which bounds what a broken server can claim.
func FromResponse(resp *http.Response, askedHost string) (h Hint, ok bool) {
	if resp == nil || resp.Request == nil || resp.Request.URL == nil || resp.TLS == nil ||
		len(resp.TLS.VerifiedChains) == 0 || len(resp.TLS.VerifiedChains[0]) == 0 {
		return h, false
	}
	host := resp.Request.URL.Hostname()
	if !strings.EqualFold(host, askedHost) || !safeHost.MatchString(host) {
		return h, false
	}
	if age := resp.Header.Get("Age"); age != "" && age != "0" {
		return h, false
	}
	t, err := http.ParseTime(resp.Header.Get("Date"))
	if err != nil {
		return h, false
	}
	if leaf := resp.TLS.VerifiedChains[0][0]; t.Before(leaf.NotBefore) || t.After(leaf.NotAfter) {
		return h, false
	}
	boot, id, err := bootClock()
	if err != nil {
		return h, false
	}
	return Hint{Time: t, Boot: boot, BootID: id, Source: strings.ToLower(host)}, true
}

// Write replaces the hint file in one step. It is world-readable (the helper
// runs as ula); its directory belongs to ulad, so ula cannot replace it.
func Write(path string, h Hint) error {
	tmp, err := os.CreateTemp(filepath.Dir(path), ".time-hint-*")
	if err != nil {
		return err
	}
	defer os.Remove(tmp.Name()) // fails after the rename
	_, err = fmt.Fprintf(tmp, "epoch=%d\nboottime=%d.%03d\nboot_id=%s\nsource=%s\n",
		h.Time.Unix(), h.Boot/time.Second, h.Boot%time.Second/time.Millisecond, h.BootID, h.Source)
	if err == nil {
		err = tmp.Chmod(0o644)
	}
	if cerr := tmp.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		return err
	}
	return os.Rename(tmp.Name(), path)
}
