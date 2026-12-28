package doctor

import (
	"net"
	"os"
	"path/filepath"
	"testing"

	"golang.org/x/sys/unix"
)

func TestDecodeCaps(t *testing.T) {
	// xattrs of ula-net-diag and ula-dmesg on a Debian 13 VM
	for want, b := range map[string][]byte{
		"cap_net_bind_service,cap_net_raw=ep": {1, 0, 0, 2, 0, 0x24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
		"cap_syslog=ep":                       {1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0},
		"cap_5=p":                             {0, 0, 0, 2, 0x20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	} {
		if got, err := decodeCaps(b); err != nil || got != want {
			t.Errorf("got %q, %v, want %q", got, err, want)
		}
	}
	if _, err := decodeCaps([]byte{1, 2}); err == nil {
		t.Error("short data accepted")
	}
}

func TestHost(t *testing.T) {
	sys, err := Host()
	if err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	p := filepath.Join(dir, "f")
	if err := os.WriteFile(p, nil, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(p, 0o640|os.ModeSetgid); err != nil {
		t.Fatal(err)
	}
	if f, err := sys.Stat(p); err != nil || f.Type != 'f' || f.Mode != 0o2640 {
		t.Errorf("Stat: %+v, %v", f, err)
	}
	if c, err := sys.Caps(p); err != nil || c != "" {
		t.Errorf("Caps: %q, %v", c, err)
	}
	if out, code, err := sys.Run("sh", "-c", "echo hi; exit 3"); out != "hi\n" || code != 3 || err != nil {
		t.Errorf("Run: %q, %d, %v", out, code, err)
	}
	if _, _, err := sys.Run("no-such-program-ula"); err == nil {
		t.Error("Run: missing program without error")
	}
	ln, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Skip(err)
	}
	addr := ln.Addr().String()
	if ok, err := sys.ConnectAs(unix.Getuid(), addr); !ok || err != nil {
		t.Errorf("ConnectAs: %v, %v", ok, err)
	}
	ln.Close()
	if ok, err := sys.ConnectAs(unix.Getuid(), addr); ok || err != nil {
		t.Errorf("ConnectAs closed port: %v, %v", ok, err)
	}
	if unix.Getuid() != 0 {
		if _, err := sys.ConnectAs(0, addr); err == nil {
			t.Error("ConnectAs another user without root must be an error, not a result")
		}
	}
}
