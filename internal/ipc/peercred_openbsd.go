package ipc

import "golang.org/x/sys/unix"

// peerCred returns the UID and primary GID of the peer of a connected Unix
// socket (SO_PEERCRED).
//
// x/sys has no typed wrapper for OpenBSD's struct sockpeercred
// {uid_t uid; gid_t gid; pid_t pid}, and OpenBSD does not allow raw system
// calls. GetsockoptLinger reads exactly 8 bytes into two int32 fields through
// libc getsockopt(2); the kernel copies min(optlen, sizeof(sockpeercred))
// bytes, so the two fields are uid and gid.
func peerCred(fd uintptr) (uid, gid uint32, err error) {
	l, err := unix.GetsockoptLinger(int(fd), unix.SOL_SOCKET, unix.SO_PEERCRED)
	if err != nil {
		return 0, 0, err
	}
	return uint32(l.Onoff), uint32(l.Linger), nil
}
