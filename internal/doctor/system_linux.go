package doctor

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"net"
	"net/http"
	"os"
	"os/exec"
	"os/user"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"time"

	"golang.org/x/sys/unix"

	"ula/internal/ipc"
)

type host struct{}

// Host returns the running system.
func Host() (System, error) { return host{}, nil }

func (host) EUID() int { return os.Geteuid() }

func (host) InGroup(name string) bool {
	g, err := user.LookupGroup(name)
	if err != nil {
		return false
	}
	gids, _ := os.Getgroups()
	for _, id := range append(gids, os.Getegid()) {
		if strconv.Itoa(id) == g.Gid {
			return true
		}
	}
	return false
}

func (host) HasGroup(name string) bool {
	_, err := user.LookupGroup(name)
	return err == nil
}

func (host) Stat(path string) (File, error) {
	var st unix.Stat_t
	if err := unix.Lstat(path, &st); err != nil {
		return File{}, &fs.PathError{Op: "lstat", Path: path, Err: err}
	}
	f := File{Type: '?', Mode: st.Mode & 0o7777, Owner: strconv.Itoa(int(st.Uid)), Group: strconv.Itoa(int(st.Gid))}
	switch st.Mode & unix.S_IFMT {
	case unix.S_IFREG:
		f.Type = 'f'
	case unix.S_IFDIR:
		f.Type = 'd'
	case unix.S_IFSOCK:
		f.Type = 's'
	case unix.S_IFLNK:
		f.Type = 'l'
	}
	if u, err := user.LookupId(f.Owner); err == nil {
		f.Owner = u.Username
	}
	if g, err := user.LookupGroupId(f.Group); err == nil {
		f.Group = g.Name
	}
	return f, nil
}

func (host) ReadFile(path string) ([]byte, error) {
	f, err := os.OpenFile(path, os.O_RDONLY|unix.O_NONBLOCK, 0)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	return io.ReadAll(io.LimitReader(f, 4<<20))
}

func (host) ReadDir(path string) ([]string, error) {
	es, err := os.ReadDir(path)
	var names []string
	for _, e := range es {
		names = append(names, e.Name())
	}
	return names, err
}

var capNames = map[int]string{
	0: "cap_chown", 1: "cap_dac_override", 2: "cap_dac_read_search", 3: "cap_fowner", 6: "cap_setgid", 7: "cap_setuid",
	10: "cap_net_bind_service", 12: "cap_net_admin", 13: "cap_net_raw", 16: "cap_sys_module", 17: "cap_sys_rawio",
	19: "cap_sys_ptrace", 21: "cap_sys_admin", 23: "cap_sys_nice", 25: "cap_sys_time", 34: "cap_syslog",
}

func (host) Caps(path string) (string, error) {
	buf := make([]byte, 64)
	n, err := unix.Lgetxattr(path, "security.capability", buf)
	if errors.Is(err, unix.ENODATA) || errors.Is(err, unix.ENOTSUP) {
		return "", nil
	}
	if err != nil {
		return "", &fs.PathError{Op: "getxattr", Path: path, Err: err}
	}
	return decodeCaps(buf[:n])
}

// decodeCaps reads struct vfs_cap_data (revisions 2 and 3).
func decodeCaps(b []byte) (string, error) {
	if len(b) < 20 {
		return "", errors.New("unknown capability format")
	}
	word := func(i int) uint64 { return uint64(binary.LittleEndian.Uint32(b[4*i:])) }
	permitted, inheritable := word(1)|word(3)<<32, word(2)|word(4)<<32
	var names []string
	for i := 0; i < 64; i++ {
		if (permitted|inheritable)&(1<<i) == 0 {
			continue
		}
		name := capNames[i]
		if name == "" {
			name = "cap_" + strconv.Itoa(i)
		}
		names = append(names, name)
	}
	if len(names) == 0 {
		return "", nil
	}
	sort.Strings(names)
	flags := "="
	if word(0)&1 != 0 {
		flags += "e"
	}
	if inheritable != 0 {
		flags += "i"
	}
	if permitted != 0 {
		flags += "p"
	}
	return strings.Join(names, ",") + flags, nil
}

func (host) User(name string) (Account, error) {
	u, err := user.Lookup(name)
	if err != nil {
		return Account{}, err
	}
	a := Account{}
	if a.UID, err = strconv.Atoi(u.Uid); err != nil {
		return a, err
	}
	gids, err := u.GroupIds()
	for _, id := range gids {
		if g, err := user.LookupGroupId(id); err == nil {
			id = g.Name
		}
		a.Groups = append(a.Groups, id)
	}
	return a, err
}

