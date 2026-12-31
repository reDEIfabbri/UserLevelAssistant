// Package x11 asks an X server who may connect to it.
package x11

import (
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"strconv"
	"strings"
	"time"
)

const cookieName = "MIT-MAGIC-COOKIE-1"

// Access is the access list of an X server, as xhost shows it.
type Access struct {
	Enabled bool     // false: everyone may connect ("xhost +")
	Entries []string // who may connect without the cookie
}

// OpenTo describes who, apart from user, may connect without the cookie. It is
// empty if nobody can.
func (a Access) OpenTo(user string) string {
	if !a.Enabled {
		return "everyone"
	}
	var others []string
	for _, e := range a.Entries {
		if user == "" || e != "localuser:"+user {
			others = append(others, e)
		}
	}
	return strings.Join(others, ", ")
}

// Query connects to display (":99" or "127.0.0.1:99") with the cookie in the
// authority file and reads the access list. A connection without the cookie
// would not tell: it is refused for this user even if another one is let in.
func Query(display, authority string) (Access, error) {
	host, num, ok := strings.Cut(display, ":")
	num, _, _ = strings.Cut(num, ".")
	n, err := strconv.Atoi(num)
	if !ok || err != nil || n < 0 || n > 59535 {
		return Access{}, fmt.Errorf("invalid display %q", display)
	}
	cookie, err := readCookie(authority, num)
	if err != nil {
		return Access{}, err
	}
	network, addr := "unix", "/tmp/.X11-unix/X"+num
	if host != "" {
		network, addr = "tcp", net.JoinHostPort(host, strconv.Itoa(6000+n))
	}
	conn, err := net.DialTimeout(network, addr, 2*time.Second)
	if err != nil {
		return Access{}, err
	}
	defer conn.Close()
	_ = conn.SetDeadline(time.Now().Add(3 * time.Second))
	return listHosts(conn, cookie)
}

func pad(n int) int { return (4 - n%4) % 4 }

func listHosts(conn io.ReadWriter, cookie []byte) (Access, error) {
	le := binary.LittleEndian
	// Connection setup: little endian, protocol 11.0.
	req := []byte{'l', 0, 11, 0, 0, 0}
	req = le.AppendUint16(req, uint16(len(cookieName)))
	req = le.AppendUint16(req, uint16(len(cookie)))
	req = append(req, 0, 0)
	req = append(append(req, cookieName...), make([]byte, pad(len(cookieName)))...)
	req = append(append(req, cookie...), make([]byte, pad(len(cookie)))...)
	if _, err := conn.Write(req); err != nil {
		return Access{}, err
	}
	head := make([]byte, 8)
	if _, err := io.ReadFull(conn, head); err != nil {
		return Access{}, err
	}
	if _, err := io.CopyN(io.Discard, conn, int64(le.Uint16(head[6:]))*4); err != nil {
		return Access{}, err
	}
	if head[0] != 1 {
		return Access{}, errors.New("the X server refused the cookie")
	}

	if _, err := conn.Write([]byte{110, 0, 1, 0}); err != nil { // ListHosts
		return Access{}, err
	}
	msg := make([]byte, 32)
	for {
		if _, err := io.ReadFull(conn, msg); err != nil {
			return Access{}, err
		}
		if msg[0] == 0 {
			return Access{}, fmt.Errorf("X error %d", msg[1])
		}
		if msg[0] == 1 {
			break
		} // anything else is an event
	}
	size := int64(le.Uint32(msg[4:])) * 4
	if size > 1<<20 {
		return Access{}, errors.New("the access list is too long")
	}
	body := make([]byte, size)
	if _, err := io.ReadFull(conn, body); err != nil {
		return Access{}, err
	}
	a := Access{Enabled: msg[1] == 1}
	for i := int(le.Uint16(msg[8:])); i > 0; i-- {
		if len(body) < 4 {
			return Access{}, errors.New("short access list")
		}
		n := int(le.Uint16(body[2:]))
		if len(body) < 4+n+pad(n) {
			return Access{}, errors.New("short access list")
		}
		a.Entries = append(a.Entries, entry(body[0], body[4:4+n]))
		body = body[4+n+pad(n):]
	}
	return a, nil
}

func entry(family byte, addr []byte) string {
	switch {
	case family == 5: // server interpreted: type, NUL, value
		return string(bytes.Replace(addr, []byte{0}, []byte{':'}, 1))
	case (family == 0 && len(addr) == 4) || (family == 6 && len(addr) == 16):
		return net.IP(addr).String()
	case family == 252 || family == 0 && len(addr) == 0:
		return "all local users"
	}
	return fmt.Sprintf("family %d %q", family, addr)
}

// readCookie returns the cookie for display number num.
func readCookie(file, num string) ([]byte, error) {
	data, err := os.ReadFile(file)
	if err != nil {
		return nil, err
	}
	field := func() ([]byte, bool) {
		if len(data) < 2 {
			return nil, false
		}
		n := int(binary.BigEndian.Uint16(data))
		if len(data) < 2+n {
			return nil, false
		}
		f := data[2 : 2+n]
		data = data[2+n:]
		return f, true
	}
	for len(data) > 2 {
		data = data[2:] // family
		var f [4][]byte // address, number, name, data
		for i := range f {
			var ok bool
			if f[i], ok = field(); !ok {
				return nil, fmt.Errorf("%s is damaged", file)
			}
		}
		if string(f[2]) == cookieName && (len(f[1]) == 0 || string(f[1]) == num) {
			return f[3], nil
		}
	}
	return nil, fmt.Errorf("%s has no cookie for display :%s", file, num)
}
