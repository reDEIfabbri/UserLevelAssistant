package main

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"strings"
	"unicode"

	"ula/internal/history"
	"ula/internal/webui"
)

// cmdPrompts prints what was sent to the AI model for a task, and its answers.
func cmdPrompts(client *http.Client, args []string, jsonOut bool) {
	if len(args) != 1 {
		usagef("usage: ula prompts <task-id>")
	}
	resp, err := client.Get("http://unix/v1/prompts?task_id=" + url.QueryEscape(args[0]))
	if err != nil {
		connFatal(err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		msg, _ := io.ReadAll(io.LimitReader(resp.Body, 4<<10))
		httpFatal(resp.StatusCode, msg)
	}
	var h webui.PromptHistory
	if err := json.NewDecoder(resp.Body).Decode(&h); err != nil {
		fatalf("prompts: %v", err)
	}
	if h.Broken > 0 {
		fmt.Fprintf(os.Stderr, "Skipped %d lines that cannot be read (for example after a power cut).\n", h.Broken)
	}
	if jsonOut {
		lines, err := history.Lines(h.Entries)
		if err != nil {
			fatalf("prompts: %v", err)
		}
		_, _ = os.Stdout.Write(lines)
		return
	}
	for _, e := range h.Entries {
		fmt.Print(formatPrompt(e))
	}
}

func formatPrompt(e history.Entry) string {
	var b strings.Builder
	fmt.Fprintf(&b, "=== %s step=%d attempt=%d %s", strings.ToUpper(e.Type), e.Step, e.Attempt, e.TS)
	for _, f := range []struct{ name, value string }{{"backend", e.Backend}, {"model", e.Model}, {"host", e.Host}, {"program", e.Program}} {
		if f.value != "" {
			fmt.Fprintf(&b, " %s=%s", f.name, f.value)
		}
	}
	if e.Status != nil {
		fmt.Fprintf(&b, " status=%d", *e.Status)
	}
	if e.DurationMS != nil {
		fmt.Fprintf(&b, " duration=%dms", *e.DurationMS)
	}
	b.WriteString("\n")
	for _, m := range e.Messages {
		fmt.Fprintf(&b, "--- %s\n%s\n", m.Role, m.Content)
	}
	if e.Text != "" {
		b.WriteString(e.Text + "\n")
	}
	if e.Cut {
		b.WriteString("(cut at 1 MiB)\n")
	}
	if e.Error != "" {
		b.WriteString("ERROR: " + e.Error + "\n")
	}
	b.WriteString("\n")
	// Text of a model or a tool must not control the terminal.
	return strings.Map(func(r rune) rune {
		if unicode.IsControl(r) && r != '\n' && r != '\t' {
			return '�'
		}
		return r
	}, b.String())
}
