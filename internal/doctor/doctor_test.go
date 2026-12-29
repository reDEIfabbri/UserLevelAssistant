package doctor

import (
	"errors"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"testing"
	"time"

	"ula/configs"
)

// fakeHost is a healthy installation; tests break one thing at a time.
type fakeHost struct {
	euid     int
	groups   []string // of the caller
	files    map[string]File
	content  map[string]string
	caps     map[string]string
	users    map[string]Account
	units    map[string]string // unit -> replacement for a property line
	cmds     map[string]string // "nft list ..." -> output; "" = exit 1
	status   string
	ifs      []string
	ulaOpen  bool // the firewall lets ula through
	xOpen    bool // the display accepts clients without a cookie
	landlock int
	denied   map[string]bool // paths only root can see
}

const nftInet = `table inet ula_egress {
	chain worker_output {
		type filter hook output priority filter; policy accept;
		oifname "lo" tcp sport 5900 ct direction reply accept
		oifname "lo" ip daddr 127.0.0.1 tcp dport 6099 accept
		oifname "lo" tcp sport 6099 ct direction reply accept
		meta skuid 995 meta l4proto icmp ip ttl 1 accept
		meta skuid 995 meta l4proto ipv6-icmp ip6 hoplimit 1 accept
		meta skuid 995 counter packets 12 bytes 720 drop
		oifname "lo" ip daddr 127.0.0.1 tcp dport 3142 accept
		socket cgroupv2 level 2 "ula.slice/ula-worker.slice" meta skgid != 1002 meta l4proto icmp ip ttl 1 accept
		socket cgroupv2 level 2 "ula.slice/ula-worker.slice" meta skgid != 1002 meta l4proto ipv6-icmp ip6 hoplimit 1 accept
		socket cgroupv2 level 2 "ula.slice/ula-worker.slice" meta skgid != 1002 counter packets 0 bytes 0 drop
	}
}`

const nftNetdev = `table netdev ula_l2_egress {
	chain worker_frames {
		type filter hook egress devices = { enp1s0, lo } priority filter; policy accept;
		meta skuid 995 jump ula_frames
	}
	chain ula_frames {
		ether type arp accept
		counter packets 0 bytes 0 drop
	}
}`

const (
	cmdInet   = "nft list table inet ula_egress"
	cmdNetdev = "nft list table netdev ula_l2_egress"
	cmdXauth  = "getfacl -cp /run/ula/x11/xauth"
	procTCP   = "/proc/net/tcp"
	tcpHead   = "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
	vault     = "/var/lib/ula/secrets.vault"
)

func tcpLine(addr string, uid int) string {
	return fmt.Sprintf("   0: %s 00000000:0000 0A 00000000:00000000 00:00000000 00000000  %d        0 7585 1\n", addr, uid)
}

