package paths

import "testing"

// The Linux layout is part of the install contract (install.sh, systemd
// units, polkit and AppArmor rules, man pages). These values must not move.
func TestLinuxLayoutUnchanged(t *testing.T) {
	cases := map[string][2]string{
		"ConfigDir":    {ConfigDir, "/etc/ula"},
		"StateDir":     {StateDir, "/var/lib/ula"},
		"LogDir":       {LogDir, "/var/log/ula"},
		"RunDir":       {RunDir, "/run/ula"},
		"LibexecDir":   {LibexecDir, "/usr/local/libexec/ula"},
		"OperatorSock": {OperatorSock(RunDir), "/run/ula/operator.sock"},
		"WorkerSock":   {WorkerSock(RunDir), "/run/ula/worker.sock"},
		"TierCSock":    {TierCSock(RunDir), "/run/ula/tierc.sock"},
		"X11RunDir":    {X11RunDir(RunDir), "/run/ula/x11"},
		"DaemonMeta":   {DaemonMeta(RunDir), "/run/ula/ulad.json"},
	}
	for name, c := range cases {
		if c[0] != c[1] {
			t.Errorf("%s = %q, want %q", name, c[0], c[1])
		}
	}
}
