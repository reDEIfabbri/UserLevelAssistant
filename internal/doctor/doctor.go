// Package doctor checks an installation of ULA: services, accounts, file
// permissions, firewall, sandbox support, virtual desktop and configuration.
// It only reads. Everything it needs from the host goes through System, so
// the tests can describe a broken host without having one.
package doctor

import (
	"errors"
	"fmt"
	"io/fs"
	"strconv"
	"strings"
	"time"
)

// Status of one check. A check that could not be made is Skip, never Pass.
type Status string

const (
	Pass Status = "pass"
	Warn Status = "warn" // works, but probably not as intended
	Fail Status = "fail" // broken or unsafe
	Skip Status = "skip" // not checked
)

// Result is the outcome of one check.
type Result struct {
	Group   string `json:"group"`
	Name    string `json:"name"`
	Status  Status `json:"status"`
	Message string `json:"message"`
	Fix     string `json:"fix,omitempty"`
}

// File is what the checks need to know about a file (not following symlinks).
type File struct {
	Type  byte   // 'f' file, 'd' directory, 's' socket, 'l' symlink, '?' other
	Mode  uint32 // permission bits with setuid, setgid and sticky (07777)
	Owner string
	Group string
}

func (f File) String() string { return fmt.Sprintf("%04o %s:%s", f.Mode, f.Owner, f.Group) }

// Account is a local user.
type Account struct {
	UID    int
	Groups []string
}

// System is the host.
type System interface {
	EUID() int
	InGroup(name string) bool // the calling process
	Stat(path string) (File, error)
	ReadFile(path string) ([]byte, error)
	ReadDir(path string) ([]string, error)
	// Caps returns the file capabilities, e.g. "cap_net_raw,cap_syslog=ep".
	Caps(path string) (string, error)
	User(name string) (Account, error)
	HasGroup(name string) bool
	Interfaces() ([]string, error)
	// Run returns output and exit code; the error means "could not run".
	Run(name string, args ...string) (string, int, error)
	// Get makes an HTTP GET on a Unix socket.
	Get(sock, path string) ([]byte, error)
	// ConnectAs opens a TCP connection with a socket owned by uid. The
	// error means "could not test".
	ConnectAs(uid int, addr string) (bool, error)
	// XOpen tries to open an X11 display without a cookie and reports whether
	// the server let it in. The error means "could not test".
	XOpen(network, addr string) (bool, error)
	// Landlock returns the ABI version, 0 if the kernel does not offer it.
	Landlock() (int, error)
}

type checker struct {
	sys     System
	sock    string
	group   string
	results []Result

	root   bool
	ula    Account
	ulad   Account
	policy string // approval policy in use, from ulad
}

func (c *checker) add(s Status, name, fix, format string, a ...any) {
	c.results = append(c.results, Result{Group: c.group, Name: name, Status: s, Message: fmt.Sprintf(format, a...), Fix: fix})
}
func (c *checker) pass(name, format string, a ...any)      { c.add(Pass, name, "", format, a...) }
func (c *checker) fail(name, fix, format string, a ...any) { c.add(Fail, name, fix, format, a...) }
func (c *checker) warn(name, fix, format string, a ...any) { c.add(Warn, name, fix, format, a...) }
func (c *checker) skip(name, format string, a ...any)      { c.add(Skip, name, "", format, a...) }

// unreadable records a file that could not be examined: skipped without root,
// a failure with it.
func (c *checker) unreadable(name, path string, err error) {
	if !c.root && errors.Is(err, fs.ErrPermission) {
		c.skip(name, "%s: needs root", path)
		return
	}
	c.fail(name, "", "%s: %v", path, err)
}