func healthy(t *testing.T) *fakeHost {
	t.Helper()
	h := &fakeHost{
		files: map[string]File{}, content: map[string]string{}, caps: map[string]string{}, units: map[string]string{},
		denied: map[string]bool{},
		users:  map[string]Account{"ula": {995, []string{"ula", "rfkill"}}, "ulad": {999, []string{"ula-net"}}},
		status: `{"backend":"demo","worker_connected":true,"prefs":{"approval_policy":"tier_c_all"}}`,
		ifs:    []string{"lo", "enp1s0"}, landlock: 6,
	}
	acl := func(entry, group string) string {
		return "user::rw-\n" + entry + "\ngroup::" + group + "\nmask::r-x\nother::---\n\n"
	}
	h.cmds = map[string]string{
		cmdInet: nftInet, cmdNetdev: nftNetdev,
		"sudo -n -l -U ula":                   "User ula is not allowed to run sudo on x.\n",
		"sudo -n -l -U ulad":                  "User ulad is not allowed to run sudo on x.\n",
		cmdXauth:                              acl("user:ulad:r--", "---"),
		"getfacl -cp /run/ula/x11/vnc.passwd": acl("group:ula-operator:r--", "---"),
		"getfacl -cp /usr/local/libexec/ula/ula-journal":    acl("user:ula:r-x", "r-x"),
		"getfacl -cp /usr/local/libexec/ula/ula-uinput":     acl("user:ula:r-x", "r-x"),
		"getfacl -cp /usr/local/libexec/ula/ula-input-diag": acl("user:ula:r-x", "r-x"),
	}
	put := func(typ byte, mode uint32, og string, ps ...string) {
		o, g, _ := strings.Cut(og, ":")
		for _, p := range ps {
			h.files[p] = File{Type: typ, Mode: mode, Owner: o, Group: g}
		}
	}
	put('f', 0o755, "root:root", "/usr/local/sbin/ulad", "/usr/local/sbin/ula-worker", "/usr/local/sbin/ula-tierc-broker", "/usr/local/bin/ula")
	put('f', 0o644, "root:root", configFile, "/etc/ula/i3.conf")
	put('d', 0o755, "root:root", "/etc/ula")
	put('d', 0o755, "ulad:ula-net", "/var/lib/ula", "/run/ula")
	put('d', 0o750, "root:ula", "/run/ula/mounts")
	put('f', 0o600, "ulad:ula-net", vault)
	put('d', 0o700, "root:root", "/var/lib/ula/config-history.git")
	put('d', 0o770, "ula:ula-net", "/var/lib/ula/workspace")
	put('d', 0o700, "ulad:ula-net", "/var/lib/ula-net", "/var/lib/ula/docs-offline")
	put('d', 0o711, "root:root", "/var/cache/ula/pkg-local", "/var/cache/ula/fw-stage")
	put('d', 0o2750, "ulad:ula", "/var/log/ula", "/var/log/ula/tasks")
	put('s', 0o666, "ulad:ula-net", "/run/ula/operator.sock", "/run/ula/worker.sock", "/run/ula/doc-proxy.sock")
	put('s', 0o666, "root:root", "/run/ula/tierc.sock")
	put('s', 0o777, "ula:ula", "/tmp/.X11-unix/X99")
	put('f', 0o640, "ula:ula", "/run/ula/x11/xauth", "/run/ula/x11/vnc.passwd")
	put('d', 0o755, "root:ula", "/usr/local/libexec/ula")
	for n, s := range helperSetup {
		p := "/usr/local/libexec/ula/" + n
		switch {
		case s.root:
			put('f', 0o700, "root:root", p)
		case s.group != "":
			put('f', 0o2750, "root:"+s.group, p)
		default:
			put('f', 0o750, "root:ula", p)
		}
		h.caps[p] = s.caps
	}
	for _, n := range helperScripts {
		put('f', 0o755, "root:root", "/usr/local/libexec/ula/"+n)
	}
	for n, p := range installed {
		put('f', 0o644, "root:root", p)
		data, err := configs.Files.ReadFile(n)
		if err != nil {
			t.Fatal(err)
		}
		h.content[p] = string(data)
	}
	cfg, err := os.ReadFile("../../configs/config.toml")
	if err != nil {
		t.Fatal(err)
	}
	h.content[configFile] = string(cfg)
	h.content["/run/ula/x11/display"] = ":99\n"
	h.content[procTCP] = tcpHead + tcpLine("0100007F:20E4", 999) + tcpLine("0100007F:170C", 995) + tcpLine("00000000:0016", 0)
	h.content["/proc/net/tcp6"] = tcpHead + tcpLine("00000000000000000000000001000000:170C", 995)
	return h
}

