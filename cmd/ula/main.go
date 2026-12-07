package main

import (
	"bytes"
	"context"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"

	"ula/internal/auth"
	"ula/internal/dlp"
	"ula/internal/ipc"
	"ula/internal/webui"
)

func main() {
	defaultSock := os.Getenv("ULA_OPERATOR_SOCK")
	if defaultSock == "" {
		runDir := os.Getenv("ULA_RUN_DIR")
		if runDir == "" {
			runDir = "/run/ula"
		}
		defaultSock = filepath.Join(runDir, "operator.sock")
	}

	var sockPath string
	var jsonOut bool
	fs := flag.NewFlagSet("ula", flag.ExitOnError)
	fs.StringVar(&sockPath, "sock", defaultSock, "Operator Unix domain socket path")
	fs.BoolVar(&jsonOut, "json", false, "Emit raw JSON output")
	fs.Usage = printUsage
	_ = fs.Parse(os.Args[1:])

	args := fs.Args()
	if len(args) == 0 {
		printUsage()
		os.Exit(2)
	}

	client := ipc.NewUnixClient(sockPath)
	cmd := args[0]
	rest := args[1:]

	switch cmd {
	case "ask":
		cmdAsk(client, rest, jsonOut)
	case "status":
		cmdStatus(client, jsonOut)
	case "logs":
		cmdLogs(client, rest, jsonOut)
	case "approve":
		cmdApprove(client, rest, jsonOut)
	case "rollback":
		cmdRollback(client, rest, jsonOut)
	case "export":
		cmdExport(client, rest, jsonOut)
	case "pref":
		cmdPref(client, rest, jsonOut)
	case "secret":
		cmdSecret(client, sockPath, rest, jsonOut)
	case "auth":
		cmdAuth(client, sockPath, rest, jsonOut)
	case "token":
		cmdToken(client, jsonOut)
	default:
		printUsage()
		os.Exit(2)
	}
}

func printUsage() {
	fmt.Fprintf(os.Stderr, `Usage: ula [--sock <operator.sock>] [--json] <command> [args]
Commands:
  ask [--wait] "<goal>"              Submit task to ulad
  status                             Show daemon status and tasks
  logs <task-id>                     Show scrubbed session log
  approve [--deny] <task-id>         Approve or deny pending Tier C action
  rollback <task-id>                 Roll back patched /etc files via pre-task snapshot
  export <task-id> [--out file.tgz]  Export sanitized support bundle (.tar.gz)
  pref (list | set <k> <v>)          Inspect or update daemon preferences
  token                              Print Web UI operator token from ulad
  secret (set <name> [val|--stdin]|list|rm) [--vault-file <p>] [--pid <n>]
                                     Manage DLP secret vault (never displays values)
  auth login <provider> [...]        RFC 8628 headless OAuth device-code login
`)
}

func cmdAsk(client *http.Client, args []string, jsonOut bool) {
	askFS := flag.NewFlagSet("ask", flag.ExitOnError)
	wait := askFS.Bool("wait", false, "Wait until task finishes or awaits approval")
	_ = askFS.Parse(args)
	rem := askFS.Args()
	if len(rem) == 0 {
		fatalf("usage: ula ask [--wait] \"<goal>\"")
	}
	goal := strings.Join(rem, " ")
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/ask", map[string]any{
		"goal": goal,
		"wait": *wait,
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var snap webui.TaskSnapshot
	_ = json.Unmarshal(respBytes, &snap)
	fmt.Printf("TASK_ID=%s STATE=%s STEP=%d SUMMARY=%s\n", snap.ID, snap.State, snap.Step, snap.Summary)
}

