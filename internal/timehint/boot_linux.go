package timehint

import (
	"os"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

const clockBoottime = 7 // CLOCK_BOOTTIME, <linux/time.h>

// bootClock reads CLOCK_BOOTTIME, the clock ula-time-ctl compares with.
// (/proc/uptime shows the same clock, but LXC containers replace that file.)
func bootClock() (time.Duration, string, error) {
	var ts syscall.Timespec
	if _, _, e := syscall.Syscall(syscall.SYS_CLOCK_GETTIME, clockBoottime, uintptr(unsafe.Pointer(&ts)), 0); e != 0 {
		return 0, "", e
	}
	id, err := os.ReadFile("/proc/sys/kernel/random/boot_id")
	if err != nil {
		return 0, "", err
	}
	return time.Duration(ts.Nano()), strings.TrimSpace(string(id)), nil
}