func (h *fakeHost) EUID() int             { return h.euid }
func (h *fakeHost) InGroup(n string) bool { return contains(h.groups, n) }
func (h *fakeHost) HasGroup(string) bool  { return true }
func (h *fakeHost) blocked(p string) bool { return h.euid != 0 && h.denied[p] }
func (h *fakeHost) Stat(p string) (File, error) {
	if h.blocked(p) {
		return File{}, fs.ErrPermission
	}
	if f, ok := h.files[p]; ok {
		return f, nil
	}
	return File{}, fs.ErrNotExist
}
func (h *fakeHost) ReadFile(p string) ([]byte, error) {
	if h.blocked(p) {
		return nil, fs.ErrPermission
	}
	if s, ok := h.content[p]; ok {
		return []byte(s), nil
	}
	return nil, fs.ErrNotExist
}
func (h *fakeHost) ReadDir(dir string) ([]string, error) {
	var names []string
	for p := range h.files {
		if filepath.Dir(p) == dir {
			names = append(names, filepath.Base(p))
		}
	}
	sort.Strings(names)
	return names, nil
}
func (h *fakeHost) Caps(p string) (string, error) { return h.caps[p], nil }
func (h *fakeHost) User(n string) (Account, error) {
	if a, ok := h.users[n]; ok {
		return a, nil
	}
	return Account{}, errors.New("unknown user")
}
func (h *fakeHost) Interfaces() ([]string, error) { return h.ifs, nil }
func (h *fakeHost) Landlock() (int, error)        { return h.landlock, nil }
func (h *fakeHost) Get(string, string) ([]byte, error) {
	if h.status == "" {
		return nil, errors.New("EOF")
	}
	return []byte(h.status), nil
}
func (h *fakeHost) ConnectAs(uid int, _ string) (bool, error) { return uid == 0 || h.ulaOpen, nil }
func (h *fakeHost) XOpen(string, string) (bool, error)        { return h.xOpen, nil }
func (h *fakeHost) Run(name string, args ...string) (string, int, error) {
	if name == "systemctl" {
		unit := strings.TrimSuffix(args[1], ".service")
		p := map[string]string{"LoadState": "loaded", "ActiveState": "active", "SubState": "running", "UnitFileState": "enabled",
			"User":  map[string]string{"ulad": "ulad", "ula-worker": "ula", "ula-tierc-broker": "root"}[unit],
			"Slice": "ula-worker.slice", "NeedDaemonReload": "no", "DropInPaths": ""}
		if k, v, ok := strings.Cut(h.units[unit], "="); ok {
			p[k] = v
		}
		var b strings.Builder
		for k, v := range p {
			b.WriteString(k + "=" + v + "\n")
		}
		return b.String(), 0, nil
	}
	out, ok := h.cmds[strings.Join(append([]string{name}, args...), " ")]
	if !ok {
		return "", 0, exec.ErrNotFound
	}
	if out == "" {
		return "Error: No such file or directory", 1, nil
	}
	return out, 0, nil
}

const sock = "/run/ula/operator.sock"

func TestRunSettled(t *testing.T) {
	for _, tc := range []struct {
		name          string
		started       string // of ulad, in microseconds; the host is up 100 s
		readyAfter    int
		sleeps, fails int
	}{
		{"just started", "95000000", 3, 3, 0},
		{"just started, never ready", "95000000", 99, 10, 1},
		{"broken for longer", "50000000", 99, 0, 1},
		{"healthy", "95000000", 0, 0, 0},
	} {
		h := healthy(t)
		h.content["/proc/uptime"] = "100.00 350.00\n"
		h.units["ulad"] = "InactiveExitTimestampMonotonic=" + tc.started
		ok := h.status
		if tc.readyAfter > 0 {
			h.status = ""
		}
		n := 0
		rs := RunSettled(h, sock, func(time.Duration) {
			if n++; n == tc.readyAfter {
				h.status = ok
			}
		})
		if n != tc.sleeps || Count(rs)[Fail] != tc.fails {
			t.Errorf("%s: waited %d times, %d failures; want %d, %d", tc.name, n, Count(rs)[Fail], tc.sleeps, tc.fails)
		}
	}
}

func TestHealthy(t *testing.T) {
	for _, r := range Run(healthy(t), sock) {
		if r.Status != Pass {
			t.Errorf("%+v", r)
		}
	}
}

