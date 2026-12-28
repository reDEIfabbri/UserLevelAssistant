package stream

import (
	"bufio"
	"bytes"
	"context"
	"fmt"
	"io"
	"log"
	"net/http"
	"os"
	"os/exec"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

// Config controls on-demand virtual display capture via ffmpeg -f x11grab -draw_mouse 1.
type Config struct {
	Display      string
	DisplayFiles []string
	VideoSize    string
	Framerate    int
	FFmpegBin    string
	IdleGrace    time.Duration
	StartProc    func(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error)
}

type formatPipeline struct {
	format  string
	running bool
	run     uint64 // counts captures; an older pump must not touch newer viewers
	cancel  context.CancelFunc
	waitFn  func() error
	stopTmr *time.Timer
	subs    map[uint64]chan []byte
}

// Streamer tracks active viewers and runs per-format ffmpeg processes ONLY while viewers are connected.
type Streamer struct {
	cfg     Config
	viewers int64

	mu        sync.Mutex
	pipelines map[string]*formatPipeline
	nextID    uint64
}

// NewStreamer creates an idle Streamer (zero CPU until a viewer connects).
func NewStreamer(cfg Config) *Streamer {
	if cfg.Display == "" {
		cfg.Display = ":99"
	}
	if cfg.VideoSize == "" {
		cfg.VideoSize = "1280x720"
	}
	if cfg.Framerate <= 0 {
		cfg.Framerate = 25
	}
	if cfg.FFmpegBin == "" {
		cfg.FFmpegBin = "ffmpeg"
	}
	if cfg.IdleGrace <= 0 {
		cfg.IdleGrace = 1500 * time.Millisecond
	}
	if cfg.StartProc == nil {
		cfg.StartProc = defaultStartFFmpeg
	}
	return &Streamer{
		cfg:       cfg,
		pipelines: make(map[string]*formatPipeline),
	}
}

func normalizeFormat(format string) string {
	if format == "mjpeg" {
		return "mjpeg"
	}
	return "mpegts"
}

func (s *Streamer) resolveDisplay() string {
	for _, p := range s.cfg.DisplayFiles {
		if p == "" {
			continue
		}
		if data, err := os.ReadFile(p); err == nil {
			if disp := strings.TrimSpace(string(data)); disp != "" {
				return disp
			}
		}
	}
	if s.cfg.Display != "" {
		return s.cfg.Display
	}
	return ":99"
}

// BuildFFmpegArgs constructs the deterministic x11grab command always drawing the cursor (-draw_mouse 1).
func (s *Streamer) BuildFFmpegArgs(format string) []string {
	format = normalizeFormat(format)
	display := s.resolveDisplay()
	args := []string{
		"-hide_banner",
		"-loglevel", "warning",
		"-f", "x11grab",
		"-draw_mouse", "1",
		"-framerate", fmt.Sprintf("%d", s.cfg.Framerate),
		"-video_size", s.cfg.VideoSize,
		"-i", display,
	}
	switch format {
	case "mjpeg":
		args = append(args, "-f", "mpjpeg", "-q:v", "6", "-boundary_tag", "ulastream", "pipe:1")
	default:
		args = append(args, "-f", "mpegts", "-codec:v", "mpeg1video", "-b:v", "1500k", "-bf", "0", "-g", "15", "-mpegts_flags", "+resend_headers", "pipe:1")
	}
	return args
}

// ActiveViewers returns current connected viewer count across all formats.
func (s *Streamer) ActiveViewers() int {
	return int(atomic.LoadInt64(&s.viewers))
}

// IsRunning returns true if any format capture process is currently active.
func (s *Streamer) IsRunning() bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, p := range s.pipelines {
		if p.running {
			return true
		}
	}
	return false
}

// Subscribe registers a viewer for format ("mpegts" or "mjpeg"), spawning capture on 0->1 for that format.
func (s *Streamer) Subscribe(format string) (<-chan []byte, func(), error) {
	format = normalizeFormat(format)

	s.mu.Lock()
	defer s.mu.Unlock()

	p, ok := s.pipelines[format]
	if !ok {
		p = &formatPipeline{
			format: format,
			subs:   make(map[uint64]chan []byte),
		}
		s.pipelines[format] = p
	}

	if p.stopTmr != nil {
		p.stopTmr.Stop()
		p.stopTmr = nil
	}

	if !p.running {
		if err := s.startPipelineLocked(p); err != nil {
			return nil, nil, err
		}
	}

	s.nextID++
	id := s.nextID
	ch := make(chan []byte, 32)
	p.subs[id] = ch
	atomic.AddInt64(&s.viewers, 1)

	var once sync.Once
	release := func() {
		once.Do(func() {
			s.unsubscribe(format, id)
		})
	}
	return ch, release, nil
}

func (s *Streamer) unsubscribe(format string, id uint64) {
	s.mu.Lock()
	defer s.mu.Unlock()

	p, ok := s.pipelines[format]
	if !ok {
		return
	}
	if ch, exists := p.subs[id]; exists {
		delete(p.subs, id)
		close(ch)
		atomic.AddInt64(&s.viewers, -1)
	}
	if len(p.subs) == 0 && p.running {
		grace := s.cfg.IdleGrace
		p.stopTmr = time.AfterFunc(grace, func() {
			s.mu.Lock()
			defer s.mu.Unlock()
			if len(p.subs) == 0 && p.running {
				s.stopPipelineLocked(p)
			}
		})
	}
}

