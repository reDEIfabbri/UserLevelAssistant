package fetch

import (
	"context"
	"errors"
	"io"
	"log"
	"net"
	"net/http"
	"strconv"
	"strings"
	"sync"
	"time"
)

// hop-by-hop headers are never forwarded (RFC 9110 §7.6.1).
var hopHeaders = []string{
	"Connection", "Proxy-Connection", "Keep-Alive", "Proxy-Authenticate",
	"Proxy-Authorization", "Te", "Trailer", "Transfer-Encoding", "Upgrade",
}

// Proxy is the package-manager forward proxy. It only supports what apt and
// pacman (libcurl) need: GET/HEAD for http:// URLs and CONNECT for https.
type Proxy struct {
	pol       *Policy
	transport *http.Transport
	// Logf records every decision (destination only, never bodies).
	Logf func(format string, args ...any)
}

// NewProxy returns a proxy enforcing pol.
func NewProxy(pol *Policy) *Proxy {
	return &Proxy{
		pol: pol,
		transport: &http.Transport{
			Proxy:                 nil, // never chain through ulad's own environment proxy
			DialContext:           pol.DialContext,
			ForceAttemptHTTP2:     false,
			MaxIdleConns:          16,
			IdleConnTimeout:       60 * time.Second,
			ResponseHeaderTimeout: 60 * time.Second,
		},
		Logf: log.Printf,
	}
}

func (px *Proxy) logf(format string, args ...any) {
	if px.Logf != nil {
		px.Logf(format, args...)
	}
}

func (px *Proxy) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodConnect {
		px.handleConnect(w, r)
		return
	}
	if !r.URL.IsAbs() {
		http.Error(w, "ula fetch proxy: absolute URL required", http.StatusBadRequest)
		return
	}
	if r.Method != http.MethodGet && r.Method != http.MethodHead {
		px.logf("fetch-proxy DENY method=%s host=%s", r.Method, r.URL.Host)
		http.Error(w, "FETCH_DENY: only GET/HEAD (and CONNECT) are allowed", http.StatusForbidden)
		return
	}
	scheme, host, port, err := URLTarget(r.URL)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	if scheme != "http" {
		http.Error(w, "FETCH_DENY: use CONNECT for https", http.StatusBadRequest)
		return
	}
	dec, err := px.pol.Check(scheme, host, port, r.URL.String())
	if err != nil {
		px.logf("fetch-proxy DENY %s %s: %v", r.Method, host, err)
		http.Error(w, err.Error(), http.StatusForbidden)
		return
	}

	out, err := http.NewRequestWithContext(withDecision(r.Context(), dec), r.Method, r.URL.String(), nil)
	if err != nil {
		http.Error(w, err.Error(), http.StatusBadRequest)
		return
	}
	for k, vv := range r.Header {
		for _, v := range vv {
			out.Header.Add(k, v)
		}
	}
	for _, h := range hopHeaders {
		out.Header.Del(h)
	}
	resp, err := px.transport.RoundTrip(out)
	if err != nil {
		status := http.StatusBadGateway
		if errors.Is(err, ErrDenied) {
			status = http.StatusForbidden
		}
		px.logf("fetch-proxy ERROR %s %s: %v", r.Method, host, err)
		http.Error(w, err.Error(), status)
		return
	}
	defer resp.Body.Close()
	if resp.ContentLength > px.pol.cfg.MaxBytes {
		px.logf("fetch-proxy DENY %s %s: %d bytes > max_bytes", r.Method, host, resp.ContentLength)
		http.Error(w, "FETCH_DENY: response larger than [fetch] max_bytes", http.StatusForbidden)
		return
	}
	for _, h := range hopHeaders {
		resp.Header.Del(h)
	}
	for k, vv := range resp.Header {
		for _, v := range vv {
			w.Header().Add(k, v)
		}
	}
	w.WriteHeader(resp.StatusCode)
	n, _ := io.Copy(w, io.LimitReader(resp.Body, px.pol.cfg.MaxBytes))
	px.logf("fetch-proxy OK %s http://%s:%d%s status=%d bytes=%d", r.Method, host, port, r.URL.EscapedPath(), resp.StatusCode, n)
}

func (px *Proxy) handleConnect(w http.ResponseWriter, r *http.Request) {
	host, portStr, err := net.SplitHostPort(r.Host)
	if err != nil {
		http.Error(w, "CONNECT needs host:port", http.StatusBadRequest)
		return
	}
	port, err := strconv.Atoi(portStr)
	if err != nil {
		http.Error(w, "bad port", http.StatusBadRequest)
		return
	}
	dec, err := px.pol.Check("https", host, port, "https://"+r.Host+"/")
	if err != nil {
		px.logf("fetch-proxy DENY CONNECT %s: %v", r.Host, err)
		http.Error(w, err.Error(), http.StatusForbidden)
		return
	}
	ctx, cancel := context.WithTimeout(withDecision(r.Context(), dec), 15*time.Second)
	upstream, err := px.pol.DialContext(ctx, "tcp", net.JoinHostPort(host, portStr))
	cancel()
	if err != nil {
		status := http.StatusBadGateway
		if errors.Is(err, ErrDenied) {
			status = http.StatusForbidden
		}
		px.logf("fetch-proxy ERROR CONNECT %s: %v", r.Host, err)
		http.Error(w, err.Error(), status)
		return
	}
	hj, ok := w.(http.Hijacker)
	if !ok {
		upstream.Close()
		http.Error(w, "hijacking unsupported", http.StatusInternalServerError)
		return
	}
	client, buf, err := hj.Hijack()
	if err != nil {
		upstream.Close()
		return
	}
	_, _ = client.Write([]byte("HTTP/1.1 200 Connection Established\r\n\r\n"))

	var wg sync.WaitGroup
	var down int64
	wg.Add(2)
	go func() { // client -> upstream (requests; small)
		defer wg.Done()
		if buf != nil && buf.Reader.Buffered() > 0 {
			_, _ = io.CopyN(upstream, buf, int64(buf.Reader.Buffered()))
		}
		_, _ = io.Copy(upstream, client)
		closeWrite(upstream)
	}()
	go func() { // upstream -> client, capped at max_bytes
		defer wg.Done()
		down, _ = io.Copy(client, io.LimitReader(upstream, px.pol.cfg.MaxBytes))
		closeWrite(client)
	}()
	wg.Wait()
	upstream.Close()
	client.Close()
	px.logf("fetch-proxy OK CONNECT %s bytes=%d", r.Host, down)
}

func closeWrite(c net.Conn) {
	if tc, ok := c.(interface{ CloseWrite() error }); ok {
		_ = tc.CloseWrite()
	} else {
		_ = c.Close()
	}
}

// ListenAndServe serves the proxy on addr until ctx is done.
func (px *Proxy) ListenAndServe(ctx context.Context, addr string) (string, error) {
	if !strings.HasPrefix(addr, "127.") && !strings.HasPrefix(addr, "[::1]") && !strings.HasPrefix(addr, "localhost:") {
		return "", errors.New("fetch proxy must listen on loopback")
	}
	ln, err := net.Listen("tcp", addr)
	if err != nil {
		return "", err
	}
	srv := &http.Server{Handler: px, ReadHeaderTimeout: 10 * time.Second}
	go func() {
		<-ctx.Done()
		_ = srv.Close()
	}()
	go func() { _ = srv.Serve(ln) }()
	return ln.Addr().String(), nil
}