// Every breakage must be reported with the right severity, and nothing else
// may change, so one fault does not bury the user in follow-up messages.
func TestFaults(t *testing.T) {
	const lib = "/usr/local/libexec/ula/"
	chmod := func(p string, mode uint32) func(*fakeHost) {
		return func(h *fakeHost) { f := h.files[p]; f.Mode = mode; h.files[p] = f }
	}
	remove := func(p string) func(*fakeHost) { return func(h *fakeHost) { delete(h.files, p); delete(h.content, p) } }
	unit := func(u, prop string) func(*fakeHost) { return func(h *fakeHost) { h.units[u] = prop } }
	cmd := func(c, out string) func(*fakeHost) { return func(h *fakeHost) { h.cmds[c] = out } }
	sub := func(p, old, new string) func(*fakeHost) {
		return func(h *fakeHost) {
			if !strings.Contains(h.content[p], old) {
				panic(old)
			}
			h.content[p] = strings.Replace(h.content[p], old, new, 1)
		}
	}
	for _, c := range []struct {
		name  string
		fault func(*fakeHost)
		want  Status
		text  string
	}{
		{"ula in docker", func(h *fakeHost) { h.users["ula"] = Account{995, []string{"ula", "docker"}} }, Fail, "docker"},
		{"ula in operator", func(h *fakeHost) { h.users["ula"] = Account{995, []string{"ula", "ula-operator"}} }, Fail, "ula-operator"},
		{"sudo rule", cmd("sudo -n -l -U ula", "User ula may run the following commands on x:\n (ALL) NOPASSWD: ALL"), Fail, "may use sudo"},
		{"old sudoers file", func(h *fakeHost) { h.files["/etc/sudoers.d/90-ula"] = File{Type: 'f'} }, Fail, "bypass approvals"},
		{"doas rule", func(h *fakeHost) { h.content["/etc/doas.conf"] = "permit nopass ula\n" }, Fail, "doas.conf"},
		{"service down", unit("ula-tierc-broker", "ActiveState=failed"), Fail, "ula-tierc-broker is failed"},
		{"service missing", unit("ulad", "LoadState=not-found"), Fail, "not-found"},
		{"service disabled", unit("ulad", "UnitFileState=disabled"), Warn, "does not start at boot"},
		{"worker as root", unit("ula-worker", "User=root"), Fail, `runs as "root"`},
		{"worker without user", unit("ula-worker", "User="), Fail, `runs as ""`},
		{"broker outside slice", unit("ula-tierc-broker", "Slice=system.slice"), Fail, "firewall"},
		{"stale unit", unit("ulad", "NeedDaemonReload=yes"), Warn, "changed since"},
		{"socket missing", remove("/run/ula/tierc.sock"), Fail, "tierc.sock"},
		{"fake socket", func(h *fakeHost) { h.files["/run/ula/worker.sock"] = File{'s', 0o666, "ula", "ula"} }, Fail, "worker.sock"},
		{"no worker", func(h *fakeHost) { h.status = strings.Replace(h.status, "true", "false", 1) }, Fail, "not connected"},
		{"vault readable", chmod(vault, 0o644), Fail, "sudo chmod 0600 " + vault},
		{"vault owner", func(h *fakeHost) { h.files[vault] = File{'f', 0o600, "ula", "ula-net"} }, Fail, vault},
		{"vault is a link", func(h *fakeHost) { h.files[vault] = File{'l', 0o777, "ulad", "ula-net"} }, Fail, "regular file"},
		{"old vault", func(h *fakeHost) { h.files["/etc/ula/secrets.vault"] = File{Type: 'f'} }, Fail, "still holds secrets"},
		{"config writable", chmod(configFile, 0o666), Fail, configFile},
		{"workspace too strict", chmod("/var/lib/ula/workspace", 0o700), Warn, "may not work"},
		{"page cache open", chmod("/var/lib/ula/docs-offline", 0o755), Fail, "docs-offline"},
		{"polkit changed", sub(installed["90-ula.rules.polkit"], "Result.NO", "Result.YES"), Warn, "differs"},
		{"polkit missing", remove(installed["90-ula.rules.polkit"]), Fail, "is missing"},
		{"tier C open", chmod(lib+"ula-etc-patch", 0o750), Fail, "ula-etc-patch"},
		{"helper missing", remove(lib + "ula-fs"), Fail, "ula-fs is missing"},
		{"helper without caps", func(h *fakeHost) { h.caps[lib+"ula-dmesg"] = "" }, Fail, "lacks cap_syslog"},
		{"unexpected caps", func(h *fakeHost) { h.caps[lib+"ula-fs"] = "cap_sys_admin=ep" }, Fail, "cap_sys_admin"},
		{"setuid helper", chmod(lib+"ula-doc", 0o4750), Fail, "4750"},
		{"helper ACL", cmd("getfacl -cp "+lib+"ula-uinput", "user::rwx\nuser:ula:r-x\nuser:bob:r-x\ngroup::r-x\nother::---\n"), Fail, "bob"},
		{"extra helper", func(h *fakeHost) { h.files[lib+"ula-old"] = File{'f', 0o750, "root", "ula"} }, Warn, "ula-old"},
		{"no firewall", cmd(cmdInet, ""), Fail, "not loaded"},
		{"no nft", func(h *fakeHost) { delete(h.cmds, cmdInet); delete(h.cmds, cmdNetdev) }, Fail, "nft is not installed"},
		{"user rule gone", cmd(cmdInet, strings.Replace(nftInet, "meta skuid 995 counter packets 12 bytes 720 drop", "", 1)), Fail, "does not block the user ula"},
		{"rule for another UID", cmd(cmdInet, strings.ReplaceAll(nftInet, "skuid 995", "skuid 996")), Fail, "does not block the user ula"},
		{"slice rule gone", cmd(cmdInet, strings.Replace(nftInet, "counter packets 0 bytes 0 drop", "accept", 1)), Fail, "root helpers"},
		{"no ICMP rule", cmd(cmdInet, strings.Replace(nftInet, "meta skuid 995 meta l4proto icmp ip ttl 1 accept", "", 1)), Warn, "ICMP"},
		{"extra accept", cmd(cmdInet, strings.Replace(nftInet, "\t\tmeta skuid 995 meta l4proto icmp", "\t\ttcp dport 443 accept\n\t\tmeta skuid 995 meta l4proto icmp", 1)), Warn, "differs"},
		{"firewall ineffective", func(h *fakeHost) { h.ulaOpen = true }, Fail, "was not blocked"},
		{"no link-layer table", cmd(cmdNetdev, ""), Warn, "ula_l2_egress is not loaded"},
		{"link-layer drop gone", cmd(cmdNetdev, strings.Replace(nftNetdev, "counter packets 0 bytes 0 drop", "", 1)), Fail, "does not limit"},
		{"new interface", func(h *fakeHost) { h.ifs = append(h.ifs, "wlan0") }, Warn, "does not cover: wlan0"},
		{"VNC open", sub(procTCP, "0100007F:170C", "00000000:170C"), Fail, "0.0.0.0:5900"},
		{"web open", sub(procTCP, "0100007F:20E4", "B97AA8C0:20E4"), Warn, "192.168.122.185:8420"},
		{"no landlock", func(h *fakeHost) { h.landlock = 0 }, Fail, "Landlock"},
		{"no display", remove("/run/ula/x11/display"), Fail, "not running"},
		{"X socket of another user", func(h *fakeHost) { h.files["/tmp/.X11-unix/X99"] = File{'s', 0o777, "bob", "bob"} }, Fail, "X99"},
		{"cookie readable", cmd(cmdXauth, "user::rw-\nuser:ulad:r--\ngroup::---\nother::r--\n"), Fail, "xauth"},
		{"cookie without ACL", cmd(cmdXauth, "user::rw-\ngroup::---\nother::---\n"), Fail, "xauth"},
		{"display open to everyone", func(h *fakeHost) { h.xOpen = true }, Fail, "any local user"},
		{"no VNC password", remove("/run/ula/x11/vnc.passwd"), Warn, "VNC"},
		{"unknown key", sub(configFile, "offline_only", "offline_onyl"), Warn, "offline_onyl"},
		{"bad bool", sub(configFile, "offline_only = false", "offline_only = maybe"), Warn, "maybe"},
		{"bad policy", sub(configFile, `approval_policy = "tier_c_all"`, `approval_policy = "none"`), Warn, "none"},
		{"bad fetch mode", sub(configFile, `mode = "sources"`, `mode = "all"`), Fail, "does not start"},
		{"proxy port", sub(configFile, "127.0.0.1:3142", "127.0.0.1:3143"), Warn, "proxy_listen"},
		{"auto approval", func(h *fakeHost) { h.status = strings.Replace(h.status, "tier_c_all", "auto", 1) }, Warn, "without asking"},
	} {
		h := healthy(t)
		c.fault(h)
		var bad []Result
		for _, r := range Run(h, sock) {
			if r.Status != Pass {
				bad = append(bad, r)
			}
		}
		if len(bad) != 1 || bad[0].Status != c.want || !strings.Contains(bad[0].Message+bad[0].Fix, c.text) {
			t.Errorf("%s: want one %s with %q, got %+v", c.name, c.want, c.text, bad)
		}
	}
}

