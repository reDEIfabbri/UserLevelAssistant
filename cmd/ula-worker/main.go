package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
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
)

type execJob struct {
	ID         string   `json:"id"`
	Tool       string   `json:"tool"`
	Args       []string `json:"args"`
	Env        []string `json:"env,omitempty"`
	TimeoutSec int      `json:"timeout_sec"`
}

type execResult struct {
	ID       string `json:"id"`
	Output   string `json:"output"`
	ExitCode int    `json:"exit_code"`
}

var allowedHelpers = map[string]bool{
	"ula-see":            true,
	"ula-gui":            true,
	"ula-launch":         true,
	"ula-doc":            true,
	"ula-slice":          true,
	"ula-pkg-verify":     true,
	"ula-sec-audit":      true,
	"ula-hw-probe":       true,
	"ula-fs":             true,
	"ula-dmesg":          true,
	"ula-pci-diag":       true,
	"ula-net-diag":       true,
	"ula-net-ctl":        true,
	"ula-sock-diag":      true,
	"ula-smart-diag":     true,
	"ula-fs-diag":        true,
	"ula-proc-diag":      true,
	"ula-dmi-acpi":       true,
	"ula-crash-irq-diag": true,
	"ula-power-thermal":  true,
	"ula-usb-ctl":        true,
	"ula-input-diag":     true,
	"ula-gpu-diag":       true,
	"ula-rt-test":        true,
	"ula-fw-diag":        true,
	"ula-journal":        true,
	"ula-svc":            true,
	"ula-uinput":         true,
	"ula-etc-snapshot":   true,
	"ula-etc-patch":      true,
	"ula-pkg-install":    true,
}

func envOr(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}

func envBool(k string) bool {
	v := strings.TrimSpace(os.Getenv(k))
	return v == "1" || strings.EqualFold(v, "true") || strings.EqualFold(v, "yes")
}

func main() {
	sockPath := flag.String("sock", envOr("ULA_WORKER_SOCK", paths.WorkerSock(paths.RunDir)), "Path to ulad worker.sock")
	libexecDir := flag.String("libexec-dir", envOr("ULA_LIBEXEC_DIR", paths.LibexecDir), "Compiled ULA helper directory")
	x11RunDir := flag.String("x11-run-dir", envOr("ULA_RUN_DIR", paths.X11RunDir(paths.RunDir)), "Directory holding X11 tmux.sock and display files")
	x11Session := flag.String("x11-session", envOr("ULA_X11_SESSION", ""), "Optional path to ula-x11-session script managed by this worker")
	flag.Parse()

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	if strings.TrimSpace(*x11Session) != "" {
		startCmd := exec.Command(*x11Session, "start", "--run-dir", *x11RunDir)
		startOut, startErr := startCmd.CombinedOutput()
		if trimmed := strings.TrimSpace(string(startOut)); trimmed != "" {
			log.Printf("x11-session start: %s", trimmed)
		}
		if startErr != nil {
			log.Fatalf("x11-session start failed: %v", startErr)
		}
		defer func() {
			stopCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
			defer cancel()
			stopCmd := exec.CommandContext(stopCtx, *x11Session, "stop", "--run-dir", *x11RunDir)
			if stopOut, stopErr := stopCmd.CombinedOutput(); stopErr != nil {
				log.Printf("x11-session stop warning: %v (%s)", stopErr, strings.TrimSpace(string(stopOut)))
			}
		}()
	}

	client := ipc.NewUnixClient(*sockPath)
	client.Timeout = 35 * time.Second

	log.Printf("ula-worker started: uid=%d euid=%d sock=%s libexec=%s x11_run_dir=%s",
		os.Getuid(), os.Geteuid(), *sockPath, *libexecDir, *x11RunDir)

	for {
		if ctx.Err() != nil {
			log.Printf("ula-worker exiting cleanly")
			return
		}

		job, hasJob, err := pollNextJob(ctx, client)
		if err != nil {
			if ctx.Err() != nil {
				return
			}
			select {
			case <-ctx.Done():
				return
			case <-time.After(250 * time.Millisecond):
			}
			continue
		}
		if !hasJob {
			continue
		}

		out, rc := runJobHelper(ctx, *libexecDir, job)
		narrateTmux(*x11RunDir, job.Tool, job.Args, rc)
		postJobResult(ctx, client, execResult{
			ID:       job.ID,
			Output:   out,
			ExitCode: rc,
		})
	}
}

