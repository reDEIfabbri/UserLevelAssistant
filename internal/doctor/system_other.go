//go:build !linux

package doctor

import "errors"

// Host returns the running system.
func Host() (System, error) { return nil, errors.New("ula doctor supports only Linux so far") }