func (host) Interfaces() ([]string, error) {
	ifs, err := net.Interfaces()
	var names []string
	for _, i := range ifs {
		names = append(names, i.Name)
	}
	return names, err
}

// Programs are only taken from system directories, whatever $PATH says.
var programDirs = []string{"/usr/sbin", "/usr/bin", "/sbin", "/bin"}

func (host) Run(name string, args ...string) (string, int, error) {
	bin := ""
	for _, d := range programDirs {
		p := filepath.Join(d, name)
		if fi, err := os.Stat(p); err == nil && fi.Mode().IsRegular() && fi.Mode()&0o111 != 0 {
			bin = p
			break
		}
	}
	if bin == "" {
		return "", 0, fmt.Errorf("%s: %w", name, exec.ErrNotFound)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	cmd := exec.CommandContext(ctx, bin, args...)
	cmd.Env = []string{"PATH=" + strings.Join(programDirs, ":"), "LC_ALL=C"}
	cmd.WaitDelay = time.Second
	var out bytes.Buffer
	cmd.Stdout, cmd.Stderr = &out, &out
	err := cmd.Run()
	var exit *exec.ExitError
	if err != nil && (!errors.As(err, &exit) || ctx.Err() != nil) {
		return "", 0, err
	}
	return out.String(), cmd.ProcessState.ExitCode(), nil
}

func (host) Get(sock, path string) ([]byte, error) {
	client := ipc.NewUnixClient(sock)
	client.Timeout = 5 * time.Second
	resp, err := client.Get("http://unix" + path)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("HTTP status %d", resp.StatusCode)
	}
	return io.ReadAll(io.LimitReader(resp.Body, 16<<20))
}

func (host) XOpen(network, addr string) (bool, error) {
	conn, err := net.DialTimeout(network, addr, 2*time.Second)
	if err != nil {
		return false, err
	}
	defer conn.Close()
	_ = conn.SetDeadline(time.Now().Add(3 * time.Second))
	// Connection setup: little endian, protocol 11.0, no authorization.
	if _, err := conn.Write([]byte{'l', 0, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0}); err != nil {
		return false, err
	}
	reply := make([]byte, 1)
	if _, err := io.ReadFull(conn, reply); err != nil {
		return false, err
	}
	return reply[0] == 1, nil // 0 = refused, 2 = wants more authentication
}

// ConnectAs creates the socket with the file system UID set to uid, which is
// what "meta skuid" matches. Only this thread changes, and it ends with the
// goroutine because it is never unlocked.
func (host) ConnectAs(uid int, addr string) (bool, error) {
	a, err := net.ResolveTCPAddr("tcp4", addr)
	if err != nil {
		return false, err
	}
	type result struct {
		ok  bool
		err error
	}
	done := make(chan result, 1)
	go func() {
		runtime.LockOSThread()
		ok, err := connectAs(uid, a)
		done <- result{ok, err}
	}()
	r := <-done
	return r.ok, r.err
}

func connectAs(uid int, a *net.TCPAddr) (bool, error) {
	_, _ = unix.SetfsuidRetUid(uid)
	if now, _ := unix.SetfsuidRetUid(-1); now != uid {
		return false, errors.New("cannot create a socket for another user")
	}
	fd, err := unix.Socket(unix.AF_INET, unix.SOCK_STREAM|unix.SOCK_NONBLOCK|unix.SOCK_CLOEXEC, 0)
	if err != nil {
		return false, err
	}
	defer unix.Close(fd)
	sa := &unix.SockaddrInet4{Port: a.Port}
	copy(sa.Addr[:], a.IP.To4())
	err = unix.Connect(fd, sa)
	if errors.Is(err, unix.EINPROGRESS) {
		deadline := time.Now().Add(1500 * time.Millisecond)
		for {
			left := time.Until(deadline)
			if left <= 0 {
				return false, nil // packets are dropped
			}
			n, perr := unix.Poll([]unix.PollFd{{Fd: int32(fd), Events: unix.POLLOUT}}, int(left.Milliseconds())+1)
			if errors.Is(perr, unix.EINTR) {
				continue
			}
			if perr != nil {
				return false, perr
			}
			if n > 0 {
				break
			}
		}
		code, serr := unix.GetsockoptInt(fd, unix.SOL_SOCKET, unix.SO_ERROR)
		if serr != nil {
			return false, serr
		}
		return code == 0, nil
	}
	return err == nil, nil
}

func (host) Landlock() (int, error) {
	const createRulesetVersion = 1
	abi, _, e := unix.Syscall(unix.SYS_LANDLOCK_CREATE_RULESET, 0, 0, createRulesetVersion)
	switch e {
	case 0:
		return int(abi), nil
	case unix.ENOSYS, unix.EOPNOTSUPP:
		return 0, nil
	}
	return 0, e
}
