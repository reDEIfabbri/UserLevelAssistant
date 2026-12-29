package doctor

import (
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"net"
	"path"
	"regexp"
	"sort"
	"strconv"
	"strings"

	"ula/configs"
	"ula/internal/fetch"
	"ula/internal/paths"
	"ula/internal/settings"
)

func contains(list []string, s string) bool {
	for _, x := range list {
		if x == s {
			return true
		}
	}
	return false
}

// Groups that would give the assistant's user devices, logs, root, or the
// operator's or daemon's rights.
var forbiddenGroups = []string{"root", "sudo", "wheel", "admin", "adm", "disk", "docker", "lxd", "incus", "libvirt", "kvm",
	"video", "audio", "render", "input", "kmem", "shadow", "systemd-journal", "ula-operator", "ula-net", "ula-uinput"}

func (c *checker) accounts() {
	for _, u := range []struct {
		name string
		to   *Account
	}{{"ula", &c.ula}, {"ulad", &c.ulad}} {
		a, err := c.sys.User(u.name)
		if err != nil {
			a.UID = -1
			c.fail("user "+u.name, reinstall, "user %s does not exist", u.name)
		} else if a.UID == 0 {
			c.fail("user "+u.name, "", "user %s has UID 0", u.name)
		} else {
			c.pass("user "+u.name, "user %s exists (UID %d)", u.name, a.UID)
		}
		*u.to = a
	}
	if c.ula.UID < 0 || c.ulad.UID < 0 {
		return
	}
	if c.ula.UID == c.ulad.UID {
		c.fail("separate users", "", "ula and ulad have the same UID %d", c.ula.UID)
	}
	var bad []string
	for _, g := range c.ula.Groups {
		if contains(forbiddenGroups, g) {
			bad = append(bad, g)
		}
	}
	if len(bad) > 0 {
		c.fail("groups of ula", "sudo gpasswd -d ula "+bad[0], "ula, the assistant's user, is in: %s", strings.Join(bad, ", "))
	} else {
		c.pass("groups of ula", "ula is only in: %s", strings.Join(c.ula.Groups, ", "))
	}

	const legacy = "/etc/sudoers.d/90-ula"
	if _, err := c.sys.Stat(legacy); err == nil {
		c.fail("old sudo rule", "sudo rm "+legacy, "%s from an old version lets the assistant bypass approvals", legacy)
	}
	for _, u := range []string{"ula", "ulad"} {
		name := "sudo rights of " + u
		if !c.root {
			c.skip(name, "%s: needs root", name)
			continue
		}
		out, _, err := c.sys.Run("sudo", "-n", "-l", "-U", u)
		switch {
		case err != nil:
			c.pass(name, "sudo is not installed")
		case strings.Contains(out, "is not allowed to run sudo"):
			c.pass(name, "%s may not use sudo", u)
		case strings.Contains(out, "may run the following"):
			c.fail(name, "remove the rule from /etc/sudoers or /etc/sudoers.d", "%s may use sudo", u)
		default:
			c.skip(name, "%s: could not read the answer of sudo -l", name)
		}
	}
	data, err := c.sys.ReadFile("/etc/doas.conf")
	if err == nil && regexp.MustCompile(`(?m)^\s*permit\b.*\bulad?\b`).Match(data) {
		c.fail("doas rights", "remove the rule from /etc/doas.conf", "/etc/doas.conf has a permit rule that names ula or ulad")
	} else if err != nil && !errors.Is(err, fs.ErrNotExist) {
		c.unreadable("doas rights", "/etc/doas.conf", err)
	}
}

