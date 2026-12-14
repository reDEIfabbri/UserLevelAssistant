package tierc

import (
	"strings"
	"testing"
)

func TestProxyEnvOnlyAcceptsLoopbackHTTP(t *testing.T) {
	env := ProxyEnv("http://127.0.0.1:3142")
	if len(env) == 0 || !strings.Contains(strings.Join(env, " "), "https_proxy=http://127.0.0.1:3142") {
		t.Fatalf("loopback proxy rejected: %v", env)
	}
	for _, bad := range []string{"", "http://10.0.0.1:3142", "https://127.0.0.1:3142", "http://127.0.0.1", "http://u:p@127.0.0.1:3142", "http://evil.example:3142"} {
		if env := ProxyEnv(bad); env != nil {
			t.Errorf("ProxyEnv(%q) = %v, want nil", bad, env)
		}
	}
}

func TestSanitizeEnvDropsCallerProxyAndPreload(t *testing.T) {
	out := strings.Join(SanitizeEnv([]string{"http_proxy=http://evil:1", "LD_PRELOAD=/x.so", "ULA_TASK_DIR=/t"}), " ")
	if strings.Contains(out, "evil") || strings.Contains(out, "LD_PRELOAD") || !strings.Contains(out, "ULA_TASK_DIR=/t") {
		t.Fatalf("SanitizeEnv: %s", out)
	}
}
