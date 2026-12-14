package ipc

import "syscall"

// peerCred returns the UID and primary GID of the process on the other end
// of a connected Unix socket, as recorded by the kernel (SO_PEERCRED).
func peerCred(fd uintptr) (uid, gid uint32, err error) {
	c, err := syscall.GetsockoptUcred(int(fd), syscall.SOL_SOCKET, syscall.SO_PEERCRED)
	if err != nil {
		return 0, 0, err
	}
	return c.Uid, c.Gid, nil
}