func TestWithoutRoot(t *testing.T) {
	h := healthy(t)
	h.euid, h.groups = 1000, []string{"ula-operator"}
	polkit := installed["90-ula.rules.polkit"]
	h.denied[polkit], h.denied["/var/log/ula/tasks"] = true, true
	skipped := map[string]bool{}
	for _, r := range Run(h, sock) {
		switch r.Status {
		case Skip:
			skipped[r.Name] = true
		case Pass:
		default:
			t.Errorf("%+v", r)
		}
	}
	for _, n := range []string{"firewall", "link-layer firewall", "firewall works", "sudo rights of ula", "sudo rights of ulad", polkit, "/var/log/ula/tasks"} {
		if !skipped[n] {
			t.Errorf("%s was not reported as skipped", n)
		}
	}
	// ulad drops connections of users outside ula-operator.
	h.groups, h.status = nil, ""
	if n := Count(Run(h, sock)); n[Warn] != 1 || n[Fail] != 0 {
		t.Errorf("outsider: %v", n)
	}
	h.euid = 0
	if n := Count(Run(h, sock)); n[Fail] != 1 {
		t.Errorf("ulad silent for root: %v", n)
	}
}

func TestNotInstalled(t *testing.T) {
	rs := Run(&fakeHost{landlock: 6}, sock)
	if len(rs) != 1 || rs[0].Status != Fail || !strings.Contains(rs[0].Message, "not installed") {
		t.Errorf("%+v", rs)
	}
}

