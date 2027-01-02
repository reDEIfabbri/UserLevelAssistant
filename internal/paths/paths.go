// Package paths holds the default filesystem layout of ULA.
//
// Every built-in default for the configuration, state, log, runtime and
// helper directories comes from here, so a port to another OS changes one
// package instead of call sites (plans/CROSS_PLATFORM_PLAN.md §6.1). Flags
// and ULA_* environment variables still override each value at run time.
//
// Only the Linux layout exists so far; other operating systems get their
// own values together with their platform layer.
package paths

import "path/filepath"

const (
	// ConfigDir holds config.toml, policy files and nftables templates.
	ConfigDir = "/etc/ula"
	// StateDir holds the vault, bindings, fetch ledger and task database.
	StateDir = "/var/lib/ula"
	// LogDir holds per-task logs, patches and replay bundles.
	LogDir = "/var/log/ula"
	// RunDir holds the daemon's sockets and ulad.json.
	RunDir = "/run/ula"
	// LibexecDir holds the compiled C helpers.
	LibexecDir = "/usr/local/libexec/ula"
)

// OperatorSock is the operator socket under runDir.
func OperatorSock(runDir string) string { return filepath.Join(runDir, "operator.sock") }

// WorkerSock is the worker socket under runDir.
func WorkerSock(runDir string) string { return filepath.Join(runDir, "worker.sock") }

// ConnectSock is the socket for AI apps (ULA Connect) under runDir.
func ConnectSock(runDir string) string { return filepath.Join(runDir, "connect", "connect.sock") }

// TierCSock is the Tier C broker socket under runDir.
func TierCSock(runDir string) string { return filepath.Join(runDir, "tierc.sock") }

// TimeHint is the time reference for ula-time-ctl under runDir.
func TimeHint(runDir string) string { return filepath.Join(runDir, "time-hint") }

// X11RunDir is the directory for the worker's X11 session files under runDir.
func X11RunDir(runDir string) string { return filepath.Join(runDir, "x11") }

// DaemonMeta is ulad.json under runDir.
func DaemonMeta(runDir string) string { return filepath.Join(runDir, "ulad.json") }