func (c *checker) services() {
	for _, u := range []struct{ unit, user, slice string }{
		{"ula-worker", "ula", "ula-worker.slice"},
		{"ula-tierc-broker", "root", "ula-worker.slice"},
		{"ulad", "ulad", ""},
	} {
		out, _, err := c.sys.Run("systemctl", "show", u.unit+".service", "-p", "LoadState,ActiveState,SubState,UnitFileState,User,Slice,NeedDaemonReload,DropInPaths")
		if err != nil {
			c.skip(u.unit, "%s: systemctl is not available", u.unit)
			continue
		}
		p := map[string]string{}
		for _, l := range strings.Split(out, "\n") {
			k, v, _ := strings.Cut(l, "=")
			p[k] = v
		}
		logs := "journalctl -u " + u.unit + " -b"
		switch {
		case p["LoadState"] == "":
			c.skip(u.unit, "%s: systemd did not answer", u.unit)
			continue
		case p["LoadState"] != "loaded":
			c.fail(u.unit, reinstall, "%s.service is %s", u.unit, p["LoadState"])
			continue
		case p["ActiveState"] != "active":
			c.fail(u.unit, "sudo systemctl start "+u.unit+"; for the reason: "+logs, "%s is %s (%s)", u.unit, p["ActiveState"], p["SubState"])
		case p["DropInPaths"] != "":
			c.pass(u.unit, "%s is running, changed by %s", u.unit, p["DropInPaths"])
		default:
			c.pass(u.unit, "%s is running", u.unit)
		}
		if p["UnitFileState"] != "enabled" {
			c.warn(u.unit+" at boot", "sudo systemctl enable "+u.unit, "%s does not start at boot (%s)", u.unit, p["UnitFileState"])
		}
		if p["User"] != u.user && !(u.user == "root" && p["User"] == "") {
			c.fail(u.unit+" user", "check the unit's drop-in files", "%s runs as %q instead of %s", u.unit, p["User"], u.user)
		}
		if u.slice != "" && p["Slice"] != u.slice {
			c.fail(u.unit+" slice", "check the unit's drop-in files", "%s runs in %q instead of %s, so the firewall does not cover it fully", u.unit, p["Slice"], u.slice)
		}
		if p["NeedDaemonReload"] == "yes" {
			c.warn(u.unit+" reload", "sudo systemctl daemon-reload && sudo systemctl restart "+u.unit, "the unit file of %s changed since systemd read it", u.unit)
		}
	}

	runDir := path.Dir(c.sock)
	for _, s := range []struct{ path, owner string }{
		{c.sock, "ulad"},
		{paths.WorkerSock(runDir), "ulad"},
		{path.Join(runDir, "doc-proxy.sock"), "ulad"},
		{paths.TierCSock(runDir), "root"},
	} {
		f, err := c.sys.Stat(s.path)
		name := path.Base(s.path)
		switch {
		case errors.Is(err, fs.ErrNotExist):
			c.fail(name, "", "%s does not exist", s.path)
		case err != nil:
			c.unreadable(name, s.path, err)
		case f.Type != 's' || f.Owner != s.owner:
			c.fail(name, "", "%s is not a socket owned by %s (%s)", s.path, s.owner, f)
		default:
			c.pass(name, "%s exists", s.path)
		}
	}

	data, err := c.sys.Get(c.sock, "/v1/status")
	var st struct {
		Backend         string            `json:"backend"`
		WorkerConnected *bool             `json:"worker_connected"`
		Prefs           map[string]string `json:"prefs"`
	}
	switch {
	case err != nil && !c.root && !c.sys.InGroup("ula-operator"):
		c.warn("ulad answers", "sudo usermod -aG ula-operator \"$USER\", then log in again", "you are not in the group ula-operator, so ulad does not answer you")
	case err != nil:
		c.fail("ulad answers", "journalctl -u ulad -b", "ulad does not answer on %s", c.sock)
	case json.Unmarshal(data, &st) != nil || st.WorkerConnected == nil:
		c.fail("ulad answers", "", "ulad sent an unexpected answer on %s", c.sock)
	default:
		c.pass("ulad answers", "ulad answers (backend %s)", st.Backend)
		c.policy = st.Prefs["approval_policy"]
		if *st.WorkerConnected {
			c.pass("worker connected", "the worker is connected to ulad")
		} else {
			c.fail("worker connected", "sudo systemctl restart ula-worker; if it just started, try again in a few seconds", "the worker is not connected to ulad, so no task can run")
		}
	}
}

// want describes how a file must look.
type want struct {
	path         string
	typ          byte
	mode         uint32
	owner, group string
	optional     bool // may be missing
	stricter     bool // fewer permissions are fine
}

