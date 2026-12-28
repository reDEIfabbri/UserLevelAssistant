package stream

import (
	"context"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

func TestStreamerArgsIncludeDrawMouse1(t *testing.T) {
	s := NewStreamer(Config{Display: ":99", VideoSize: "1280x720", Framerate: 15})
	argsTS := strings.Join(s.BuildFFmpegArgs("mpegts"), " ")
	if !strings.Contains(argsTS, "-f x11grab -draw_mouse 1") || !strings.Contains(argsTS, "-i :99") || !strings.Contains(argsTS, "+resend_headers") {
		t.Fatalf("unexpected mpegts ffmpeg args: %s", argsTS)
	}
	argsMJPEG := strings.Join(s.BuildFFmpegArgs("mjpeg"), " ")
	if !strings.Contains(argsMJPEG, "-draw_mouse 1") || !strings.Contains(argsMJPEG, "-f mpjpeg") {
		t.Fatalf("unexpected mjpeg ffmpeg args: %s", argsMJPEG)
	}
}

func TestStreamerZeroIdleCPULifecycle(t *testing.T) {
	var mu sync.Mutex
	starts := 0
	stops := 0

	s := NewStreamer(Config{
		Display:   ":99",
		IdleGrace: 40 * time.Millisecond,
		StartProc: func(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error) {
			mu.Lock()
			starts++
			mu.Unlock()
			pr, pw := io.Pipe()
			go func() {
				_, _ = pw.Write([]byte("FRAME1"))
				<-ctx.Done()
				_ = pw.Close()
			}()
			waitFn := func() error {
				mu.Lock()
				stops++
				mu.Unlock()
				return nil
			}
			return pr, waitFn, nil
		},
	})

	if s.IsRunning() || s.ActiveViewers() != 0 {
		t.Fatalf("expected idle streamer initially")
	}

	ch1, rel1, err := s.Subscribe("mpegts")
	if err != nil {
		t.Fatal(err)
	}
	ch2, rel2, err := s.Subscribe("mpegts")
	if err != nil {
		t.Fatal(err)
	}
	if !s.IsRunning() || s.ActiveViewers() != 2 {
		t.Fatalf("expected running streamer with 2 viewers, running=%v viewers=%d", s.IsRunning(), s.ActiveViewers())
	}

	select {
	case chunk := <-ch1:
		if string(chunk) != "FRAME1" {
			t.Fatalf("unexpected chunk %q", string(chunk))
		}
	case <-time.After(500 * time.Millisecond):
		t.Fatalf("timed out waiting for frame")
	}
	_ = ch2

	// Dropping 1st viewer leaves capture alive while 2nd remains connected.
	rel1()
	time.Sleep(80 * time.Millisecond)
	if !s.IsRunning() || s.ActiveViewers() != 1 {
		t.Fatalf("expected streamer to stay active for remaining viewer")
	}

	// Dropping last viewer tears down ffmpeg after IdleGrace.
	rel2()
	time.Sleep(120 * time.Millisecond)
	if s.IsRunning() || s.ActiveViewers() != 0 {
		t.Fatalf("expected streamer to stop at 0 viewers, running=%v viewers=%d", s.IsRunning(), s.ActiveViewers())
	}

	mu.Lock()
	defer mu.Unlock()
	if starts != 1 || stops != 1 {
		t.Fatalf("expected 1 start and 1 stop, got starts=%d stops=%d", starts, stops)
	}
}

func TestStreamerConcurrentMJPEGAndMPEGTSIsolation(t *testing.T) {
	s := NewStreamer(Config{
		Display:   ":99",
		IdleGrace: 40 * time.Millisecond,
		StartProc: func(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error) {
			joined := strings.Join(args, " ")
			pr, pw := io.Pipe()
			payload := []byte("MPEGTS_HDR")
			if strings.Contains(joined, "-f mpjpeg") {
				payload = []byte("--ulastream\r\nJPEG_HDR")
			}
			go func() {
				_, _ = pw.Write(payload)
				<-ctx.Done()
				_ = pw.Close()
			}()
			return pr, func() error { return nil }, nil
		},
	})

	chMJ, relMJ, err := s.Subscribe("mjpeg")
	if err != nil {
		t.Fatal(err)
	}
	chTS, relTS, err := s.Subscribe("mpegts")
	if err != nil {
		t.Fatal(err)
	}
	if s.ActiveViewers() != 2 {
		t.Fatalf("expected 2 viewers across mjpeg+mpegts, got %d", s.ActiveViewers())
	}

	gotMJ := string(<-chMJ)
	gotTS := string(<-chTS)
	if !strings.Contains(gotMJ, "JPEG_HDR") {
		t.Fatalf("mjpeg viewer got wrong stream: %q", gotMJ)
	}
	if !strings.Contains(gotTS, "MPEGTS_HDR") {
		t.Fatalf("mpegts viewer got wrong stream: %q", gotTS)
	}

	relMJ()
	relTS()
	time.Sleep(120 * time.Millisecond)
	if s.IsRunning() || s.ActiveViewers() != 0 {
		t.Fatalf("expected both format pipelines stopped at 0 viewers, running=%v viewers=%d", s.IsRunning(), s.ActiveViewers())
	}
}

func TestStreamerResolvesDynamicDisplayFile(t *testing.T) {
	dir := t.TempDir()
	dispFile := filepath.Join(dir, "display")
	s := NewStreamer(Config{
		Display:      ":99",
		DisplayFiles: []string{filepath.Join(dir, "missing"), dispFile},
	})
	if args := strings.Join(s.BuildFFmpegArgs("mjpeg"), " "); !strings.Contains(args, "-i :99") {
		t.Fatalf("expected initial fallback :99, got %s", args)
	}
	if err := os.WriteFile(dispFile, []byte("127.0.0.1:99\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if args := strings.Join(s.BuildFFmpegArgs("mjpeg"), " "); !strings.Contains(args, "-i 127.0.0.1:99") {
		t.Fatalf("expected dynamic display file 127.0.0.1:99, got %s", args)
	}
}

func TestStreamerServeHTTPReturns503WhenCaptureFails(t *testing.T) {
	s := NewStreamer(Config{
		Display:   ":99",
		IdleGrace: 20 * time.Millisecond,
		StartProc: func(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error) {
			pr, pw := io.Pipe()
			_ = pw.Close()
			return pr, func() error { return io.EOF }, nil
		},
	})

	req := httptest.NewRequest(http.MethodGet, "/stream.mjpeg", nil)
	rec := httptest.NewRecorder()
	s.ServeHTTP(rec, req)

	if rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("expected HTTP 503 when capture produces 0 bytes, got %d (%s)", rec.Code, rec.Body.String())
	}
}

// A viewer who connects while the previous capture is still winding down must
// get the new capture's frames and stay connected.
func TestStreamerOldCaptureDoesNotDropNewViewer(t *testing.T) {
	finishOld := make(chan struct{})
	oldDone := make(chan struct{})
	starts := 0
	s := NewStreamer(Config{
		IdleGrace: 10 * time.Millisecond,
		StartProc: func(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error) {
			starts++
			pr, pw := io.Pipe()
			if starts == 1 {
				go func() {
					<-finishOld
					_, _ = pw.Write([]byte("OLD"))
					_ = pw.Close()
				}()
				return pr, func() error { close(oldDone); return nil }, nil
			}
			go func() {
				<-oldDone
				time.Sleep(30 * time.Millisecond)
				_, _ = pw.Write([]byte("NEW"))
			}()
			return pr, nil, nil
		},
	})
	_, release, err := s.Subscribe("mpegts")
	if err != nil {
		t.Fatal(err)
	}
	release()
	for i := 0; s.IsRunning() && i < 100; i++ {
		time.Sleep(5 * time.Millisecond)
	}
	ch, release2, err := s.Subscribe("mpegts")
	if err != nil {
		t.Fatal(err)
	}
	defer release2()
	close(finishOld)
	select {
	case chunk, ok := <-ch:
		if !ok || string(chunk) != "NEW" {
			t.Fatalf("got %q, open=%v", chunk, ok)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("no frame")
	}
	if s.ActiveViewers() != 1 || !s.IsRunning() {
		t.Fatalf("viewers=%d running=%v", s.ActiveViewers(), s.IsRunning())
	}
}
