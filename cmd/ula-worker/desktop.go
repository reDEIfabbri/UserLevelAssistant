package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"os"
	"os/user"
	"path/filepath"
	"strings"
	"time"

	"ula/internal/x11"
)

// desktopGuard stops the virtual desktop if someone other than this user could
// connect to it without the cookie. A start-up file or a program on the
// desktop can open it at any time ("xhost +"), so one check is not enough.
//
// It protects against mistakes. A program that runs as this user on purpose
// against ULA could stop the worker itself.
type desktopGuard struct {
	openTo func() (string, error) // who else may connect
	stop   func()                 // stops the desktop
	every  time.Duration
	tries  int // for the first answer
}

func newDesktopGuard(runDir string, stop func()) desktopGuard {
	name := ""
	if u, err := user.Current(); err == nil {
		name = u.Username
	}
	return desktopGuard{
		openTo: func() (string, error) {
			display, err := os.ReadFile(filepath.Join(runDir, "display"))
			if err != nil {
				return "", err
			}
			a, err := x11.Query(strings.TrimSpace(string(display)), filepath.Join(runDir, "xauth"))
			return a.OpenTo(name), err
		},
		stop:  stop,
		every: 5 * time.Second,
		tries: 5,
	}
}

// first checks the new desktop and reports whether it may stay. A desktop
// whose access list cannot be read is stopped too.
func (g desktopGuard) first() bool {
	who, err := g.openTo()
	for i := 1; err != nil && i < g.tries; i++ {
		time.Sleep(g.every / 10)
		who, err = g.openTo()
	}
	if err != nil {
		g.shut(fmt.Sprintf("its access list cannot be read: %v", err))
		return false
	}
	return g.check(who)
}

// watch repeats the check until ctx ends or the desktop is stopped.
func (g desktopGuard) watch(ctx context.Context) {
	failing := false
	for {
		select {
		case <-ctx.Done():
			return
		case <-time.After(g.every):
		}
		who, err := g.openTo()
		if err != nil {
			// No display file or no server: there is nothing to protect. A
			// server that is only slow must not lose its desktop.
			if !failing && !errors.Is(err, os.ErrNotExist) {
				log.Printf("virtual desktop: cannot read the access list: %v", err)
			}
			failing = true
			continue
		}
		failing = false
		if !g.check(who) {
			return
		}
	}
}

func (g desktopGuard) check(who string) bool {
	if who == "" {
		return true
	}
	g.shut("open without the cookie to " + who)
	return false
}

func (g desktopGuard) shut(why string) {
	log.Printf("SECURITY: stopping the virtual desktop: %s. Remove any \"xhost\" line from the start-up files in the home directory of this user, then restart ula-worker", why)
	g.stop()
}
