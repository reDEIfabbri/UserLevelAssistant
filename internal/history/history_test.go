package history

import (
	"errors"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	ulactx "ula/internal/context"
)

func testStore(t *testing.T) *Store {
	return New(filepath.Join(t.TempDir(), "h"), func(s string) string { return strings.ReplaceAll(s, "a\"b\nc", "[X]") })
}

func attempt(t *testing.T, s *Store, id string, step int, a Answer) {
	t.Helper()
	finish, err := s.Recorder(id, step)(Sent{Backend: "http_api", Model: "m", Host: "h", Messages: []ulactx.PromptMessage{{Role: "user", Content: "<hi>"}}})
	if err == nil {
		err = finish(a)
	}
	if err != nil {
		t.Fatal(err)
	}
}

func TestEntries(t *testing.T) {
	s := testStore(t)
	if _, _, err := s.Read("t1"); !errors.Is(err, ErrNone) {
		t.Errorf("no file: %v", err)
	}
	if _, err := os.Stat(s.dir); err == nil {
		t.Error("the folder was made before the first entry")
	}
	code := 200
	attempt(t, s, "t1", 1, Answer{Status: &code, Host: "h", Text: "secret a\"b\nc end"})
	attempt(t, s, "t1", 1, Answer{Host: "h", Err: &url.Error{Op: "Post", URL: "https://h/?key=K", Err: errors.New("refused")}})

	// A power cut in the middle of a line.
	p := filepath.Join(s.dir, "t1.jsonl")
	f, _ := os.OpenFile(p, os.O_APPEND|os.O_WRONLY, 0)
	_, _ = f.WriteString(`{"v":1,"type":"requ`)
	f.Close()
	if _, broken, err := s.Read("t1"); broken != 1 || err != nil {
		t.Errorf("broken last line: %d, %v", broken, err)
	}
	attempt(t, s, "t1", 2, Answer{Host: "elsewhere", Text: strings.Repeat("é", maxText)})

	es, broken, err := s.Read("t1")
	if err != nil || broken != 1 || len(es) != 6 {
		t.Fatalf("%d entries, %d broken, %v", len(es), broken, err)
	}
	for i, want := range []int{1, 1, 2, 2, 3, 3} {
		if es[i].Attempt != want || es[i].V != 1 || es[i].TaskID != "t1" {
			t.Errorf("entry %d: %+v", i, es[i])
		}
	}
	if es[0].Messages[0].Content != "<hi>" || es[1].Text != "secret [X] end" || *es[1].Status != 200 || es[1].Host != "" {
		t.Errorf("first attempt: %+v %+v", es[0], es[1])
	}
	if es[3].Error != "refused" || es[3].Status != nil {
		t.Errorf("failed attempt: %+v", es[3])
	}
	if !es[5].Cut || len(es[5].Text) != maxText || es[5].Host != "elsewhere" {
		t.Errorf("long answer: cut=%v len=%d host=%q", es[5].Cut, len(es[5].Text), es[5].Host)
	}
	for path, want := range map[string]os.FileMode{s.dir: 0o700, p: 0o600} {
		if st, err := os.Stat(path); err != nil || st.Mode().Perm() != want {
			t.Errorf("%s: %v, %v", path, st.Mode(), err)
		}
	}
	for _, id := range []string{"", ".", "..", "../x", "a/b", ".hidden"} {
		if _, err := s.Recorder(id, 1)(Sent{}); err == nil {
			t.Errorf("task ID %q was accepted", id)
		}
	}
}

func TestClean(t *testing.T) {
	s := testStore(t)
	day := 24 * time.Hour
	fill := func() {
		for id, days := range map[string]int{"open": 90, "old": 40, "b": 20, "c": 10, "new": 0} {
			attempt(t, s, id, 1, Answer{})
			p := filepath.Join(s.dir, id+".jsonl")
			if err := os.Truncate(p, 1000); err != nil {
				t.Fatal(err)
			}
			at := time.Now().Add(-time.Duration(days) * day)
			_ = os.Chtimes(p, at, at)
		}
	}
	for _, c := range []struct {
		max  int64
		want string
	}{{1 << 20, "b c new open"}, {3000, "c new open"}, {1, "open"}} {
		fill()
		if _, err := s.Clean(30*day, c.max, func(id string) bool { return id == "open" }); err != nil {
			t.Fatal(err)
		}
		var left []string
		es, _ := os.ReadDir(s.dir)
		for _, e := range es {
			left = append(left, strings.TrimSuffix(e.Name(), ".jsonl"))
		}
		if got := strings.Join(left, " "); got != c.want {
			t.Errorf("max %d: left %q, want %q", c.max, got, c.want)
		}
	}
	if n, err := New(filepath.Join(t.TempDir(), "none"), nil).Clean(day, 1, nil); n != 0 || err != nil {
		t.Errorf("no folder: %d, %v", n, err)
	}
}
