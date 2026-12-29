package main

import (
	"encoding/json"
	"fmt"
	"os"
	"time"

	"ula/internal/doctor"
)

// cmdDoctor checks the installation. Exit status: 0 no failures (warnings
// and skipped checks are allowed), 1 at least one failure.
func cmdDoctor(sockPath string, args []string, verbose, jsonOut bool) {
	if len(args) > 0 {
		usagef("usage: ula doctor [-v|--verbose]")
	}
	sys, err := doctor.Host()
	if err != nil {
		fatalf("ula doctor: %v", err)
	}
	waiting := false
	results := doctor.RunSettled(sys, sockPath, func(d time.Duration) {
		if !waiting {
			waiting = true
			fmt.Fprintln(os.Stderr, "The services have just been started; waiting for them (up to 20 s) ...")
		}
		time.Sleep(d)
	})
	n := doctor.Count(results)
	if jsonOut {
		out, _ := json.MarshalIndent(map[string]any{
			"ok":      n[doctor.Fail] == 0,
			"passed":  n[doctor.Pass],
			"failed":  n[doctor.Fail],
			"warned":  n[doctor.Warn],
			"skipped": n[doctor.Skip],
			"checks":  results,
		}, "", "  ")
		fmt.Println(string(out))
	} else {
		fmt.Print(doctor.Format(results, verbose))
		if n[doctor.Skip] > 0 && os.Geteuid() != 0 {
			fmt.Println("Run it with sudo to include the skipped checks.")
		}
	}
	if n[doctor.Fail] > 0 {
		os.Exit(exitError)
	}
}