func pollNextJob(ctx context.Context, client *http.Client) (execJob, bool, error) {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, "http://unix/v1/jobs/next", nil)
	if err != nil {
		return execJob{}, false, err
	}
	resp, err := client.Do(req)
	if err != nil {
		return execJob{}, false, err
	}
	defer resp.Body.Close()

	if resp.StatusCode == http.StatusNoContent {
		return execJob{}, false, nil
	}
	if resp.StatusCode != http.StatusOK {
		return execJob{}, false, fmt.Errorf("unexpected status %d", resp.StatusCode)
	}
	var job execJob
	if err := json.NewDecoder(resp.Body).Decode(&job); err != nil {
		return execJob{}, false, err
	}
	return job, true, nil
}

func postJobResult(ctx context.Context, client *http.Client, res execResult) {
	body, err := json.Marshal(res)
	if err != nil {
		return
	}
	postCtx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	req, err := http.NewRequestWithContext(postCtx, http.MethodPost, "http://unix/v1/jobs/result", bytes.NewReader(body))
	if err != nil {
		return
	}
	req.Header.Set("Content-Type", "application/json")
	resp, err := client.Do(req)
	if err != nil {
		return
	}
	resp.Body.Close()
}

func sanitizeWorkerEnv(in []string) []string {
	out := make([]string, 0, len(in))
	hasPath := false
	for _, entry := range in {
		if strings.HasPrefix(entry, "ULA_VAULT_PATH=") ||
			strings.HasPrefix(entry, "LD_PRELOAD=") ||
			strings.HasPrefix(entry, "LD_LIBRARY_PATH=") {
			continue
		}
		if strings.HasPrefix(entry, "PATH=") {
			hasPath = true
		}
		out = append(out, entry)
	}
	if !hasPath {
		out = append(out, "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin")
	}
	return out
}

func runJobHelper(ctx context.Context, libexecDir string, job execJob) (string, int) {
	base := filepath.Base(strings.TrimSpace(job.Tool))
	if base != job.Tool || !allowedHelpers[base] {
		return fmt.Sprintf("POLICY_DENY: disallowed helper %q", job.Tool), 3
	}

	timeout := 20 * time.Second
	if job.TimeoutSec > 0 && job.TimeoutSec <= 600 {
		timeout = time.Duration(job.TimeoutSec) * time.Second
	}
	callCtx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()

	binPath := filepath.Join(libexecDir, base)
	var cmd *exec.Cmd
	// Tier C helpers are never elevated here: in production they run through
	// ula-tierc-broker (root, ulad-only). The worker only runs them
	// unprivileged, which is what the test/dev fake /etc roots need.
	cmd = exec.CommandContext(callCtx, binPath, job.Args...)
	cmd.Env = sanitizeWorkerEnv(job.Env)

	outBytes, err := cmd.CombinedOutput()
	rc := 0
	if err != nil {
		var exitErr *exec.ExitError
		if errors.As(err, &exitErr) {
			rc = exitErr.ExitCode()
		} else {
			rc = 1
			if len(outBytes) == 0 {
				return fmt.Sprintf("exec %s failed: %v", binPath, err), rc
			}
		}
	}
	return string(outBytes), rc
}

func narrateTmux(x11Dir, tool string, args []string, rc int) {
	tmuxSock := filepath.Join(x11Dir, "tmux.sock")
	if _, err := os.Stat(tmuxSock); err != nil {
		return
	}
	raw := fmt.Sprintf("[worker] %s %s => rc=%d", filepath.Base(tool), strings.Join(args, " "), rc)
	var b strings.Builder
	for i := 0; i < len(raw) && i < 160; i++ {
		c := raw[i]
		isSafe := (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
			c == ' ' || c == '.' || c == ',' || c == ':' || c == '_' || c == '=' || c == '#' ||
			c == '/' || c == '-' || c == '[' || c == ']' || c == '(' || c == ')' || c == '+'
		if isSafe {
			b.WriteByte(c)
		} else {
			b.WriteByte(' ')
		}
	}
	safeText := strings.TrimSpace(b.String())
	if safeText == "" {
		return
	}
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	_ = exec.CommandContext(ctx, "tmux", "-S", tmuxSock, "send-keys", "-t", "ula", "echo '"+safeText+"'", "C-m").Run()
	if paneOut, err := exec.CommandContext(ctx, "tmux", "-S", tmuxSock, "capture-pane", "-p", "-t", "ula").Output(); err == nil {
		_ = os.WriteFile(filepath.Join(x11Dir, "tmux-pane.txt"), paneOut, 0o644)
	}
}
