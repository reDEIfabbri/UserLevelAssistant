package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"ula/internal/dlp"
	"ula/internal/replay"
	"ula/internal/webui"
)

func TestTemplateIsNeverMadeUpForARealModel(t *testing.T) {
	scrubber := dlp.NewScrubber()
	for _, backend := range []string{"http_api", "local_lan", "demo"} {
		state := t.TempDir()
		ws := filepath.Join(state, "workspace")
		rec, err := replay.NewRecorder(t.TempDir(), "t1", "goal", scrubber)
		if err != nil {
			t.Fatal(err)
		}
		d := &Daemon{cfg: DaemonConfig{StateDir: state, EtcRoot: "/etc"}, scrubber: scrubber, brainCfg: webui.BrainConfig{Backend: backend}}
		for name, want := range map[string]string{
			"my.tmpl":                 filepath.Join(ws, "my.tmpl"),
			"sub/my.tmpl":             filepath.Join(ws, "sub", "my.tmpl"),
			"../secrets.vault":        filepath.Join(ws, "secrets.vault"),
			"sub/../../../etc/shadow": filepath.Join(ws, "shadow"),
			"/home/ula/absolute.tmpl": "/home/ula/absolute.tmpl",
		} {
			got, err := d.prepareHelperArgs(rec, "ula-etc-patch", []string{"--target", "hosts", "--template", name})
			if err != nil || got[3] != want {
				t.Errorf("%s: %s resolved to %v, %v; want %s", backend, name, got, err, want)
			}
		}
		for _, name := range []string{"wifi_demo.tmpl", "grub_demo.tmpl"} {
			got, err := d.prepareHelperArgs(rec, "ula-etc-patch", []string{"--target", "hosts", "--template", name})
			if err != nil {
				t.Fatal(err)
			}
			_, statErr := os.Stat(got[3])
			if made := statErr == nil; made != (backend == "demo") {
				t.Errorf("%s: %s exists = %v at %s", backend, name, made, got[3])
			}
			if backend == "demo" && !strings.HasPrefix(got[3], rec.Dir()) {
				t.Errorf("demo template outside the task folder: %s", got[3])
			}
		}
	}
}