func (c *checker) checkFile(w want, fix string) bool {
	f, err := c.sys.Stat(w.path)
	if errors.Is(err, fs.ErrNotExist) {
		if !w.optional {
			c.fail(w.path, reinstall, "%s is missing", w.path)
		}
		return false
	}
	if err != nil {
		c.unreadable(w.path, w.path, err)
		return false
	}
	if fix == "" {
		fix = fmt.Sprintf("sudo chown %s:%s %s && sudo chmod %04o %s", w.owner, w.group, w.path, w.mode, w.path)
	}
	wanted := fmt.Sprintf("%04o %s:%s", w.mode, w.owner, w.group)
	switch {
	case f.Type != w.typ:
		c.fail(w.path, "", "%s is not the expected kind of file (%s)", w.path, map[byte]string{'f': "regular file", 'd': "directory"}[w.typ])
	case f.Owner != w.owner, f.Group != w.group && f.Mode&0o070 != 0, f.Mode&^w.mode != 0:
		c.fail(w.path, fix, "%s is %s, expected %s", w.path, f, wanted)
	case f.Mode != w.mode && !w.stricter:
		c.warn(w.path, fix, "%s is %s, expected %s; some functions may not work", w.path, f, wanted)
	default:
		c.pass(w.path, "%s is %s", w.path, f)
	}
	return true
}

// installed maps the shipped system files to where install.sh puts them.
var installed = map[string]string{
	"90-ula-egress.nft":        "/etc/nftables.d/90-ula-egress.nft",
	"90-ula.rules.polkit":      "/etc/polkit-1/rules.d/90-ula.rules",
	"90-ula.rules.udev":        "/etc/udev/rules.d/90-ula.rules",
	"ula-l2-egress.nft.in":     "/etc/ula/l2-egress.nft.in",
	"ulad.service":             "/etc/systemd/system/ulad.service",
	"ula-worker.service":       "/etc/systemd/system/ula-worker.service",
	"ula-tierc-broker.service": "/etc/systemd/system/ula-tierc-broker.service",
	"ula-l2-egress.service":    "/etc/systemd/system/ula-l2-egress.service",
	"ula-worker.slice":         "/etc/systemd/system/ula-worker.slice",
	"ula.tmpfiles":             "/etc/tmpfiles.d/ula.conf",
}

func (c *checker) files() {
	x := func(p string) want { return want{path: p, typ: 'f', mode: 0o755, owner: "root", group: "root"} }
	etc := func(p string) want { return want{path: p, typ: 'f', mode: 0o644, owner: "root", group: "root"} }
	dir := func(p string, mode uint32, owner, group string) want {
		return want{path: p, typ: 'd', mode: mode, owner: owner, group: group}
	}
	docs := dir("/var/lib/ula/docs-offline", 0o700, "ulad", "ula-net")
	docs.optional = true // created with the first page
	for _, w := range []want{
		x("/usr/local/sbin/ulad"), x("/usr/local/sbin/ula-worker"), x("/usr/local/sbin/ula-tierc-broker"), x("/usr/local/bin/ula"),
		dir("/etc/ula", 0o755, "root", "root"), etc("/etc/ula/config.toml"), etc("/etc/ula/i3.conf"),
		dir(paths.StateDir, 0o755, "ulad", "ula-net"),
		{path: "/var/lib/ula/secrets.vault", typ: 'f', mode: 0o600, owner: "ulad", group: "ula-net"},
		{path: "/var/lib/ula/secrets.bind", typ: 'f', mode: 0o600, owner: "ulad", group: "ula-net", optional: true},
		docs,
		dir("/var/lib/ula/config-history.git", 0o700, "root", "root"),
		dir("/var/lib/ula/workspace", 0o770, "ula", "ula-net"),
		dir("/var/lib/ula-net", 0o700, "ulad", "ula-net"),
		dir("/var/cache/ula/pkg-local", 0o711, "root", "root"),
		dir("/var/cache/ula/fw-stage", 0o711, "root", "root"),
		dir(paths.LogDir, 0o2750, "ulad", "ula"),
		dir("/var/log/ula/tasks", 0o2750, "ulad", "ula"),
		dir(paths.RunDir, 0o755, "ulad", "ula-net"),
		dir("/run/ula/mounts", 0o750, "root", "ula"),
		{path: "/run/ula/webui.token", typ: 'f', mode: 0o640, owner: "ulad", group: "ula-net", optional: true, stricter: true},
	} {
		c.checkFile(w, "")
	}
	if _, err := c.sys.Stat("/etc/ula/secrets.vault"); err == nil {
		c.fail("old vault", "run scripts/install.sh again: it moves the entries to /var/lib/ula/secrets.vault", "/etc/ula/secrets.vault from an old version still holds secrets")
	}

	var names []string
	for n := range installed {
		names = append(names, n)
	}
	sort.Strings(names)
	for _, n := range names {
		p := installed[n]
		if !c.checkFile(etc(p), "") {
			continue
		}
		shipped, _ := configs.Files.ReadFile(n)
		data, err := c.sys.ReadFile(p)
		if err != nil {
			c.unreadable(p+" content", p, err)
		} else if string(data) != string(shipped) {
			c.warn(p+" content", "if you did not change it: "+reinstall, "%s differs from the file shipped with this version of ula", p)
		} else {
			c.pass(p+" content", "%s is unchanged", p)
		}
	}
}

