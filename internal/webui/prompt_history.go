package webui

import "ula/internal/history"

// PromptsLeftOutHeader is set by ulad if a support bundle does not contain the
// prompt history although there is one.
const PromptsLeftOutHeader = "X-Ula-Prompts-Left-Out"

// PromptHistory is the answer of GET /v1/prompts on operator.sock. The Web API
// does not serve it.
type PromptHistory struct {
	Entries []history.Entry `json:"entries"`
	Broken  int             `json:"broken"` // lines that cannot be read
}