func cmdStatus(client *http.Client, jsonOut bool) {
	respBytes := doJSON(client, http.MethodGet, "http://unix/v1/status", nil)
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var st struct {
		PID     int                    `json:"pid"`
		Backend string                 `json:"backend"`
		WebAddr string                 `json:"web_addr"`
		Tasks   []webui.TaskSnapshot   `json:"tasks"`
		Facts   map[string]string      `json:"facts"`
	}
	_ = json.Unmarshal(respBytes, &st)
	fmt.Printf("ULAD pid=%d backend=%s web=http://%s tasks=%d\n", st.PID, st.Backend, st.WebAddr, len(st.Tasks))
	for _, t := range st.Tasks {
		fmt.Printf("- %s state=%s step=%d last=%s summary=%s\n", t.ID, t.State, t.Step, t.LastTool, t.Summary)
	}
}

func cmdLogs(client *http.Client, args []string, jsonOut bool) {
	if len(args) < 1 {
		fatalf("usage: ula logs <task-id>")
	}
	respBytes := doJSON(client, http.MethodGet, "http://unix/v1/logs?task_id="+args[0], nil)
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var out struct {
		TaskID string `json:"task_id"`
		Log    string `json:"log"`
	}
	_ = json.Unmarshal(respBytes, &out)
	fmt.Print(out.Log)
}

func cmdApprove(client *http.Client, args []string, jsonOut bool) {
	appFS := flag.NewFlagSet("approve", flag.ExitOnError)
	deny := appFS.Bool("deny", false, "Deny pending action instead of approving")
	_ = appFS.Parse(args)
	rem := appFS.Args()
	if len(rem) < 1 {
		fatalf("usage: ula approve [--deny] <task-id>")
	}
	allow := !*deny
	if len(rem) >= 2 && strings.EqualFold(rem[1], "deny") {
		allow = false
	}
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/approve", map[string]any{
		"task_id": rem[0],
		"allow":   allow,
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var snap webui.TaskSnapshot
	_ = json.Unmarshal(respBytes, &snap)
	fmt.Printf("TASK_ID=%s STATE=%s SUMMARY=%s\n", snap.ID, snap.State, snap.Summary)
}

func cmdExport(client *http.Client, args []string, jsonOut bool) {
	if len(args) < 1 {
		fatalf("usage: ula export <task-id> [--out <path.tar.gz>]")
	}
	var taskID string
	var outPath string
	for i := 0; i < len(args); i++ {
		if args[i] == "--out" && i+1 < len(args) {
			outPath = args[i+1]
			i++
		} else if strings.HasPrefix(args[i], "--out=") {
			outPath = strings.TrimPrefix(args[i], "--out=")
		} else if !strings.HasPrefix(args[i], "-") && taskID == "" {
			taskID = args[i]
		}
	}
	if taskID == "" {
		fatalf("usage: ula export <task-id> [--out <path.tar.gz>]")
	}
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/export", map[string]any{
		"task_id":  taskID,
		"out_path": outPath,
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var out map[string]any
	_ = json.Unmarshal(respBytes, &out)
	fmt.Printf("EXPORTED task=%v path=%v\n", out["task_id"], out["out_path"])
}

func cmdPref(client *http.Client, args []string, jsonOut bool) {
	if len(args) == 0 || args[0] == "list" {
		respBytes := doJSON(client, http.MethodGet, "http://unix/v1/pref", nil)
		fmt.Println(string(respBytes))
		return
	}
	if args[0] == "set" && len(args) >= 3 {
		respBytes := doJSON(client, http.MethodPost, "http://unix/v1/pref", map[string]string{
			"key":   args[1],
			"value": args[2],
		})
		if jsonOut {
			fmt.Println(string(respBytes))
			return
		}
		fmt.Printf("PREF_SET %s=%s\n", args[1], args[2])
		return
	}
	fatalf("usage: ula pref (list | set <key> <value>)")
}

func cmdRollback(client *http.Client, args []string, jsonOut bool) {
	if len(args) < 1 {
		fatalf("usage: ula rollback <task-id>")
	}
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/rollback", map[string]string{
		"task_id": args[0],
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var snap webui.TaskSnapshot
	_ = json.Unmarshal(respBytes, &snap)
	fmt.Printf("ROLLBACK_OK id=%s state=%s summary=%s\n", snap.ID, snap.State, snap.Summary)
}