// helper describes how install.sh sets up a helper program.
type helper struct {
	caps  string // Tier B: file capabilities
	group string // Tier B: setgid group, with an ACL entry for ula
	root  bool   // Tier C: only root may run it
}

var helperSetup = map[string]helper{
	"ula-doc": {}, "ula-fs": {}, "ula-gui": {}, "ula-hw-probe": {}, "ula-launch": {}, "ula-see": {}, "ula-slice": {}, "ula-pkg-verify": {}, "ula-sec-audit": {}, "ula-svc": {},
	"ula-dmesg":          {caps: "cap_syslog=ep"},
	"ula-pci-diag":       {caps: "cap_sys_admin=ep"},
	"ula-net-diag":       {caps: "cap_net_bind_service,cap_net_raw=ep"},
	"ula-net-ctl":        {caps: "cap_net_admin=ep"},
	"ula-sock-diag":      {caps: "cap_dac_read_search,cap_sys_ptrace=ep"},
	"ula-fw-diag":        {caps: "cap_net_admin=ep"},
	"ula-smart-diag":     {caps: "cap_dac_read_search,cap_sys_admin,cap_sys_rawio=ep"},
	"ula-fs-diag":        {caps: "cap_dac_read_search=ep"},
	"ula-proc-diag":      {caps: "cap_dac_read_search,cap_sys_ptrace=p"},
	"ula-dmi-acpi":       {caps: "cap_dac_read_search=p"},
	"ula-crash-irq-diag": {caps: "cap_dac_read_search=p"},
	"ula-power-thermal":  {caps: "cap_dac_override=p"},
	"ula-usb-ctl":        {caps: "cap_dac_override=p"},
	"ula-journal":        {group: "systemd-journal"},
	"ula-uinput":         {group: "ula-uinput"},
	"ula-input-diag":     {group: "input"},
	"ula-gpu-diag":       {caps: "cap_dac_read_search=p"},
	"ula-rt-test":        {caps: "cap_sys_nice=p"},
	"ula-etc-snapshot":   {root: true}, "ula-etc-patch": {root: true}, "ula-pkg-install": {root: true},
	"ula-pkg-local": {root: true}, "ula-fw-install": {root: true}, "ula-cert-op": {root: true}, "ula-fsck": {root: true}, "ula-kmod": {root: true}, "ula-mount-ctl": {root: true},
}

var helperScripts = []string{"ula-x11-session", "ula-l2-egress", "ula-x11-panel.py"}

