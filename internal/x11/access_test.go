package x11

import (
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

func TestOpenTo(t *testing.T) {
	for _, tc := range []struct {
		a    Access
		want string
	}{
		{Access{Enabled: true}, ""},
		{Access{Enabled: true, Entries: []string{"localuser:ula"}}, ""},
		{Access{Enabled: true, Entries: []string{"localuser:ula", "localuser:bob", "all local users"}}, "localuser:bob, all local users"},
		{Access{Entries: []string{"localuser:ula"}}, "everyone"},
	} {
		if got := tc.a.OpenTo("ula"); got != tc.want {
			t.Errorf("%+v: %q, want %q", tc.a, got, tc.want)
		}
	}
}

func TestDamagedAuthority(t *testing.T) {
	f := filepath.Join(t.TempDir(), "xauth")
	for _, data := range []string{"", "\xff", "\xff\xff\x00\x09ab", "\xff\xff\x00\x00\x00\x0277\x00\x01x\x00\x01y"} {
		if err := os.WriteFile(f, []byte(data), 0o600); err != nil {
			t.Fatal(err)
		}
		if c, err := readCookie(f, "77"); err == nil {
			t.Errorf("%q gives the cookie %q", data, c)
		}
	}
}

// Against a real X server.
func TestQuery(t *testing.T) {
	for _, p := range []string{"Xvfb", "xauth", "xhost"} {
		if _, err := exec.LookPath(p); err != nil {
			t.Skipf("%s is not installed", p)
		}
	}
	num := 0
	for n := 80; n < 99 && num == 0; n++ {
		if _, err := os.Stat("/tmp/.X11-unix/X" + strconv.Itoa(n)); err != nil {
			num = n
		}
	}
	if num == 0 { // never :0, which is the desktop of whoever runs this
		t.Fatal("no free display from :80 to :98; remove old /tmp/.X11-unix/X* and /tmp/.X*-lock files")
	}
	display, auth := ":"+strconv.Itoa(num), filepath.Join(t.TempDir(), "xauth")
	if out, err := exec.Command("xauth", "-q", "-f", auth, "add", display, ".", strings.Repeat("5a", 16)).CombinedOutput(); err != nil {
		t.Fatalf("xauth: %v %s", err, out)
	}
	// Without -noreset the server forgets xhost changes when its last client leaves.
	srv := exec.Command("Xvfb", display, "-screen", "0", "64x64x24", "-auth", auth, "-nolisten", "tcp", "-noreset")
	if err := srv.Start(); err != nil {
		t.Skip(err)
	}
	// Not Kill: the server must remove its socket and lock file.
	defer func() { _ = srv.Process.Signal(syscall.SIGTERM); _ = srv.Wait() }()

	var a Access
	err := os.ErrNotExist
	for i := 0; i < 100 && err != nil; i++ {
		time.Sleep(100 * time.Millisecond)
		a, err = Query(display, auth)
	}
	if err != nil {
		t.Fatal(err)
	}
	if a.OpenTo("ula") != "" {
		t.Errorf("a new display is open to %q", a.OpenTo("ula"))
	}
	for _, tc := range []struct{ add, remove, want string }{
		{"+si:localuser:nobody", "-si:localuser:nobody", "localuser:nobody"},
		{"+local:", "-local:", "all local users"},
		{"+", "-", "everyone"},
	} {
		for i, arg := range []string{tc.add, tc.remove} {
			cmd := exec.Command("xhost", arg)
			cmd.Env = append(os.Environ(), "DISPLAY="+display, "XAUTHORITY="+auth)
			if out, err := cmd.CombinedOutput(); err != nil {
				t.Fatalf("xhost %s: %v %s", arg, err, out)
			}
			a, err := Query(display, auth)
			if err != nil {
				t.Fatal(err)
			}
			if want := []string{tc.want, ""}[i]; a.OpenTo("ula") != want {
				t.Errorf("after xhost %s: open to %q, want %q", arg, a.OpenTo("ula"), want)
			}
		}
	}

	wrong := filepath.Join(t.TempDir(), "wrong")
	_ = exec.Command("xauth", "-q", "-f", wrong, "add", display, ".", strings.Repeat("11", 16)).Run()
	if _, err := Query(display, wrong); err == nil {
		t.Error("a wrong cookie was accepted")
	}
}
