package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"
	"unicode"

	"ula/internal/auth"
	"ula/internal/dlp"
	"ula/internal/ipc"
	"ula/internal/paths"
	"ula/internal/webui"
)

func main() {
	defaultSock := os.Getenv("ULA_OPERATOR_SOCK")
	if defaultSock == "" {
		runDir := os.Getenv("ULA_RUN_DIR")
		if runDir == "" {
			runDir = paths.RunDir
		}
		defaultSock = paths.OperatorSock(runDir)
	}

	specs := map[string]cmdSpec{
		"ask":       {"wait": false},
		"status":    {},
		"logs":      {"f": false, "follow": false},
		"fetch-log": {"n": true},
		"approve":   {"deny": false, "reason": true},
		"rollback":  {},
		"export":    {"out": true, "with-prompts": false},
		"prompts":   {},
		"pref":      {},
		"token":     {},
		"doctor":    {"v": false, "verbose": false},
		"connect":   {"show": false},
		"mcp":       {},
		// secret and auth parse their own options (see cmdSecret, cmdAuth).
	}
	pa, err := parseArgs(os.Args[1:], specs)
	if err == errHelp {
		printUsage()
		os.Exit(0)
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, "ula: %v\n", err)
		printUsage()
		os.Exit(2)
	}
	if pa.cmd == "" {
		printUsage()
		os.Exit(2)
	}
	sockPath := defaultSock
	if pa.global.sockSet {
		sockPath = pa.global.sock
	}
	if pa.cmd == "mcp" && !pa.global.sockSet {
		sockPath = paths.ConnectSock(filepath.Dir(defaultSock))
	}
	jsonOut := pa.global.json
	client := ipc.NewUnixClient(sockPath)
	rest := pa.pos

	switch pa.cmd {
	case "ask":
		cmdAsk(client, rest, pa.has("wait"), jsonOut)
	case "status":
		cmdStatus(client, rest, jsonOut)
	case "logs":
		cmdLogs(client, rest, pa.has("f") || pa.has("follow"), jsonOut)
	case "fetch-log":
		cmdFetchLog(client, rest, pa.flags, jsonOut)
	case "approve":
		cmdApprove(client, rest, pa.has("deny"), pa.flags["reason"], jsonOut)
	case "rollback":
		cmdRollback(client, rest, jsonOut)
	case "export":
		cmdExport(client, rest, pa.flags["out"], pa.has("with-prompts"), jsonOut)
	case "prompts":
		cmdPrompts(client, rest, jsonOut)
	case "pref":
		cmdPref(client, rest, jsonOut)
	case "secret":
		cmdSecret(client, sockPath, rest, jsonOut)
	case "auth":
		cmdAuth(client, sockPath, rest, jsonOut)
	case "token":
		cmdToken(client, jsonOut)
	case "connect":
		cmdConnect(rest, pa.has("show"))
	case "mcp":
		runMCP(client)
	case "doctor":
		cmdDoctor(sockPath, rest, pa.has("v") || pa.has("verbose"), jsonOut)
	default:
		fmt.Fprintf(os.Stderr, "ula: unknown command %q\n", pa.cmd)
		printUsage()
		os.Exit(2)
	}
}

func printUsage() {
	fmt.Fprintf(os.Stderr, `Usage: ula [--sock <operator.sock>] [--json] <command> [args]
Commands:
  ask [--wait] "<goal>"              Submit task to ulad
  status [<task-id>]                 Show daemon status and tasks, or one task
  logs [-f] <task-id>                Show scrubbed session log (-f: follow until done)
  fetch-log [-n <count>] [<task-id>] Show files downloaded with ula-fetch, newest first
  approve [--deny [--reason <text>]] <task-id>
                                     Approve or deny a pending action; with a
                                     reason the assistant makes another plan
  rollback <task-id>                 Roll back patched /etc files via pre-task snapshot
  export <task-id> [--out file|-] [--with-prompts]
                                     Save sanitized support bundle (default ./<id>-bundle.tar.gz)
  prompts <task-id>                  Show what was sent to the AI model and its
                                     answers, if [history] prompts is on
  pref (list | set <k> <v>)          Inspect or update daemon preferences
  connect [--show] <app> [-- opts]   Start an AI app (claude) that uses ULA as a
                                     plugin and can reach nothing else (preview)
  mcp                                The plugin itself; the app starts it
  doctor [-v]                        Check the installation (use sudo for all checks)
  token                              Print Web UI operator token from ulad
  secret (set <name> [val|--stdin]|list|rm) [--vault-file <p>] [--pid <n>]
                                     Manage DLP secret vault (never displays values)
  auth login <provider> [...]        RFC 8628 headless OAuth device-code login

Options may appear before or after the command and its arguments. Use --
to end option parsing, e.g.: ula ask -- "explain the --json flag"
`)
}