// StopNow immediately terminates all active capture processes.
func (s *Streamer) StopNow() {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, p := range s.pipelines {
		if p.stopTmr != nil {
			p.stopTmr.Stop()
			p.stopTmr = nil
		}
		s.stopPipelineLocked(p)
	}
}

func (s *Streamer) startPipelineLocked(p *formatPipeline) error {
	ctx, cancel := context.WithCancel(context.Background())
	args := s.BuildFFmpegArgs(p.format)
	rc, waitFn, err := s.cfg.StartProc(ctx, s.cfg.FFmpegBin, args)
	if err != nil {
		cancel()
		return err
	}
	p.cancel = cancel
	p.waitFn = waitFn
	p.running = true
	p.run++

	go s.pump(p, p.run, rc, waitFn)
	return nil
}

func (s *Streamer) stopPipelineLocked(p *formatPipeline) {
	if !p.running {
		return
	}
	if p.cancel != nil {
		p.cancel()
		p.cancel = nil
	}
	p.running = false
}

func (s *Streamer) pump(p *formatPipeline, run uint64, rc io.ReadCloser, waitFn func() error) {
	defer rc.Close()
	buf := make([]byte, 16*1024)
	for {
		n, err := rc.Read(buf)
		if n > 0 {
			chunk := make([]byte, n)
			copy(chunk, buf[:n])
			s.broadcast(p, run, chunk)
		}
		if err != nil {
			break
		}
	}
	if waitFn != nil {
		_ = waitFn()
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if p.run != run {
		return
	}
	p.running = false
	for id, ch := range p.subs {
		delete(p.subs, id)
		close(ch)
		atomic.AddInt64(&s.viewers, -1)
	}
}

func (s *Streamer) broadcast(p *formatPipeline, run uint64, chunk []byte) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if p.run != run {
		return
	}
	for _, ch := range p.subs {
		select {
		case ch <- chunk:
		default:
			// Drop stale frame chunk for slow viewer rather than blocking capture.
		}
	}
}

// ServeHTTP serves /stream.ts or /stream.mjpeg on demand.
func (s *Streamer) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	format := "mpegts"
	contentType := "video/mp2t"
	if r.URL.Path == "/stream.mjpeg" {
		format = "mjpeg"
		contentType = "multipart/x-mixed-replace; boundary=ulastream"
	}

	ch, release, err := s.Subscribe(format)
	if err != nil {
		http.Error(w, fmt.Sprintf("display stream unavailable on %s: %v", s.resolveDisplay(), err), http.StatusServiceUnavailable)
		return
	}
	defer release()

	var firstChunk []byte
	select {
	case <-r.Context().Done():
		return
	case chunk, ok := <-ch:
		if !ok || len(chunk) == 0 {
			http.Error(w, fmt.Sprintf("display stream unavailable on %s (no active X11 display)", s.resolveDisplay()), http.StatusServiceUnavailable)
			return
		}
		firstChunk = chunk
	}

	w.Header().Set("Content-Type", contentType)
	w.Header().Set("Cache-Control", "no-store, no-cache, must-revalidate")
	flusher, _ := w.(http.Flusher)

	bw := bufio.NewWriterSize(w, 32*1024)
	if _, err := bw.Write(firstChunk); err != nil {
		return
	}
	_ = bw.Flush()
	if flusher != nil {
		flusher.Flush()
	}

	for {
		select {
		case <-r.Context().Done():
			return
		case chunk, ok := <-ch:
			if !ok {
				return
			}
			if _, err := bw.Write(chunk); err != nil {
				return
			}
			_ = bw.Flush()
			if flusher != nil {
				flusher.Flush()
			}
		}
	}
}

func defaultStartFFmpeg(ctx context.Context, bin string, args []string) (io.ReadCloser, func() error, error) {
	cmd := exec.CommandContext(ctx, bin, args...)
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		return nil, nil, err
	}
	var errBuf bytes.Buffer
	cmd.Stderr = &limitedWriter{buf: &errBuf, max: 4096}
	if err := cmd.Start(); err != nil {
		return nil, nil, err
	}
	waitFn := func() error {
		wErr := cmd.Wait()
		if wErr != nil && ctx.Err() == nil {
			if msg := strings.TrimSpace(errBuf.String()); msg != "" {
				log.Printf("ffmpeg stream exited (%v): %s", wErr, msg)
			} else {
				log.Printf("ffmpeg stream exited: %v", wErr)
			}
		}
		return wErr
	}
	return stdout, waitFn, nil
}

type limitedWriter struct {
	buf *bytes.Buffer
	max int
}

func (l *limitedWriter) Write(p []byte) (int, error) {
	if l.buf.Len() < l.max {
		rem := l.max - l.buf.Len()
		if len(p) > rem {
			l.buf.Write(p[:rem])
		} else {
			l.buf.Write(p)
		}
	}
	return len(p), nil
}
