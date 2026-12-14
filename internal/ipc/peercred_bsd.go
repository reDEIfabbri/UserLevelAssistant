//go:build freebsd || darwin

package ipc

import "golang.org/x/sys/unix"

// peerCred returns the UID and primary GID of the peer of a connected Unix
// socket (LOCAL_PEERCRED; the credentials are captured at connect time).
func peerCred(fd uintptr) (uid, gid uint32, err error) {
	x, err := unix.GetsockoptXucred(int(fd), unix.SOL_LOCAL, unix.LOCAL_PEERCRED)
	if err != nil {
		return 0, 0, err
	}
	if x.Ngroups > 0 {
		gid = x.Groups[0]
	}
	return x.Uid, gid, nil
}