// reinstall is the fix for a damaged installation.
func (c *checker) reinstall() string {
	if _, err := c.sys.Stat("/var/lib/dpkg/info/ula.list"); err == nil {
		return "run: sudo dpkg-reconfigure ula; if that does not help, install the .deb again with apt-get install --reinstall"
	}
	if _, err := c.sys.Stat("/usr/share/ula/pacman-script"); err == nil {
		return "install the package again: sudo pacman -U ula-*.pkg.tar.zst"
	}
	return "run scripts/install.sh again (it replaces /etc/ula/config.toml)"
}

// startedRecently reports whether a service of ULA began to start in the last
// few seconds, as after an installation or a boot.
func startedRecently(sys System) bool {
	data, _ := sys.ReadFile("/proc/uptime")
	var up float64
	if _, err := fmt.Sscan(string(data), &up); err != nil {
		return false
	}
	for _, u := range []string{"ula-worker", "ula-tierc-broker", "ulad"} {
		out, _, err := sys.Run("systemctl", "show", u+".service", "-p", "InactiveExitTimestampMonotonic")
		if err != nil {
			return false
		}
		for _, l := range strings.Split(out, "\n") {
			v, ok := strings.CutPrefix(l, "InactiveExitTimestampMonotonic=")
			usec, err := strconv.ParseFloat(v, 64)
			if ok && err == nil && usec > 0 && up-usec/1e6 < 20 {
				return true
			}
		}
	}
	return false
}

// RunSettled is Run, repeated for up to 20 s while checks fail and the
// services have only just been started.
func RunSettled(sys System, sock string, sleep func(time.Duration)) []Result {
	for i := 0; ; i++ {
		rs := Run(sys, sock)
		if Count(rs)[Fail] == 0 || i == 10 || !startedRecently(sys) {
			return rs
		}
		sleep(2 * time.Second)
	}
}

// Run makes all checks. sock is the operator socket.
func Run(sys System, sock string) []Result {
	c := &checker{sys: sys, sock: sock, root: sys.EUID() == 0}
	if _, err := sys.Stat("/usr/local/sbin/ulad"); errors.Is(err, fs.ErrNotExist) {
		if _, err := sys.User("ulad"); err != nil {
			c.group = "install"
			c.fail("installed", "see docs/getting-started/installation.md", "ULA is not installed on this system (no /usr/local/sbin/ulad and no user ulad)")
			return c.results
		}
	}
	for _, g := range []struct {
		name  string
		check func()
	}{
		{"accounts", c.accounts}, // first: others need the UIDs
		{"services", c.services},
		{"files", c.files},
		{"helpers", c.helpers},
		{"network", c.network},
		{"sandbox", c.sandbox},
		{"desktop", c.desktop},
		{"config", c.config},
	} {
		c.group = g.name
		g.check()
	}
	return c.results
}

// Count returns the number of results per status.
func Count(rs []Result) map[Status]int {
	n := map[Status]int{}
	for _, r := range rs {
		n[r.Status]++
	}
	return n
}

// Format writes the results as text: every problem, and one line for each
// group without any. verbose lists all checks.
func Format(rs []Result, verbose bool) string {
	var b strings.Builder
	line := func(r Result) {
		fmt.Fprintf(&b, "[%s] %s: %s\n", strings.ToUpper(string(r.Status)), r.Group, r.Message)
		if r.Fix != "" {
			fmt.Fprintf(&b, "       fix: %s\n", r.Fix)
		}
	}
	for i := 0; i < len(rs); {
		j, passed := i, 0
		for ; j < len(rs) && rs[j].Group == rs[i].Group; j++ {
			if rs[j].Status == Pass {
				passed++
			}
			if verbose || rs[j].Status != Pass {
				line(rs[j])
			}
		}
		if !verbose && passed > 0 {
			fmt.Fprintf(&b, "[PASS] %s: %d of %d checks passed\n", rs[i].Group, passed, j-i)
		}
		i = j
	}
	n := Count(rs)
	fmt.Fprintf(&b, "\n%d passed, %d failed, %d warnings, %d skipped\n", n[Pass], n[Fail], n[Warn], n[Skip])
	return b.String()
}