func (c *checker) helpers() {
	dir := paths.LibexecDir
	c.checkFile(want{path: dir, typ: 'd', mode: 0o755, owner: "root", group: "ula"}, "")
	var names []string
	for n := range helperSetup {
		names = append(names, n)
	}
	sort.Strings(names)
	for _, n := range names {
		h, p := helperSetup[n], path.Join(dir, n)
		w := want{path: p, typ: 'f', mode: 0o750, owner: "root", group: "ula"}
		switch {
		case h.root:
			w.mode, w.group = 0o700, "root"
		case h.group != "" && c.sys.HasGroup(h.group):
			w.mode, w.group = 0o2750, h.group
		case h.group != "":
			w.mode = 0o2750
		}
		// chown would drop the capabilities, so always point to the installer.
		if !c.checkFile(w, reinstall) {
			continue
		}
		caps, err := c.sys.Caps(p)
		switch {
		case err != nil:
			c.unreadable(p+" capabilities", p, err)
		case caps == h.caps && caps != "":
			c.pass(p+" capabilities", "%s has %s", p, caps)
		case caps != h.caps && caps == "":
			c.fail(p+" capabilities", reinstall, "%s lacks %s, so it cannot work", p, h.caps)
		case caps != h.caps:
			c.fail(p+" capabilities", reinstall, "%s has %s, expected %q", p, caps, h.caps)
		}
		if h.group != "" {
			c.acl(p, "user:ula:r-x", "r-x", reinstall)
		}
	}
	for _, n := range helperScripts {
		c.checkFile(want{path: path.Join(dir, n), typ: 'f', mode: 0o755, owner: "root", group: "root"}, "")
	}
	entries, err := c.sys.ReadDir(dir)
	if err != nil {
		return // reported above
	}
	for _, n := range entries {
		if _, known := helperSetup[n]; known || contains(helperScripts, n) {
			continue
		}
		c.warn("unknown helper "+n, "remove it if you did not put it there", "%s is not part of this version of ula", path.Join(dir, n))
	}
}

// acl checks that a file has exactly one named ACL entry and that the owning
// group and others have what they should.
func (c *checker) acl(p, entry, group, fix string) {
	name := p + " ACL"
	out, code, err := c.sys.Run("getfacl", "-cp", p)
	if err != nil {
		c.skip(name, "%s: getfacl is not installed", name)
		return
	}
	if code != 0 {
		c.skip(name, "%s: getfacl could not read it", name)
		return
	}
	var named []string
	ok := true
	for _, l := range strings.Fields(strings.ReplaceAll(out, "\t", "\n")) {
		f := strings.Split(l, ":")
		switch {
		case strings.HasPrefix(l, "#"), len(f) != 3:
		case f[0] == "group" && f[1] == "":
			ok = ok && f[2] == group
		case f[0] == "other":
			ok = ok && f[2] == "---"
		case (f[0] == "user" || f[0] == "group") && f[1] != "":
			named = append(named, l)
		}
	}
	if ok && len(named) == 1 && named[0] == entry {
		c.pass(name, "%s: only %s has extra access", p, entry)
		return
	}
	c.fail(name, fix, "%s has unexpected access rights: %s", p, strings.Join(strings.Fields(out), " "))
}

var nftCounter = regexp.MustCompile(` packets \d+ bytes \d+`)

// nftRules returns the rules of a table without counters and quotes, with
// ULA's IDs replaced by names (nft prints the numbers).
func (c *checker) nftRules(text string) []string {
	var out []string
	for _, l := range strings.Split(text, "\n") {
		l = strings.TrimSpace(l)
		if !strings.HasSuffix(l, "accept") && !strings.HasSuffix(l, "drop") && !strings.Contains(l, " jump ") {
			continue
		}
		l = strings.ReplaceAll(nftCounter.ReplaceAllString(l, ""), `"`, "")
		l = strings.Replace(l, fmt.Sprintf("meta skuid %d ", c.ula.UID), "meta skuid ula ", 1)
		l = regexp.MustCompile(`meta skgid != \d+ `).ReplaceAllString(l, "meta skgid != ula-net ")
		out = append(out, l)
	}
	return out
}

var nftDevices = regexp.MustCompile(`devices = (?:\{([^}]*)\}|(\S+))`)