func cmdToken(client *http.Client, jsonOut bool) {
	respBytes := doJSON(client, http.MethodGet, "http://unix/v1/auth/token", nil)
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var out struct {
		Token string `json:"token"`
	}
	_ = json.Unmarshal(respBytes, &out)
	fmt.Println(out.Token)
}

func parseVaultFlags(args []string) (vaultFile string, pid int, stdinMode bool, pos []string) {
	for i := 0; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--stdin":
			stdinMode = true
		case a == "--vault-file" && i+1 < len(args):
			vaultFile = args[i+1]
			i++
		case strings.HasPrefix(a, "--vault-file="):
			vaultFile = strings.TrimPrefix(a, "--vault-file=")
		case a == "--pid" && i+1 < len(args):
			pid, _ = strconv.Atoi(args[i+1])
			i++
		case strings.HasPrefix(a, "--pid="):
			pid, _ = strconv.Atoi(strings.TrimPrefix(a, "--pid="))
		default:
			pos = append(pos, a)
		}
	}
	return vaultFile, pid, stdinMode, pos
}

func signalDaemonSIGHUP(sockPath string, explicitPID int) bool {
	pid := explicitPID
	if pid <= 0 && sockPath != "" {
		metaPath := filepath.Join(filepath.Dir(sockPath), "ulad.json")
		if raw, err := os.ReadFile(metaPath); err == nil {
			var meta struct {
				PID int `json:"pid"`
			}
			if json.Unmarshal(raw, &meta) == nil && meta.PID > 0 {
				pid = meta.PID
			}
		}
	}
	if pid <= 0 {
		return false
	}
	proc, err := os.FindProcess(pid)
	if err != nil {
		return false
	}
	return proc.Signal(syscall.SIGHUP) == nil
}

func writeVaultEntry(vaultPath, name, value string) error {
	sc := dlp.NewScrubber()
	if err := sc.LoadVault(vaultPath); err != nil {
		return err
	}
	if err := sc.SetSecret(name, value); err != nil {
		return err
	}
	return sc.SaveVault(vaultPath)
}

