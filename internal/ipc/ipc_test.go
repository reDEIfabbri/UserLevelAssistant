package ipc

import (
	"bufio"
	"context"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"ula/internal/docindex"
)

func TestDocProxyAllowlist(t *testing.T) {
	dir := t.TempDir()
	sock := filepath.Join(dir, "doc-proxy.sock")
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()

	p, err := StartDocProxy(ctx, sock)
	if err != nil {
		t.Fatalf("StartDocProxy failed: %v", err)
	}
	defer p.Close()

	// Allowed query
	conn, err := net.Dial("unix", sock)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = conn.Write([]byte("WIKI arch PipeWire TOC\n"))
	resp, _ := bufio.NewReader(conn).ReadString(0)
	_ = conn.Close()
	if !strings.Contains(resp, "OK host=wiki.archlinux.org") || !strings.Contains(resp, "PipeWire") {
		t.Fatalf("expected allowed arch PipeWire response, got:\n%s", resp)
	}

	// Disallowed host / source
	conn2, err := net.Dial("unix", sock)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = conn2.Write([]byte("WIKI evil.example.com secret TOC\n"))
	resp2, _ := bufio.NewReader(conn2).ReadString('\n')
	_ = conn2.Close()
	if !strings.HasPrefix(resp2, "ERR ") {
		t.Fatalf("expected ERR for blocked doc source, got: %q", resp2)
	}
}

func TestUnixPeerAuthPolicy(t *testing.T) {
	dir := t.TempDir()
	handler := http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = w.Write([]byte("OK"))
	})

	allowSock := filepath.Join(dir, "allow.sock")
	srvAllow, err := StartUnixHTTPWithAuth(allowSock, 0o660, PeerAuthPolicy{AllowSelf: true}, handler)
	if err != nil {
		t.Fatalf("StartUnixHTTPWithAuth allow failed: %v", err)
	}
	defer func() {
		ctx, cancel := context.WithTimeout(context.Background(), time.Second)
		defer cancel()
		_ = srvAllow.Close(ctx)
	}()

	resp, err := NewUnixClient(allowSock).Get("http://unix/ping")
	if err != nil {
		t.Fatalf("expected same-UID connection to succeed: %v", err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("expected 200 OK, got %d", resp.StatusCode)
	}

	if os.Geteuid() != 0 {
		denySock := filepath.Join(dir, "deny.sock")
		srvDeny, err := StartUnixHTTPWithAuth(denySock, 0o660, PeerAuthPolicy{
			AllowSelf:    false,
			AllowedUsers: []string{"nonexistent_ula_peer_9999"},
		}, handler)
		if err != nil {
			t.Fatalf("StartUnixHTTPWithAuth deny failed: %v", err)
		}
		defer func() {
			ctx, cancel := context.WithTimeout(context.Background(), time.Second)
			defer cancel()
			_ = srvDeny.Close(ctx)
		}()

		client := NewUnixClient(denySock)
		client.Timeout = time.Second
		if _, err := client.Get("http://unix/ping"); err == nil {
			t.Fatalf("expected connection with AllowSelf=false and non-matching UID/GID to be rejected")
		}
	}
}

// The proxy only has curated outlines and summaries; it must not answer
// for pages or sections it does not have.
func TestHandleDocQueryNeverInventsContent(t *testing.T) {
	cases := []struct {
		line, prefix, contains string
	}{
		{"WIKI arch PipeWire TOC", "OK ", "4 Troubleshooting"},
		{"WIKI arch pipewire 3", "OK ", `section="3 Configuration" cached=summary-only`},
		{"WIKI arch PipeWire troubleshooting", "OK ", `section="4 Troubleshooting"`},
		{"WIKI arch PipeWire Bluetooth", "ERR ", "sections: 1 Installation"},
		{"WIKI arch Network_configuration TOC", "ERR ", "available: networkmanager, pipewire"},
		{"WIKI gentoo Kernel TOC", "ERR ", "available: (none)"},
	}
	for _, c := range cases {
		got := HandleDocQuery(c.line)
		if !strings.HasPrefix(got, c.prefix) || !strings.Contains(got, c.contains) {
			t.Errorf("%s:\n got %q\nwant prefix %q containing %q", c.line, got, c.prefix, c.contains)
		}
	}
}

func TestDocProxyJSON(t *testing.T) {
	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "man", "man5"), 0o755); err != nil {
		t.Fatal(err)
	}
	page := ".TH X 5\n.SH NAME\nx \\- y\n.SH OPTIONS\n.TP\nkey\nholds hunter2-secret here\n"
	if err := os.WriteFile(filepath.Join(root, "man", "man5", "x.5"), []byte(page), 0o644); err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	sock := filepath.Join(root, "d.sock")
	p, err := StartDocProxyWithAuth(ctx, sock, PeerAuthPolicy{AllowSelf: true}, DocOptions{
		Engine: &docindex.Engine{ManRoots: []string{filepath.Join(root, "man")}},
		Scrub:  func(s string) string { return strings.ReplaceAll(s, "hunter2-secret", "[REDACTED]") },
	})
	if err != nil {
		t.Fatal(err)
	}
	defer p.Close()
	for _, c := range []struct{ req, prefix, contains string }{
		{`{"op":"man","topic":"x","match":"key"}`, "DOC 0\n[DOC man:x(5) L", "holds [REDACTED] here"},
		{`{"op":"man","topic":"absent"}`, "DOC 1\n", "no manual page absent"},
		{`{"op":"wiki","src":"arch","topic":"PipeWire"}`, "DOC 0\nOK host=wiki.archlinux.org", "Troubleshooting"},
		{`{"op":"wiki","src":"arch","topic":"Network configuration"}`, "DOC 1\n", "available: "},
		{`{"op":"wiki","src":"evil.example","topic":"x"}`, "DOC 3\nSECURITY_DENY", "allowlist"},
		{`{"op":"wiki","src":"arch","topic":"PipeWire","match":"x"}`, "DOC 4\n", "summaries only"},
		{`{"op":"wiki","src":"arch","topic":"hunter2-secret"}`, "DOC 3\nSECURITY_DENY", "protected value"},
		{`WIKI arch hunter2-secret TOC`, "ERR ", "protected value"},
		{`{broken`, "DOC 2\n", "malformed"},
	} {
		conn, err := net.Dial("unix", sock)
		if err != nil {
			t.Fatal(err)
		}
		_, _ = conn.Write([]byte(c.req + "\n"))
		data, _ := io.ReadAll(conn)
		_ = conn.Close()
		got := string(data)
		if !strings.HasPrefix(got, c.prefix) || !strings.Contains(got, c.contains) || strings.Contains(got, "hunter2") {
			t.Errorf("%s:\n got %q\nwant prefix %q containing %q", c.req, got, c.prefix, c.contains)
		}
	}
}