func (c *checker) network() {
	const restart = "sudo systemctl restart ula-worker"
	if !c.root {
		c.skip("firewall", "firewall rules: needs root")
	} else if out, code, err := c.sys.Run("nft", "list", "table", "inet", "ula_egress"); err != nil {
		c.fail("firewall", "install nftables, then "+restart, "nft is not installed, so nothing blocks the assistant's network access")
	} else if code != 0 {
		c.fail("firewall", restart, "the firewall table inet ula_egress is not loaded: the assistant can reach the network")
	} else {
		live := c.nftRules(out)
		shipped, _ := configs.Files.ReadFile("90-ula-egress.nft")
		var userDrop, sliceDrop, icmp bool
		for _, r := range live {
			userDrop = userDrop || r == "meta skuid ula counter drop"
			sliceDrop = sliceDrop || strings.HasPrefix(r, "socket cgroupv2 ") && strings.Contains(r, "ula-worker.slice") && strings.HasSuffix(r, "drop")
			icmp = icmp || r == "meta skuid ula meta l4proto icmp ip ttl 1 accept"
		}
		switch {
		case !userDrop:
			c.fail("firewall", restart, "the table inet ula_egress does not block the user ula")
		case !sliceDrop:
			c.fail("firewall", restart, "the table inet ula_egress does not block root helpers and package scripts (ula-worker.slice)")
		case !icmp:
			c.warn("firewall", restart, "the table inet ula_egress lacks the ICMP exception, so network diagnostics cannot ping the gateway")
		case strings.Join(live, "\n") != strings.Join(c.nftRules(string(shipped)), "\n"):
			c.warn("firewall", restart, "the loaded table inet ula_egress differs from the rules shipped with this version")
		default:
			c.pass("firewall", "the firewall table inet ula_egress is loaded as shipped")
		}
	}
	if c.root {
		c.linkLayer()
	} else {
		c.skip("link-layer firewall", "link-layer firewall rules: needs root")
	}

	cfg := c.settings()
	port := "8420"
	if _, p, err := net.SplitHostPort(cfg["daemon.listen_http"]); err == nil {
		port = p
	}
	c.blocked("127.0.0.1:" + port)
	c.listeners(port)
}

func (c *checker) linkLayer() {
	const name, fix = "link-layer firewall", "sudo systemctl start ula-l2-egress"
	out, code, err := c.sys.Run("nft", "list", "table", "netdev", "ula_l2_egress")
	if err != nil {
		return // reported by the caller
	}
	if code != 0 {
		c.warn(name, fix+" (needs Linux 5.16 or later)", "the firewall table netdev ula_l2_egress is not loaded: ARP, DHCP and LLDP diagnostics refuse to run")
		return
	}
	rules := c.nftRules(out)
	if !contains(rules, "meta skuid ula jump ula_frames") || !contains(rules, "counter drop") {
		c.fail(name, fix, "the table netdev ula_l2_egress does not limit the frames of the user ula")
		return
	}
	covered := map[string]bool{}
	if m := nftDevices.FindStringSubmatch(out); m != nil {
		for _, d := range strings.Split(m[1]+m[2], ",") {
			covered[strings.Trim(strings.TrimSpace(d), `"`)] = true
		}
	}
	ifs, err := c.sys.Interfaces()
	if err != nil {
		c.skip(name, "link-layer firewall: cannot list network interfaces")
		return
	}
	var missing []string
	for _, i := range ifs {
		if !covered[i] {
			missing = append(missing, i)
		}
	}
	if len(missing) > 0 {
		c.warn(name, fix, "the link-layer firewall does not cover: %s", strings.Join(missing, ", "))
		return
	}
	c.pass(name, "the link-layer firewall covers all %d network interfaces", len(ifs))
}