func cmdAsk(client *http.Client, rem []string, wait bool, jsonOut bool) {
	if len(rem) == 0 {
		usagef("usage: ula ask [--wait] \"<goal>\"")
	}
	goal := strings.Join(rem, " ")
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/ask", map[string]any{
		"goal": goal,
		"wait": wait,
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var snap webui.TaskSnapshot
	_ = json.Unmarshal(respBytes, &snap)
	fmt.Printf("TASK_ID=%s STATE=%s STEP=%d SUMMARY=%s\n", snap.ID, snap.State, snap.Step, snap.Summary)
}

type statusResp struct {
	PID     int                  `json:"pid"`
	Backend string               `json:"backend"`
	WebAddr string               `json:"web_addr"`
	History bool                 `json:"prompt_history"`
	Model   *webui.ModelInUse    `json:"model"`
	Tasks   []webui.TaskSnapshot `json:"tasks"`
	Facts   map[string]string    `json:"facts"`
}

func fetchStatus(client *http.Client) ([]byte, statusResp) {
	raw := doJSON(client, http.MethodGet, "http://unix/v1/status", nil)
	var st statusResp
	_ = json.Unmarshal(raw, &st)
	return raw, st
}

func findTask(st statusResp, id string) (webui.TaskSnapshot, bool) {
	for _, t := range st.Tasks {
		if t.ID == id {
			return t, true
		}
	}
	return webui.TaskSnapshot{}, false
}

func printTaskLine(t webui.TaskSnapshot) {
	fmt.Printf("- %s state=%s step=%d last=%s summary=%s\n", t.ID, t.State, t.Step, t.LastTool, t.Summary)
}

// cmdStatus prints the daemon and all tasks, or a single task.
func cmdStatus(client *http.Client, args []string, jsonOut bool) {
	if len(args) > 1 {
		usagef("usage: ula status [<task-id>]")
	}
	raw, st := fetchStatus(client)
	if len(args) == 1 {
		t, ok := findTask(st, args[0])
		if !ok {
			fatalf("task %q not found", args[0])
		}
		if jsonOut {
			b, _ := json.Marshal(t)
			fmt.Println(string(b))
			return
		}
		printTaskLine(t)
		if t.PendingApproval && t.PendingCommand != "" {
			// For ula-pkg-local this includes ulad's inspect report with
			// the package's install scripts: read it before approving.
			switch t.ApprovalReason {
			case "always":
				fmt.Println("  awaiting approval for (always asked, under every approval_policy):")
			case "requested":
				fmt.Println("  awaiting approval for (the assistant asked for approval):")
			default:
				fmt.Println("  awaiting approval for:")
			}
			for _, line := range strings.Split(t.PendingCommand, "\n") {
				fmt.Println("    " + line)
			}
		}
		return
	}
	if jsonOut {
		fmt.Println(string(raw))
		return
	}
	hist := "off"
	if st.History {
		hist = "on"
	}
	fmt.Printf("ULAD pid=%d backend=%s web=http://%s tasks=%d prompt_history=%s\n", st.PID, st.Backend, st.WebAddr, len(st.Tasks), hist)
	if m := st.Model; m != nil {
		// scripts/ula-rescue-profile reads this line.
		fmt.Printf("MODEL provider=%s model=%s url=%s key=%s strict_local=%t approval_policy=%s\n",
			word(m.Provider), word(m.Model), word(m.URL), word(m.KeyName), m.StrictLocal, word(m.ApprovalPolicy))
	}
	for _, t := range st.Tasks {
		printTaskLine(t)
	}
}

// word keeps a value from looking like several.
func word(s string) string {
	if strings.ContainsFunc(s, func(r rune) bool { return unicode.IsSpace(r) || unicode.IsControl(r) }) {
		return "?"
	}
	return s
}

