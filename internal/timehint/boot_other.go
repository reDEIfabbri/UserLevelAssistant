//go:build !linux

package timehint

import (
	"errors"
	"time"
)

// bootClock: ula-time-ctl exists only for Linux so far, so no hint is written.
func bootClock() (time.Duration, string, error) {
	return 0, "", errors.New("no boot clock on this platform")
}