// blocked tries the firewall for real, without leaving this machine: a
// socket of the user ula must not reach ulad's own Web UI port.
func (c *checker) blocked(addr string) {
	const name = "firewall works"
	if !c.root || c.ula.UID <= 0 {
		c.skip(name, "connection test as user ula: needs root")
		return
	}
	if ok, err := c.sys.ConnectAs(0, addr); err != nil || !ok {
		c.skip(name, "connection test as user ula: nothing answers on %s", addr)
		return
	}
	ok, err := c.sys.ConnectAs(c.ula.UID, addr)
	switch {
	case err != nil:
		c.skip(name, "connection test as user ula: %v", err)
	case ok:
		c.fail(name, "sudo systemctl restart ula-worker", "a connection of the user ula to %s was not blocked", addr)
	default:
		c.pass(name, "connections of the user ula are blocked (tested with %s)", addr)
	}
}

// listeners finds TCP ports that ULA's users have opened to the network.
func (c *checker) listeners(webPort string) {
	const name = "open ports"
	found := 0
	for _, p := range []string{"/proc/net/tcp", "/proc/net/tcp6"} {
		data, err := c.sys.ReadFile(p)
		if err != nil {
			if p == "/proc/net/tcp" {
				c.skip(name, "open ports: cannot read %s", p)
				return
			}
			continue
		}
		for _, l := range strings.Split(string(data), "\n") {
			f := strings.Fields(l)
			if len(f) < 8 || f[3] != "0A" {
				continue
			}
			uid, err := strconv.Atoi(f[7])
			if err != nil || uid <= 0 || (uid != c.ula.UID && uid != c.ulad.UID) {
				continue
			}
			ip, port, ok := procAddr(f[1])
			if !ok || ip.IsLoopback() {
				continue
			}
			found++
			addr := net.JoinHostPort(ip.String(), strconv.Itoa(port))
			if uid == c.ulad.UID && strconv.Itoa(port) == webPort {
				c.warn(name, `set listen_http = "127.0.0.1:`+webPort+`" and use an SSH tunnel`, "the Web UI is reachable from the network without encryption (%s)", addr)
			} else {
				c.fail(name, "", "a program of ULA (UID %d) listens on %s, reachable from the network", uid, addr)
			}
		}
	}
	if found == 0 {
		c.pass(name, "ULA only listens on this machine (loopback)")
	}
}

// procAddr decodes an address of /proc/net/tcp: 32-bit words in host order
// (little-endian on every platform ULA supports).
func procAddr(s string) (net.IP, int, bool) {
	h, p, _ := strings.Cut(s, ":")
	raw, err := hex.DecodeString(h)
	port, err2 := strconv.ParseUint(p, 16, 16)
	if err != nil || err2 != nil || (len(raw) != 4 && len(raw) != 16) {
		return nil, 0, false
	}
	for i := 0; i < len(raw); i += 4 {
		binary.BigEndian.PutUint32(raw[i:], binary.LittleEndian.Uint32(raw[i:]))
	}
	return net.IP(raw), int(port), true
}

func (c *checker) sandbox() {
	abi, err := c.sys.Landlock()
	switch {
	case err != nil:
		c.skip("landlock", "Landlock: %v", err)
	case abi == 0:
		c.fail("landlock", "use a kernel with Landlock and keep \"landlock\" in the lsm= boot option", "the kernel does not offer Landlock, so the privileged helpers refuse to run")
	default:
		c.pass("landlock", "Landlock is available (ABI %d)", abi)
	}
}