func fetchLog(client *http.Client, id string) []byte {
	return doJSON(client, http.MethodGet, "http://unix/v1/logs?task_id="+url.QueryEscape(id), nil)
}

// taskFinished reports states in which a task's log no longer grows.
func taskFinished(state string) bool {
	switch state {
	case "done", "failed", "denied", "rolled_back", "interrupted":
		return true
	}
	return false
}

// cmdLogs prints a task's scrubbed session log; with --follow it keeps
// printing new lines until the task finishes (also through approval gates
// and quota pauses, which another terminal or the Web UI may resolve).
func cmdLogs(client *http.Client, args []string, follow, jsonOut bool) {
	if len(args) != 1 {
		usagef("usage: ula logs [-f] <task-id>")
	}
	if follow && jsonOut {
		usagef("ula logs: --follow and --json cannot be combined")
	}
	id := args[0]
	logText := func() string {
		var out struct {
			Log string `json:"log"`
		}
		_ = json.Unmarshal(fetchLog(client, id), &out)
		return out.Log
	}
	if jsonOut {
		fmt.Println(string(fetchLog(client, id)))
		return
	}
	printed := logText()
	fmt.Print(printed)
	for follow {
		_, st := fetchStatus(client)
		t, ok := findTask(st, id)
		done := !ok || taskFinished(t.State)
		cur := logText()
		if strings.HasPrefix(cur, printed) {
			fmt.Print(cur[len(printed):])
		} else {
			fmt.Print(cur) // log was rewritten (e.g. re-scrubbed): show it again
		}
		printed = cur
		if done {
			return
		}
		time.Sleep(time.Second)
	}
}

// cmdFetchLog lists ula-fetch downloads, newest first. ulad returns the newest
// 500, so a task whose downloads are all older shows none.
func cmdFetchLog(client *http.Client, args []string, flags map[string]string, jsonOut bool) {
	const usage = "usage: ula fetch-log [-n <count>] [<task-id>]"
	if len(args) > 1 {
		usagef(usage)
	}
	limit := 20
	if v, ok := flags["n"]; ok {
		n, err := strconv.Atoi(v)
		if err != nil || n < 1 {
			usagef(usage)
		}
		limit = n
	}
	var all []webui.FetchLogEntry
	if err := json.Unmarshal(doJSON(client, http.MethodGet, "http://unix/v1/fetch-log", nil), &all); err != nil {
		fatalf("fetch-log: %v", err)
	}
	shown := []webui.FetchLogEntry{}
	for _, e := range all {
		if len(shown) < limit && (len(args) == 0 || e.Task == args[0]) {
			shown = append(shown, e)
		}
	}
	if jsonOut {
		b, _ := json.Marshal(shown)
		fmt.Println(string(b))
		return
	}
	if len(shown) == 0 {
		fmt.Println("No downloads found.")
	}
	for _, e := range shown {
		task := e.Task
		if task == "" {
			task = "-"
		}
		fmt.Printf("%s task=%s sha256=%s url=%s\n", e.Time, task, e.SHA256, e.URL)
	}
}

func cmdApprove(client *http.Client, rem []string, deny bool, reason string, jsonOut bool) {
	if len(rem) < 1 || len(rem) > 2 || (len(rem) == 2 && !strings.EqualFold(rem[1], "deny")) {
		usagef("usage: ula approve [--deny [--reason <text>]] <task-id>")
	}
	allow := !deny
	if len(rem) >= 2 && strings.EqualFold(rem[1], "deny") {
		allow = false
	}
	if allow && reason != "" {
		usagef("--reason needs --deny")
	}
	respBytes := doJSON(client, http.MethodPost, "http://unix/v1/approve", map[string]any{
		"task_id": rem[0],
		"allow":   allow,
		"reason":  reason,
	})
	if jsonOut {
		fmt.Println(string(respBytes))
		return
	}
	var snap webui.TaskSnapshot
	_ = json.Unmarshal(respBytes, &snap)
	fmt.Printf("TASK_ID=%s STATE=%s SUMMARY=%s\n", snap.ID, snap.State, snap.Summary)
}