func cmdSecret(client *http.Client, sockPath string, args []string, jsonOut bool) {
	if len(args) == 0 {
		fatalf("usage: ula secret (set <name> [val|--stdin] | list | rm <name>) [--vault-file <path>] [--pid <n>]")
	}
	sub := args[0]
	vaultFile, pid, stdinMode, pos := parseVaultFlags(args[1:])

	switch sub {
	case "list":
		if vaultFile != "" {
			sc := dlp.NewScrubber()
			if err := sc.LoadVault(vaultFile); err != nil {
				fatalf("load vault %s: %v", vaultFile, err)
			}
			names := sc.ListNames()
			if jsonOut {
				b, _ := json.Marshal(map[string]any{"names": names})
				fmt.Println(string(b))
				return
			}
			for _, n := range names {
				fmt.Println(n)
			}
			return
		}
		respBytes := doJSON(client, http.MethodGet, "http://unix/v1/secret/list", nil)
		if jsonOut {
			fmt.Println(string(respBytes))
			return
		}
		var out struct {
			Names []string `json:"names"`
		}
		_ = json.Unmarshal(respBytes, &out)
		for _, n := range out.Names {
			fmt.Println(n)
		}
	case "set":
		if len(pos) < 1 {
			fatalf("usage: ula secret set <name> [value|--stdin] [--vault-file <path>] [--pid <n>]")
		}
		name := pos[0]
		val := ""
		if len(pos) >= 2 && !stdinMode {
			val = pos[1]
		} else {
			raw, err := io.ReadAll(io.LimitReader(os.Stdin, 64*1024))
			if err != nil {
				fatalf("read secret from stdin: %v", err)
			}
			val = strings.TrimRight(string(raw), "\r\n")
		}
		if val == "" {
			fatalf("secret value cannot be empty")
		}
		if vaultFile != "" {
			if err := writeVaultEntry(vaultFile, name, val); err != nil {
				fatalf("write vault %s: %v", vaultFile, err)
			}
			synced := tryDoJSON(client, http.MethodPost, "http://unix/v1/secret/set", map[string]string{
				"name":  name,
				"value": val,
			})
			signaled := signalDaemonSIGHUP(sockPath, pid) || synced
			if jsonOut {
				b, _ := json.Marshal(map[string]any{"ok": true, "name": name, "vault_file": vaultFile, "sighup": signaled})
				fmt.Println(string(b))
				return
			}
			fmt.Printf("SECRET_SET name=%s vault=%s sighup=%v\n", name, vaultFile, signaled)
			return
		}
		// ulad owns the only vault (/var/lib/ula/secrets.vault); no local copy.
		respBytes := doJSON(client, http.MethodPost, "http://unix/v1/secret/set", map[string]string{
			"name":  name,
			"value": val,
		})
		if jsonOut {
			fmt.Println(string(respBytes))
			return
		}
		fmt.Printf("SECRET_SET name=%s\n", name)
	case "rm":
		if len(pos) < 1 {
			fatalf("usage: ula secret rm <name> [--vault-file <path>] [--pid <n>]")
		}
		name := pos[0]
		if vaultFile != "" {
			sc := dlp.NewScrubber()
			if err := sc.LoadVault(vaultFile); err != nil {
				fatalf("load vault %s: %v", vaultFile, err)
			}
			removed := sc.RemoveSecret(name)
			if removed {
				if err := sc.SaveVault(vaultFile); err != nil {
					fatalf("save vault %s: %v", vaultFile, err)
				}
			}
			synced := tryDoJSON(client, http.MethodPost, "http://unix/v1/secret/rm", map[string]string{
				"name": name,
			})
			if removed || synced {
				_ = signalDaemonSIGHUP(sockPath, pid)
			}
			if jsonOut {
				b, _ := json.Marshal(map[string]any{"removed": removed || synced, "name": name})
				fmt.Println(string(b))
				return
			}
			fmt.Printf("SECRET_REMOVED name=%s removed=%v\n", name, removed || synced)
			return
		}
		respBytes := doJSON(client, http.MethodPost, "http://unix/v1/secret/rm", map[string]string{
			"name": name,
		})
		if jsonOut {
			fmt.Println(string(respBytes))
			return
		}
		fmt.Printf("SECRET_REMOVED name=%s\n", name)
	default:
		fatalf("usage: ula secret (set <name> [val|--stdin] | list | rm <name>) [--vault-file <path>] [--pid <n>]")
	}
}

