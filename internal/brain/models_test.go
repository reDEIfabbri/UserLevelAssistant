package brain

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"testing"
	"time"
)

func TestOpenRouterKeepsFreeAndPaidModelsApart(t *testing.T) {
	for _, primary := range []string{"", "some/model", "some/model:free"} {
		models := ProviderModelBuckets("openrouter", primary)
		if len(models) < 2 {
			t.Errorf("%q has no fallback: %v", primary, models)
		}
		for _, m := range models {
			if strings.HasSuffix(m, ":free") != strings.HasSuffix(primary, ":free") {
				t.Errorf("%q falls back to %q", primary, m)
			}
		}
	}
}

type recordingTransport struct{ body map[string]any }

func (r *recordingTransport) RoundTrip(req *http.Request) (*http.Response, error) {
	r.body = nil
	_ = json.NewDecoder(req.Body).Decode(&r.body)
	w := httptest.NewRecorder()
	w.WriteHeader(http.StatusTeapot)
	return w.Result(), nil
}

func TestTemperatureOnlyForLocalModels(t *testing.T) {
	for base, want := range map[string]bool{"https://api.openai.com/v1": false, "https://openrouter.ai/api/v1": false, "http://127.0.0.1:11434/v1": true} {
		rt := &recordingTransport{}
		h, err := NewHTTPBrain(HTTPConfig{BaseURL: base, Model: "m", Client: &http.Client{Transport: rt}})
		if err != nil {
			t.Fatal(err)
		}
		_, _ = h.Decide(context.Background(), Request{})
		if _, got := rt.body["temperature"]; got != want || rt.body["model"] != "m" {
			t.Errorf("%s: %v", base, rt.body)
		}
	}
}

// TestBuiltInModelsExist compares the built-in models with OpenRouter's public
// list. It needs the network, so only the nightly workflow runs it. The list
// also has the models of Google and OpenAI; one that is missing there has
// usually been retired by its maker too.
func TestBuiltInModelsExist(t *testing.T) {
	if os.Getenv("ULA_ONLINE_TESTS") != "1" {
		t.Skip("set ULA_ONLINE_TESTS=1 to ask openrouter.ai")
	}
	resp, err := (&http.Client{Timeout: 30 * time.Second}).Get("https://openrouter.ai/api/v1/models")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	var list struct {
		Data []struct {
			ID      string `json:"id"`
			Expires string `json:"expiration_date"`
		} `json:"data"`
	}
	if err := json.NewDecoder(resp.Body).Decode(&list); err != nil || len(list.Data) == 0 {
		t.Fatalf("HTTP %d, %d models: %v", resp.StatusCode, len(list.Data), err)
	}
	expires := map[string]string{}
	for _, m := range list.Data {
		expires[m.ID] = m.Expires
	}
	check := func(id string) {
		if end, ok := expires[id]; !ok {
			t.Errorf("%s no longer exists", id)
		} else if end != "" {
			t.Errorf("%s ends on %s", id, end)
		}
	}
	for _, m := range append(ProviderModelBuckets("openrouter", ""), ProviderModelBuckets("openrouter", "~z-ai/glm-latest:free")...) {
		check(m)
	}
	for _, m := range ProviderModelBuckets("gemini", "") {
		check("google/" + m)
	}
	for _, m := range ProviderModelBuckets("openai", "") {
		check("openai/" + m)
	}
}