// cmdExport downloads a task's sanitized bundle and writes it here, as the
// operator: to --out, to ./<task-id>-bundle.tar.gz by default, or to standard
// output with --out -. Existing files are never overwritten.
func cmdExport(client *http.Client, args []string, outPath string, withPrompts, jsonOut bool) {
	if len(args) != 1 {
		usagef("usage: ula export <task-id> [--out <path.tar.gz> | --out -] [--with-prompts]")
	}
	taskID := args[0]
	if outPath == "" {
		outPath = filepath.Base(taskID) + "-bundle.tar.gz"
	}

	query := "task_id=" + url.QueryEscape(taskID)
	if withPrompts {
		query += "&prompts=1"
	}
	resp, err := client.Get("http://unix/v1/export?" + query)
	if err != nil {
		connFatal(err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		msg, _ := io.ReadAll(io.LimitReader(resp.Body, 4<<10))
		httpFatal(resp.StatusCode, msg)
	}

	if resp.Header.Get(webui.PromptsLeftOutHeader) != "" {
		fmt.Fprintln(os.Stderr, "The bundle does not contain the prompt history of this task. Add it with --with-prompts.")
	}
	if outPath == "-" {
		if _, err := io.Copy(os.Stdout, resp.Body); err != nil {
			fatalf("write bundle: %v", err)
		}
		return
	}
	f, err := os.OpenFile(outPath, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
	if err != nil {
		fatalf("create %s: %v", outPath, err)
	}
	n, err := io.Copy(f, resp.Body)
	if cerr := f.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		_ = os.Remove(outPath)
		fatalf("write %s: %v", outPath, err)
	}
	if jsonOut {
		b, _ := json.Marshal(map[string]any{"task_id": taskID, "out_path": outPath, "bytes": n})
		fmt.Println(string(b))
		return
	}
	fmt.Printf("EXPORTED task=%s path=%s bytes=%d\n", taskID, outPath, n)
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
	usagef("usage: ula pref (list | set <key> <value>)")
}

func cmdRollback(client *http.Client, args []string, jsonOut bool) {
	if len(args) != 1 {
		usagef("usage: ula rollback <task-id>")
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

// notifyDaemonReload asks a running ulad to reload its vault. The
// operator-socket verb works on every OS; SIGHUP is the fallback for an
// older daemon or when the socket is unreachable.
func notifyDaemonReload(client *http.Client, sockPath string, explicitPID int) bool {
	if tryDoJSON(client, http.MethodPost, "http://unix/v1/reload", nil) {
		return true
	}
	return signalDaemonSIGHUP(sockPath, explicitPID)
}

func signalDaemonSIGHUP(sockPath string, explicitPID int) bool {
	pid := explicitPID
	if pid <= 0 && sockPath != "" {
		metaPath := paths.DaemonMeta(filepath.Dir(sockPath))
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
		usagef("usage: ula secret (set <name> [val|--stdin] | list | rm <name> | bind <name> <etc-target-glob> --ssid <ssid> [--eap-domain <d>] | unbind <name> [<etc-target-glob>]) [--vault-file <path>] [--pid <n>]")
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
			bindings, _ := dlp.LoadBindings(dlp.BindingsPath(vaultFile))
			if jsonOut {
				if bindings == nil {
					bindings = []dlp.Binding{}
				}
				b, _ := json.Marshal(map[string]any{"names": names, "bindings": bindings})
				fmt.Println(string(b))
				return
			}
			for _, n := range names {
				fmt.Println(n)
			}
			printBindings(bindings)
			return
		}
		respBytes := doJSON(client, http.MethodGet, "http://unix/v1/secret/list", nil)
		if jsonOut {
			fmt.Println(string(respBytes))
			return
		}
		var out struct {
			Names    []string      `json:"names"`
			Bindings []dlp.Binding `json:"bindings"`
		}
		_ = json.Unmarshal(respBytes, &out)
		for _, n := range out.Names {
			fmt.Println(n)
		}
		printBindings(out.Bindings)
	case "set":
		if len(pos) < 1 {
			usagef("usage: ula secret set <name> [value|--stdin] [--vault-file <path>] [--pid <n>]")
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
			signaled := notifyDaemonReload(client, sockPath, pid) || synced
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
			usagef("usage: ula secret rm <name> [--vault-file <path>] [--pid <n>]")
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
				_, _ = dlp.RemoveBindings(dlp.BindingsPath(vaultFile), name, "")
			}
			synced := tryDoJSON(client, http.MethodPost, "http://unix/v1/secret/rm", map[string]string{
				"name": name,
			})
			if removed || synced {
				_ = notifyDaemonReload(client, sockPath, pid)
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
	case "bind":
		var ssid, domain string
		var rest []string
		for i := 0; i < len(pos); i++ {
			switch {
			case pos[i] == "--ssid" && i+1 < len(pos):
				ssid = pos[i+1]
				i++
			case strings.HasPrefix(pos[i], "--ssid="):
				ssid = strings.TrimPrefix(pos[i], "--ssid=")
			case pos[i] == "--eap-domain" && i+1 < len(pos):
				domain = pos[i+1]
				i++
			case strings.HasPrefix(pos[i], "--eap-domain="):
				domain = strings.TrimPrefix(pos[i], "--eap-domain=")
			default:
				rest = append(rest, pos[i])
			}
		}
		if len(rest) != 2 || ssid == "" {
			usagef("usage: ula secret bind <name> <etc-target-glob> --ssid <ssid> [--eap-domain <server-domain>] [--vault-file <path>]")
		}
		req := dlp.Binding{Name: rest[0], Target: rest[1], SSID: ssid, Domain: domain}
		if vaultFile != "" {
			sc := dlp.NewScrubber()
			if err := sc.LoadVault(vaultFile); err != nil {
				fatalf("load vault %s: %v", vaultFile, err)
			}
			if !containsString(sc.ListNames(), req.Name) {
				fatalf("no secret named %q in %s", req.Name, vaultFile)
			}
			b, err := dlp.AddBinding(dlp.BindingsPath(vaultFile), req)
			if err != nil {
				usagef("ula secret bind: %v", err)
			}
			req = b
		} else {
			respBytes := doJSON(client, http.MethodPost, "http://unix/v1/secret/bind", req)
			var out struct {
				Binding dlp.Binding `json:"binding"`
			}
			_ = json.Unmarshal(respBytes, &out)
			req = out.Binding
		}
		if jsonOut {
			b, _ := json.Marshal(map[string]any{"ok": true, "binding": req})
			fmt.Println(string(b))
			return
		}
		fmt.Printf("SECRET_BOUND name=%s target=/etc/%s ssid=%q%s\n", req.Name, req.Target, req.SSID, eapSuffix(req))
	case "unbind":
		if len(pos) < 1 || len(pos) > 2 {
			usagef("usage: ula secret unbind <name> [<etc-target-glob>] [--vault-file <path>]")
		}
		target := ""
		if len(pos) == 2 {
			target = pos[1]
		}
		n := 0
		if vaultFile != "" {
			var err error
			if n, err = dlp.RemoveBindings(dlp.BindingsPath(vaultFile), pos[0], target); err != nil {
				fatalf("unbind: %v", err)
			}
		} else {
			respBytes := doJSON(client, http.MethodPost, "http://unix/v1/secret/unbind", map[string]string{"name": pos[0], "target": target})
			var out struct {
				Removed int `json:"removed"`
			}
			_ = json.Unmarshal(respBytes, &out)
			n = out.Removed
		}
		if jsonOut {
			b, _ := json.Marshal(map[string]any{"removed": n, "name": pos[0]})
			fmt.Println(string(b))
			return
		}
		fmt.Printf("SECRET_UNBOUND name=%s removed=%d\n", pos[0], n)
	default:
		usagef("usage: ula secret (set <name> [val|--stdin] | list | rm <name> | bind <name> <etc-target-glob> --ssid <ssid> [--eap-domain <d>] | unbind <name> [<etc-target-glob>]) [--vault-file <path>] [--pid <n>]")
	}
}

func cmdAuth(client *http.Client, sockPath string, args []string, jsonOut bool) {
	if len(args) < 2 || args[0] != "login" {
		usagef("usage: ula auth login <provider> [--device-url <url>] [--token-url <url>] [--client-id <id>] [--scope <s>] [--vault-file <path>] [--pid <n>]")
	}
	var provider, deviceURL, tokenURL, clientID, scope, vaultFile string
	var pid int
	rem := args[1:]
	for i := 0; i < len(rem); i++ {
		a := rem[i]
		switch {
		case a == "--device-url" && i+1 < len(rem):
			deviceURL = rem[i+1]
			i++
		case a == "--token-url" && i+1 < len(rem):
			tokenURL = rem[i+1]
			i++
		case a == "--client-id" && i+1 < len(rem):
			clientID = rem[i+1]
			i++
		case a == "--scope" && i+1 < len(rem):
			scope = rem[i+1]
			i++
		case a == "--vault-file" && i+1 < len(rem):
			vaultFile = rem[i+1]
			i++
		case a == "--pid" && i+1 < len(rem):
			pid, _ = strconv.Atoi(rem[i+1])
			i++
		case !strings.HasPrefix(a, "-") && provider == "":
			provider = a
		}
	}
	if provider == "" {
		fatalf("provider is required (e.g. openai, gemini, github, openrouter)")
	}
	cfg := auth.ProviderOAuthPreset(provider)
	provider = cfg.Provider // "google" is "gemini" everywhere else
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
	if tok.RefreshToken != "" {
		stored = append(stored, refreshKey)
	}
	session := auth.NewSession(cfg, tok, time.Now())
	if vaultFile == "" {
		_ = doJSON(client, http.MethodPost, "http://unix/v1/auth/login", map[string]any{"provider": provider, "token": tok, "session": session})
	} else {
		if err := writeVaultEntry(vaultFile, accessKey, tok.AccessToken); err != nil {
			fatalf("save oauth token to vault: %v", err)
		}
		if tok.RefreshToken != "" {
			if err := writeVaultEntry(vaultFile, refreshKey, tok.RefreshToken); err != nil {
				fatalf("save oauth token to vault: %v", err)
			}
		}
		if err := auth.SaveSession(auth.SessionsPath(vaultFile), provider, session); err != nil {
			fatalf("save oauth session: %v", err)
		}
	}
	tok.AccessToken = ""
	tok.RefreshToken = ""
	if vaultFile != "" {
		_ = notifyDaemonReload(client, sockPath, pid)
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
		connFatal(err)
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(io.LimitReader(resp.Body, 4<<20))
	if err != nil {
		fatalf("read response failed: %v", err)
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		httpFatal(resp.StatusCode, raw)
	}
	return raw
}

// Exit codes (ula(1) EXIT STATUS): 0 success, 1 error, 2 usage,
// 3 not allowed to use the operator socket, 4 ulad not running.
const (
	exitError        = 1
	exitUnauthorized = 3
	exitOffline      = 4
)

// connFatal exits for a failed connection to operator.sock: 4 if ulad is not
// running (socket missing or refusing), 3 if the caller may not connect
// (not in ula-operator), 1 otherwise.
func connFatal(err error) {
	switch {
	case errors.Is(err, syscall.ENOENT), errors.Is(err, syscall.ECONNREFUSED):
		fmt.Fprintf(os.Stderr, "ulad is not running (operator socket unavailable): %v\n", err)
		os.Exit(exitOffline)
	case errors.Is(err, syscall.EACCES), errors.Is(err, syscall.EPERM):
		fmt.Fprintf(os.Stderr, "permission denied on the operator socket; is this user in the ula-operator group? (%v)\n", err)
		os.Exit(exitUnauthorized)
	}
	fatalf("connect to ulad operator.sock failed: %v", err)
}

// httpFatal exits for an error response from ulad (401/403 -> 3).
func httpFatal(code int, body []byte) {
	fmt.Fprintf(os.Stderr, "ulad error (HTTP %d): %s\n", code, strings.TrimSpace(string(body)))
	if code == http.StatusUnauthorized || code == http.StatusForbidden {
		os.Exit(exitUnauthorized)
	}
	os.Exit(exitError)
}

// usagef reports a usage error (exit status 2).
func usagef(format string, a ...any) {
	fmt.Fprintf(os.Stderr, format+"\n", a...)
	os.Exit(2)
}

func fatalf(format string, a ...any) {
	fmt.Fprintf(os.Stderr, format+"\n", a...)
	os.Exit(1)
}

func printBindings(bs []dlp.Binding) {
	for _, b := range bs {
		fmt.Printf("BIND %s target=/etc/%s ssid=%q%s\n", b.Name, b.Target, b.SSID, eapSuffix(b))
	}
}

func eapSuffix(b dlp.Binding) string {
	if b.Domain == "" {
		return ""
	}
	return " eap_domain=" + b.Domain
}

func containsString(list []string, s string) bool {
	for _, x := range list {
		if x == s {
			return true
		}
	}
	return false
}
