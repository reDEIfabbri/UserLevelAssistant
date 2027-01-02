package context

import (
	"os"
	"strings"
	"testing"
)

func TestDocumentedPromptIsTheRealOne(t *testing.T) {
	b, err := os.ReadFile("../../PROMPT_AND_CONTEXT.md")
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(b), "```text\n"+CoreSystemPrompt+"\n```") {
		t.Error("PROMPT_AND_CONTEXT.md does not contain CoreSystemPrompt word for word: copy it there")
	}
}
