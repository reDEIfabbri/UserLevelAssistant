// Command ula-tierc-broker runs Tier C (root) helpers on behalf of ulad.
//
// It replaces the old /etc/sudoers.d/90-ula entry, which let UID ula (the AI
// worker) invoke Tier C helpers directly and therefore bypass ulad's approval
// gate. The broker runs as root inside ula-worker.slice (so the Layer 4 egress
// rules still apply to helpers and package scriptlets) and accepts requests
// only from UID ulad (and root) via SO_PEERCRED. UID ula has no path to it.
//
// Protocol (HTTP over the Unix socket):
//
//	POST /v1/exec {"tool": "ula-etc-patch", "args": [...], "env": [...], "timeout_sec": 60}
//	-> 200 {"output": "...", "exit_code": 0}
package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"strings"
	"syscall"
	"time"

	"ula/internal/ipc"
	"ula/internal/paths"
	"ula/internal/tierc"
)

func main() {
	sockPath := flag.String("sock", paths.TierCSock(paths.RunDir), "Unix socket to listen on")
	libexecDir := flag.String("libexec-dir", paths.LibexecDir, "Directory containing Tier C helpers")
	allowedUser := flag.String("allowed-user", "ulad", "Only this user (plus root) may submit jobs")
	fetchProxy := flag.String("fetch-proxy", "", "ulad fetch proxy (http://127.0.0.1:<port>) exported to Tier C helpers; empty = offline")
	flag.Parse()

	handler := &broker{libexecDir: *libexecDir, proxyEnv: tierc.ProxyEnv(*fetchProxy)}
	if *fetchProxy != "" && handler.proxyEnv == nil {
		log.Fatalf("ula-tierc-broker: --fetch-proxy must be http://<loopback-ip>:<port>, got %q", *fetchProxy)
	}
	mux := http.NewServeMux()
	mux.HandleFunc("/v1/exec", handler.handleExec)

	srv, err := ipc.StartUnixHTTPWithAuth(*sockPath, 0o660, ipc.PeerAuthPolicy{
		AllowedUsers: []string{*allowedUser},
	}, mux)
	if err != nil {
		log.Fatalf("ula-tierc-broker: listen %s: %v", *sockPath, err)
	}
	log.Printf("ula-tierc-broker listening on %s (allowed peer: %s, root)", *sockPath, *allowedUser)

	sigCh := make(chan os.Signal, 1)
	signal.Notify(sigCh, syscall.SIGINT, syscall.SIGTERM)
	<-sigCh
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	_ = srv.Close(ctx)
}

type broker struct {
	libexecDir string
	proxyEnv   []string
}

func (b *broker) handleExec(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return
	}
	var req tierc.Request
	if err := json.NewDecoder(io.LimitReader(r.Body, 1<<20)).Decode(&req); err != nil {
		http.Error(w, "invalid json", http.StatusBadRequest)
		return
	}
	res := b.run(r.Context(), req)
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(res)
}

func (b *broker) run(ctx context.Context, req tierc.Request) tierc.Result {
	tool := strings.TrimSpace(req.Tool)
	if tool != filepath.Base(tool) || !tierc.IsTierC(tool) {
		return tierc.Result{Output: fmt.Sprintf("POLICY_DENY: %q is not a Tier C helper", req.Tool), ExitCode: 3}
	}
	timeout := 60 * time.Second
	if req.TimeoutSec > 0 && req.TimeoutSec <= 900 {
		timeout = time.Duration(req.TimeoutSec) * time.Second
	}
	callCtx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()

	binPath := filepath.Join(b.libexecDir, tool)
	cmd := exec.CommandContext(callCtx, binPath, req.Args...)
	cmd.Env = append(tierc.SanitizeEnv(req.Env), b.proxyEnv...)
	cmd.Dir = "/"
	out, err := cmd.CombinedOutput()
	rc := 0
	if err != nil {
		var exitErr *exec.ExitError
		if errors.As(err, &exitErr) {
			rc = exitErr.ExitCode()
		} else {
			rc = 1
			if len(out) == 0 {
				out = []byte(fmt.Sprintf("exec %s failed: %v", binPath, err))
			}
		}
	}
	return tierc.Result{Output: string(out), ExitCode: rc}
}