func cmdAuth(client *http.Client, sockPath string, args []string, jsonOut bool) {
	if len(args) < 2 || args[0] != "login" {
		fatalf("usage: ula auth login <provider> [--device-url <url>] [--token-url <url>] [--client-id <id>] [--scope <s>] [--vault-file <path>] [--pid <n>]")
	}
	var provider, deviceURL, tokenURL, clientID, scope, vaultFile string
	var pid int
	rem := args[1:]
	for i := 0; i < len(rem); i++ {
		a := rem[i]
		switch {
		case a == "--device-url" && i+1 < len(rem):
			deviceURL = rem[i+1]; i++
		case a == "--token-url" && i+1 < len(rem):
			tokenURL = rem[i+1]; i++
		case a == "--client-id" && i+1 < len(rem):
			clientID = rem[i+1]; i++
		case a == "--scope" && i+1 < len(rem):
			scope = rem[i+1]; i++
		case a == "--vault-file" && i+1 < len(rem):
			vaultFile = rem[i+1]; i++
		case a == "--pid" && i+1 < len(rem):
			pid, _ = strconv.Atoi(rem[i+1]); i++
		case !strings.HasPrefix(a, "-") && provider == "":
			provider = a
		}
	}
	if provider == "" {
		fatalf("provider is required (e.g. openai, gemini, github, openrouter)")
	}
	cfg := auth.ProviderOAuthPreset(provider)
	if deviceURL != "" {
		cfg.DeviceAuthURL = deviceURL
	}
	if tokenURL != "" {
		cfg.TokenURL = tokenURL
	}
	if clientID != "" {
		cfg.ClientID = clientID
	} else if envCID := strings.TrimSpace(os.Getenv("ULA_OAUTH_CLIENT_ID")); envCID != "" {
		cfg.ClientID = envCID
	} else if cfg.ClientID == "" {
		cfg.ClientID = "ula-cli-device"
	}
	if scope != "" {
		cfg.Scope = scope
	}

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
	defer cancel()
	dc, err := auth.RequestDeviceCode(ctx, cfg)
	if err != nil {
		fatalf("oauth device code error: %v", err)
	}
	fmt.Fprintf(os.Stderr, "OAUTH_USER_CODE=%s VERIFICATION_URI=%s\n", dc.UserCode, dc.VerificationURI)

	tok, err := auth.PollDeviceToken(ctx, cfg, dc.DeviceCode, dc.Interval, dc.ExpiresIn)
	if err != nil {
		fatalf("oauth device poll error: %v", err)
	}

	accessKey, refreshKey := auth.VaultTokenKeys(provider)
	stored := []string{accessKey}
	storeSecret := func(k, v string) {
		if vaultFile != "" {
			if err := writeVaultEntry(vaultFile, k, v); err != nil {
				fatalf("save oauth token to vault: %v", err)
			}
			_ = tryDoJSON(client, http.MethodPost, "http://unix/v1/secret/set", map[string]string{"name": k, "value": v})
			return
		}
		_ = doJSON(client, http.MethodPost, "http://unix/v1/secret/set", map[string]string{"name": k, "value": v})
	}
	storeSecret(accessKey, tok.AccessToken)
	if tok.RefreshToken != "" {
		storeSecret(refreshKey, tok.RefreshToken)
		stored = append(stored, refreshKey)
	}
	tok.AccessToken = ""
	tok.RefreshToken = ""
	if vaultFile != "" {
		_ = signalDaemonSIGHUP(sockPath, pid)
	}
	if jsonOut {
		b, _ := json.Marshal(map[string]any{"ok": true, "provider": provider, "vaulted_keys": stored})
		fmt.Println(string(b))
		return
	}
	fmt.Printf("OAUTH_OK provider=%s vaulted_keys=%s\n", provider, strings.Join(stored, ","))
}

func tryDoJSON(client *http.Client, method, url string, body any) bool {
	if client == nil {
		return false
	}
	var rdr io.Reader
	if body != nil {
		b, err := json.Marshal(body)
		if err != nil {
			return false
		}
		rdr = bytes.NewReader(b)
	}
	req, err := http.NewRequest(method, url, rdr)
	if err != nil {
		return false
	}
	if body != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	resp, err := client.Do(req)
	if err != nil {
		return false
	}
	defer resp.Body.Close()
	_, _ = io.Copy(io.Discard, io.LimitReader(resp.Body, 64*1024))
	return resp.StatusCode >= 200 && resp.StatusCode < 300
}

func doJSON(client *http.Client, method, url string, body any) []byte {
	var rdr io.Reader
	if body != nil {
		b, err := json.Marshal(body)
		if err != nil {
			fatalf("encode json: %v", err)
		}
		rdr = bytes.NewReader(b)
	}
	req, err := http.NewRequest(method, url, rdr)
	if err != nil {
		fatalf("request error: %v", err)
	}
	if body != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	resp, err := client.Do(req)
	if err != nil {
		fatalf("connect to ulad operator.sock failed: %v", err)
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, 4<<20))
	if err != nil {
		fatalf("read response failed: %v", err)
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		fatalf("ulad error (HTTP %d): %s", resp.StatusCode, strings.TrimSpace(string(raw)))
	}
	return raw
}

func fatalf(format string, a ...any) {
	fmt.Fprintf(os.Stderr, format+"\n", a...)
	os.Exit(1)
}
