package main

import (
	"context"
	"errors"
	"testing"
	"time"
)

type answer struct {
	who string
	err error
}

func TestDesktopGuard(t *testing.T) {
	bad := errors.New("no answer")
	for _, tc := range []struct {
		name    string
		answers []answer // the last one repeats
		stops   int
	}{
		{"closed", []answer{{}}, 0},
		{"open at the start", []answer{{who: "everyone"}}, 1},
		{"opened later", []answer{{}, {}, {}, {who: "localuser:bob"}}, 1},
		{"slow start", []answer{{err: bad}, {err: bad}, {}}, 0},
		{"never answers", []answer{{err: bad}}, 1},
		{"stops answering later", []answer{{}, {err: bad}}, 0},
		{"opened after an error", []answer{{}, {err: bad}, {who: "everyone"}}, 1},
	} {
		n, stops := 0, 0
		g := desktopGuard{
			openTo: func() (string, error) {
				a := tc.answers[min(n, len(tc.answers)-1)]
				n++
				return a.who, a.err
			},
			stop:  func() { stops++ },
			every: time.Millisecond,
			tries: 3,
		}
		ctx, cancel := context.WithTimeout(context.Background(), 100*time.Millisecond)
		if g.first() {
			g.watch(ctx)
		}
		cancel()
		if stops != tc.stops {
			t.Errorf("%s: stopped %d times, want %d", tc.name, stops, tc.stops)
		}
	}
}