func (c *checker) desktop() {
	x11 := paths.X11RunDir(paths.RunDir)
	const wait = "it takes a few seconds after a start; otherwise: journalctl -u ula-worker -b"
	display := ":99"
	if data, err := c.sys.ReadFile(path.Join(x11, "display")); err == nil {
		display = strings.TrimSpace(string(data))
	} else {
		c.fail("display", wait, "the virtual desktop is not running")
		return
	}
	host, num, _ := strings.Cut(display, ":")
	network, addr := "unix", "/tmp/.X11-unix/X"+num
	if host != "" {
		n, _ := strconv.Atoi(num)
		network, addr = "tcp", fmt.Sprintf("%s:%d", host, 6000+n)
	}
	const access = "display access"
	switch open, err := c.sys.XOpen(network, addr); {
	case err != nil:
		c.skip(access, "access to the virtual desktop: cannot connect to %s: %v", display, err)
	case open:
		c.fail(access, "remove any \"xhost +\" line from the start-up files in /home/ula, then: sudo systemctl restart ula-worker",
			"any local user can see and control the virtual desktop %s", display)
	default:
		c.pass(access, "the virtual desktop refuses programs without its cookie")
	}
	if host == "" {
		sock := addr
		if f, err := c.sys.Stat(sock); err != nil || f.Type != 's' || f.Owner != "ula" {
			c.fail("display", wait, "the virtual desktop %s has no socket %s owned by ula", display, sock)
		} else {
			c.pass("display", "the virtual desktop %s is running", display)
		}
	} else {
		c.pass("display", "the virtual desktop runs on %s (TCP, because %s is not usable)", display, "/tmp/.X11-unix")
	}
	const restart = "sudo systemctl restart ula-worker"
	for _, f := range []struct{ file, entry, what string }{
		{"xauth", "user:ulad:r--", "the live view does not work"},
		{"vnc.passwd", "group:ula-operator:r--", "VNC is not available"},
	} {
		p := path.Join(x11, f.file)
		st, err := c.sys.Stat(p)
		switch {
		case errors.Is(err, fs.ErrNotExist):
			c.warn(p, restart, "%s is missing: %s", p, f.what)
		case err != nil:
			c.unreadable(p, p, err)
		case st.Owner != "ula":
			c.fail(p, restart, "%s belongs to %s instead of ula", p, st.Owner)
		default:
			c.acl(p, f.entry, "---", restart)
		}
	}
}

const configFile = "/etc/ula/config.toml"

func (c *checker) settings() map[string]string {
	data, err := c.sys.ReadFile(configFile)
	if err != nil {
		return nil
	}
	values, _ := settings.Parse(string(data))
	return values
}

func (c *checker) config() {
	const restart = "correct it, then: sudo systemctl restart ulad"
	data, err := c.sys.ReadFile(configFile)
	if errors.Is(err, fs.ErrNotExist) {
		return // reported in files
	}
	if err != nil {
		c.unreadable(configFile, configFile, err)
		return
	}
	before := len(c.results)
	values, warnings := settings.Parse(string(data))
	for _, w := range warnings {
		c.warn("unknown setting", restart, "%s: %s", configFile, w)
	}
	for _, k := range []string{"brain.strict_local_llm", "brain.quota_sleep_enabled", "doc_proxy.offline_only"} {
		if v, set := values[k]; set && !contains([]string{"true", "false", "1", "0"}, strings.ToLower(v)) {
			c.warn(k, restart, "%s: %s = %q is neither true nor false", configFile, k, v)
		}
	}
	policies := []string{"tier_c_all", "tier_c_pkg", "auto"}
	if v, set := values["daemon.approval_policy"]; set && !contains(policies, v) {
		c.warn("approval_policy", restart, "%s: approval_policy %q is unknown and counts as tier_c_all", configFile, v)
	}
	if v, set := values["daemon.listen_http"]; set {
		if _, _, err := net.SplitHostPort(v); err != nil {
			c.fail("listen_http", restart, "%s: listen_http %q is not an address with a port", configFile, v)
		}
	}
	if f, err := fetch.ParseConfig(string(data), fetch.DefaultConfig()); err != nil {
		c.fail("[fetch]", restart, "%s: %v; ulad does not start with this", configFile, err)
	} else if f.Mode != fetch.ModeOff && f.ProxyListen != fetch.DefaultConfig().ProxyListen {
		c.warn("proxy_listen", restart, "%s: proxy_listen is %q; package downloads only work if ula-tierc-broker.service and 90-ula-egress.nft use the same address", configFile, f.ProxyListen)
	}
	if len(c.results) == before {
		c.pass("settings", "%s is valid", configFile)
	}
	policy, from := c.policy, "the approval policy in use"
	if policy == "" {
		policy, from = values["daemon.approval_policy"], "approval_policy in "+configFile
	}
	if policy == "auto" {
		c.warn("approvals", "ula pref set approval_policy tier_c_all", "%s is auto: most root actions run without asking you", from)
	} else if policy != "" {
		c.pass("approvals", "%s is %s", from, policy)
	}
}
