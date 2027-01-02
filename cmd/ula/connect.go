package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strings"
	"syscall"

	"ula/internal/paths"
)

// `ula connect <app>` starts an AI app as the user "ula-app" in a closed-off
// area (plans/specs/04_system_and_deploy/ula_connect.md). systemd-run does the
// work: systemd starts the app, and asks for an administrator's password
// through polkit. ULA itself gets no new privilege.

const connectHome = "/var/lib/ula-app"

// mcpServers names `ula mcp` for apps that take this common format.
const mcpServers = `{"mcpServers":{"ula":{"type":"stdio","command":"/usr/local/bin/ula","args":["mcp"]}}}`

type connectApp struct {
	title string
	bin   string
	args  []string
}

// Only apps whose provider permits this way of use, unmodified and with all of
// their own login methods (ula_connect.md section 2).
var connectApps = map[string]connectApp{
	// --tools "" switches the app's own shell and file tools off. They would
	// only see the closed-off area and confuse the answer.
	"claude": {"Claude Code", "claude", []string{"--strict-mcp-config", "--mcp-config=" + mcpServers, "--tools=", "--allowedTools=mcp__ula"}},
	// Not an AI app: for installing one, and to look at the closed-off area.
	"shell": {"a shell", "bash", []string{"--noprofile", "--norc"}},
}

// connectRules is the firewall table of ula-app.
const connectRules = "/etc/nftables.d/91-ula-connect.nft"

// connectPath is the app's PATH: its own programs first, then the system's.
var connectPath = []string{connectHome + "/.local/bin", "/usr/local/bin", "/usr/bin", "/bin"}

// connectProps confines the app. The root directory is empty, and only what is
// listed here exists in it.
func connectProps(etc []string, resolv string) []string {
	p := []string{
		"User=ula-app", "Group=ula-app",
		"WorkingDirectory=" + connectHome,
		// As root, before the app. If it fails, the app does not start.
		"ExecStartPre=+/usr/sbin/nft -f " + connectRules,
		"BindReadOnlyPaths=" + connectRules, // nft runs as root, but in the same view
		"TemporaryFileSystem=/:ro",
		"BindReadOnlyPaths=/usr -/opt",
		"BindReadOnlyPaths=" + filepath.Dir(paths.ConnectSock(paths.RunDir)),
		"BindPaths=" + connectHome,
		"MountAPIVFS=yes", "PrivateTmp=yes", "PrivateDevices=yes", "PrivateIPC=yes",
		"ProtectProc=invisible", "ProtectKernelTunables=yes", "ProtectKernelModules=yes", "ProtectKernelLogs=yes",
		"ProtectControlGroups=yes", "ProtectClock=yes", "ProtectHostname=yes",
		"NoNewPrivileges=yes", "CapabilityBoundingSet=", "AmbientCapabilities=",
		"RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6", "RestrictNamespaces=yes", "RestrictSUIDSGID=yes", "RestrictRealtime=yes",
		"LockPersonality=yes", "SystemCallArchitectures=native",
		"SystemCallFilter=@system-service", "SystemCallErrorNumber=EPERM",
		"UMask=0077", "MemoryPressureWatch=off", "MemoryMax=4G", "TasksMax=512", "KillMode=control-group",
	}
	for _, l := range []string{"/bin", "/sbin", "/lib", "/lib64"} {
		p = append(p, "BindReadOnlyPaths=-"+l)
	}
	for _, e := range etc {
		p = append(p, "BindReadOnlyPaths=-"+e)
	}
	if resolv != "" {
		p = append(p, "BindReadOnlyPaths="+resolv+":/etc/resolv.conf")
	}
	return p
}

// connectEtc is what programs need to find names, certificates and libraries.
var connectEtc = []string{
	"/etc/ssl", "/etc/pki", "/etc/ca-certificates", "/etc/ca-certificates.conf", "/etc/passwd", "/etc/group", "/etc/nsswitch.conf",
	"/etc/hosts", "/etc/host.conf", "/etc/gai.conf", "/etc/localtime", "/etc/ld.so.cache", "/etc/alternatives", "/etc/terminfo",
}

func connectArgv(app connectApp, term string, extra []string) []string {
	resolv, err := filepath.EvalSymlinks("/etc/resolv.conf")
	if err != nil {
		resolv = ""
	}
	argv := []string{"systemd-run", "--quiet", "--pty", "--wait", "--collect", "--service-type=exec", "--expand-environment=no",
		"--description=ULA Connect: " + app.title}
	for _, p := range connectProps(connectEtc, resolv) {
		argv = append(argv, "-p", p)
	}
	for _, e := range []string{"HOME=" + connectHome, "PATH=" + strings.Join(connectPath, ":"), "TERM=" + term, "LANG=C.UTF-8", "SHELL=/bin/bash"} {
		argv = append(argv, "-E", e)
	}
	// env finds the program in the app's PATH; systemd would use its own.
	argv = append(argv, "--", "/usr/bin/env", app.bin)
	return append(append(argv, app.args...), extra...)
}

func cmdConnect(rest []string, show bool) {
	names := make([]string, 0, len(connectApps))
	for n := range connectApps {
		names = append(names, n)
	}
	sort.Strings(names)
	if len(rest) == 0 {
		fmt.Fprintf(os.Stderr, "Usage: ula connect [--show] <app> [-- app options]\nApps: %s\n", strings.Join(names, ", "))
		os.Exit(2)
	}
	app, ok := connectApps[rest[0]]
	if !ok {
		fmt.Fprintf(os.Stderr, "ula connect: unknown app %q (known: %s)\n", rest[0], strings.Join(names, ", "))
		os.Exit(2)
	}
	term := os.Getenv("TERM")
	if term == "" {
		term = "linux"
	}
	argv := connectArgv(app, term, rest[1:])
	if show {
		for _, a := range argv {
			fmt.Printf("%q\n", a)
		}
		return
	}
	if _, err := os.Stat(paths.ConnectSock(paths.RunDir)); err != nil {
		fmt.Fprintln(os.Stderr, "ula connect: ULA Connect is off. Set enabled = true below [connect] in /etc/ula/config.toml and run: sudo systemctl restart ulad")
		os.Exit(1)
	}
	bin, err := exec.LookPath("systemd-run")
	if err != nil {
		fmt.Fprintln(os.Stderr, "ula connect: needs systemd (systemd-run was not found)")
		os.Exit(1)
	}
	if err := syscall.Exec(bin, argv, os.Environ()); err != nil {
		fmt.Fprintf(os.Stderr, "ula connect: %v\n", err)
		os.Exit(1)
	}
}
