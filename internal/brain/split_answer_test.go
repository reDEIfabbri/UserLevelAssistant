package brain

import (
	"context"
	"errors"
	"reflect"
	"testing"
	"time"
)

func TestParseDecisionSplitAnswer(t *testing.T) {
	ss := Decision{Thought: "look at the port", Tool: "ula-sock-diag", Args: []string{"--listen", "--port", "7443"}}
	for name, tc := range map[string]struct {
		raw  string
		want Decision
	}{
		"comma between":     {`{"thought":"look at the port"},{"tool":"ula-sock-diag","args":["--listen","--port","7443"],"done":false}`, ss},
		"own lines":         {"{\"thought\":\"look at the port\"}\n{\"tool\":\"ula-sock-diag\",\"args\":[\"--listen\",\"--port\",\"7443\"]}", ss},
		"compact form":      {`{"t":"look at the port"} {"cmd":["ula-sock-diag","--listen","--port","7443"]}`, ss},
		"fenced":            {"```json\n{\"thought\":\"look at the port\"}\n```\n```json\n{\"tool\":\"ula-sock-diag\",\"args\":[\"--listen\",\"--port\",\"7443\"]}\n```", ss},
		"wrapped":           {`{"response":"{\"thought\":\"look at the port\"},{\"tool\":\"ula-sock-diag\",\"args\":[\"--listen\",\"--port\",\"7443\"]}"}`, ss},
		"own thought stays": {`{"thought":"first"},{"thought":"second","tool":"ula-see"}`, Decision{Thought: "second", Tool: "ula-see"}},
		"only one action":   {`{"thought":"x"},{"tool":"ula-see"},{"tool":"ula-dmesg"}`, Decision{Thought: "x", Tool: "ula-see"}},
		"then done":         {`{"thought":"all good"},{"done":true,"summary":"fixed"}`, Decision{Thought: "all good", Done: true, Summary: "fixed"}},
	} {
		got, err := ParseDecision(tc.raw)
		if err != nil || !reflect.DeepEqual(got, tc.want) {
			t.Errorf("%s: got %+v, %v; want %+v", name, got, err, tc.want)
		}
	}
	for _, raw := range []string{`{"thought":"hmm"}`, `{"thought":"hmm","tool":" ","done":false}`} {
		if d, err := ParseDecision(raw); !errors.Is(err, errNoAction) {
			t.Errorf("%s: got %+v, %v; want errNoAction", raw, d, err)
		}
	}
}

type scriptedAnswers struct {
	raw   []string
	calls int
}

func (s *scriptedAnswers) Name() string { return "scripted" }
func (s *scriptedAnswers) Decide(context.Context, Request) (Decision, error) {
	raw := s.raw[s.calls]
	s.calls++
	return ParseDecision(raw)
}

func TestAnswerWithoutToolIsAskedAgain(t *testing.T) {
	b := &scriptedAnswers{raw: []string{`{"thought":"hmm"}`, `{"thought":"now","tool":"ula-see"}`}}
	f := NewFailoverBrain(time.Second, b)
	f.SleepFunc = func(context.Context, time.Duration) error { return nil }
	d, err := f.Decide(context.Background(), Request{TaskID: "t"})
	if err != nil || d.Tool != "ula-see" || b.calls != 2 {
		t.Fatalf("got %+v, %v after %d calls; want ula-see after 2", d, err, b.calls)
	}
}