func TestFormat(t *testing.T) {
	rs := []Result{{"a", "x", Pass, "fine", ""}, {"a", "y", Fail, "broken", "repair it"}, {"b", "z", Pass, "good", ""}}
	want := "[FAIL] a: broken\n       fix: repair it\n[PASS] a: 1 of 2 checks passed\n[PASS] b: 1 of 1 checks passed\n\n2 passed, 1 failed, 0 warnings, 0 skipped\n"
	if got := Format(rs, false); got != want {
		t.Errorf("got\n%s", got)
	}
	if got := Format(rs, true); !strings.Contains(got, "[PASS] a: fine\n") {
		t.Errorf("verbose:\n%s", got)
	}
}

// The tables here must follow the helpers in the repo and install.sh.
func TestTablesMatchInstaller(t *testing.T) {
	built := map[string]string{} // name -> tier
	for _, tier := range []string{"tier_a", "tier_b", "tier_c"} {
		files, _ := filepath.Glob("../../helpers/" + tier + "/*.c")
		for _, f := range files {
			built[strings.TrimSuffix(filepath.Base(f), ".c")] = tier
		}
	}
	for n, tier := range built {
		h, ok := helperSetup[n]
		if !ok {
			t.Errorf("%s (%s) is not in helperSetup", n, tier)
		} else if h.root != (tier == "tier_c") || (tier == "tier_a" && h != helper{}) {
			t.Errorf("%s (%s): %+v", n, tier, h)
		}
	}
	for n := range helperSetup {
		if built[n] == "" {
			t.Errorf("%s is in helperSetup but not in helpers/", n)
		}
	}
	data, err := os.ReadFile("../../scripts/install.sh")
	if err != nil {
		t.Fatal(err)
	}
	script := string(data)
	seen := map[string]string{}
	for _, m := range regexp.MustCompile(`run_cmd setcap (\S+)=(ep|p) "\$LIBEXEC/([a-z0-9-]+)"`).FindAllStringSubmatch(script, -1) {
		caps := strings.Split(m[1], ",")
		sort.Strings(caps)
		seen[m[3]] = strings.Join(caps, ",") + "=" + m[2]
	}
	for n, h := range helperSetup {
		if h.caps != seen[n] {
			t.Errorf("%s: capabilities %q, install.sh sets %q", n, h.caps, seen[n])
		}
		if h.root && !regexp.MustCompile(`for tierc in [^;]*\b`+n+`\b`).MatchString(script) {
			t.Errorf("install.sh does not restrict %s to root", n)
		}
	}
	for n, p := range installed {
		if !strings.Contains(script, fmt.Sprintf(`"$SRC_DIR/configs/%s" "$ROOT%s"`, n, p)) {
			t.Errorf("install.sh does not install %s to %s", n, p)
		}
	}
	for _, n := range helperScripts {
		if !strings.Contains(script, `"$SRC_DIR/scripts/`+n+`"`) {
			t.Errorf("install.sh does not install %s", n)
		}
	}
}
