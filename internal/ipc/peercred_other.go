//go:build !linux && !freebsd && !darwin && !openbsd

package ipc

import "errors"

// peerCred is not available here; every peer is refused (fail closed).
func peerCred(uintptr) (uid, gid uint32, err error) {
	return 0, 0, errors.New("unix socket peer credentials are not supported on this platform")
}
