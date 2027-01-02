package main

import (
	"strings"
	"testing"

	ulactx "ula/internal/context"
	"ula/internal/history"
)

func TestFormatPrompt(t *testing.T) {
	code, ms := 200, int64(1500)
	got := formatPrompt(history.Entry{Type: "request", Step: 2, Attempt: 3, TS: "T", Backend: "http_api", Model: "m", Host: "h",
		Messages: []ulactx.PromptMessage{{Role: "user", Content: "clear\x1b[2J\x07 é\tx"}}}) +
		formatPrompt(history.Entry{Type: "answer", Step: 2, Attempt: 3, TS: "T", Status: &code, DurationMS: &ms, Text: "hi", Cut: true, Error: "bad"})
	want := "=== REQUEST step=2 attempt=3 T backend=http_api model=m host=h\n--- user\nclear�[2J� é\tx\n\n" +
		"=== ANSWER step=2 attempt=3 T status=200 duration=1500ms\nhi\n(cut at 1 MiB)\nERROR: bad\n\n"
	if got != want || strings.ContainsRune(got, 0x1b) {
		t.Errorf("got %q\nwant %q", got, want)
	}
}
