# System Specification: Using an AI Subscription

> **Scope**: How a person uses the AI subscription they already pay for with ULA: what each provider allows, and the login. **Status (T67):** proposal, nothing is built. The decisions for the operator are in section 7.

---

## 1. The rule

**ULA offers a login only if the provider's own published terms allow it for a program like ULA.** If the terms forbid it or are unclear, ULA does not offer it, and names the allowed way instead.

The person at risk is the user, not ULA: the provider suspends *their* account. Someone who loses access to their AI account, or to other services behind it, because of a button in ULA will not use ULA again, and will tell others.

**This document is about ULA's own loop**, in which ULA writes the prompt. The other direction, in which the provider's own app stays in charge and uses ULA as a plugin, is a different case under the same terms. It is the way for people who have only a subscription; see `ula_connect.md` (ULA Connect, a proposal of its own).

ULA is a *third-party agent loop*. It writes the prompt, reads the answer as a proposal, and carries the steps out itself. This matters, because the terms treat it differently from a person who starts the provider's own program.

## 2. What the providers allow

Read on 2027-01-02, from the providers' own pages. Blogs and forums contradict each other and were used only to find these pages. This is a careful reading, not legal advice.

| Subscription | In ULA | Why |
| :--- | :--- | :--- |
| **ChatGPT** Go, Plus, Pro, Business | **Yes**, with *Sign in with ChatGPT* | An official way for open-source and locally hosted apps, without prior approval |
| **Google AI** Pro, Ultra | **No login.** An API key, paid with the plan's monthly credits | The terms forbid the use of `agy` that ULA makes; the Ultra pilot is only for seven listed apps |
| **Claude** Pro, Max, Ultra, Team | **No login.** An API key; Max, Ultra and Team include monthly credits for it | Third-party developers may not route requests through plan logins |
| **OpenRouter** account | **Yes**, a login that creates an API key | An official way for any app; not a subscription, but the easiest start |

### 2.1 OpenAI

- [Sign in with ChatGPT](https://developers.openai.com/siwc/token-sharing-open-source) lets "open-source and locally hosted apps" use the user's ChatGPT plan for the Responses API. The app registers itself at the first login; there is no client secret and no application form.
- **"A paid or remotely hosted app"** has to apply with an [interest form](https://openai.com/form/sign-in-with-chatgpt-interest/) first. So this answer changes if ULA is ever sold or hosted.
- It is a preview and can change.
- The way ULA does it today, `codex` with a ChatGPT login, is not the recommended one. OpenAI writes about the Codex app server that local and open-source apps can continue to use its login, but should move to Sign in with ChatGPT, and that it ["has never been permitted for commercial or hosted services"](https://learn.chatgpt.com/docs/app-server.md). For scripts with `codex`, it [recommends an API key](https://learn.chatgpt.com/docs/auth.md).

### 2.2 Google

- The [Antigravity terms](https://antigravity.google/terms) permit `agy` in headless mode, also "as a tool or subagent from another harness". They forbid "repurposing the Antigravity harness to act as a raw model proxy for an external agent loop or inference backend". **The second is what ULA's `cli_bridge` does**: it uses `agy` only to get an answer for its own loop. The [FAQ](https://antigravity.google/docs/faq) repeats both. The consequence named there is suspension of Antigravity, not of the whole Google account.
- **The permitted way is not ruled out.** The same terms name "configuring it through supported customization and extension mechanisms (such as custom agents, MCP servers, ...)" as permitted. `agy` then decides by itself, and ULA offers it tools. Run as the operator, `agy` could pass by ULA's tiers and approvals with its own shell; run as a user of its own without rights, it cannot. That is ULA Connect, not `cli_bridge`.
- [Ultra in other apps](https://aistudio.google.com/docs/google-ai-plan-in-other-apps) is a pilot until 2027-01-09 for seven listed apps. Unlisted apps violate the terms. Open-source projects can [register their interest](https://aistudio.google.com/docs/google-ai-ultra-coding-agent-interest).
- [The plans include credits](https://aistudio.google.com/docs/google-ai-plans) for the Gemini API that work in "external applications": 10 USD a month with Pro, 40 or 100 USD with Ultra. Prepaid billing accounts must first buy a minimum, usually 5 USD. Family members and Workspace accounts do not get them.

### 2.3 Anthropic

- [Legal and compliance](https://code.claude.com/docs/en/legal-and-compliance): "Anthropic does not permit third-party developers to offer Claude.ai login into their own applications, or to route requests through Free, Pro, Max, or Ultra plan credentials on behalf of their users." Developers should use API keys.
- The same page says that this does not stop a user from signing in to the unmodified Claude Code themselves, and Anthropic's help center says that `claude -p` counts towards the plan. Whether a user may point ULA at their own `claude` is therefore **unclear**; that ULA may not *offer* it is clear. By the rule in section 1, unclear means no.
- It also allows an end user to sign in "to the unmodified Claude Code binary with their own Claude subscription, including where a platform hosts Claude Code", if the product accepts Anthropic's commercial terms, leaves the program and its login methods alone, and does not touch the login. This is what ULA Connect would use. It does not change the answer for ULA's own loop.
- [Monthly API credits](https://support.claude.com/en/articles/17154008-monthly-api-credits-for-max-ultra-and-team-plans): 100 USD with Max, 200 USD with Ultra, 20 or 100 USD per Team seat. They work with an ordinary API key. Pro has none, and a new plan can claim them after seven days.

### 2.4 Not checked far enough

GitHub offers a [Copilot SDK](https://docs.github.com/en/copilot/how-tos/copilot-sdk/auth/authenticate) with a login for other apps. It is a preview and needs GitHub's own runtime, and its license terms were not read. Other providers were not looked at.

## 3. What is wrong today

1. **The dashboard offers what the providers forbid.** The choices "Google AI Pro", "Claude Pro / Max" and "ChatGPT Plus / Pro" are presets for `cli_bridge`, without a warning. The first two can cost users their access.
2. **`ula auth login openai` and `ula auth login openrouter` cannot work.** Their built-in device-login addresses do not exist (HTTP 404). Google's exists, but needs a client secret, which ULA does not support. GitHub's gives no access to a model. So no built-in preset leads to a working model.
3. **There is no Claude provider.** A Claude user has to find out the address of the API on their own.
4. **Nobody would notice a change.** These rules changed several times in 2026.

## 4. Proposal

### 4.1 Stop offering what is not allowed (first, and soon)

- The dashboard and the documents no longer offer `agy`, `claude` or `codex` as subscriptions.
- `ulad` refuses `agy`, `claude` and `codex` as a `cli_bridge` program. A machine that is set up this way keeps its setting, and a task fails with the reason and the allowed way. **ULA never switches to another provider by itself here**: that could send data to, or cost money at, a provider nobody chose.
- `cli_bridge` stays for local programs such as `ollama`.
- Logins that were copied to `ulad`'s home directory stay where they are. The message says where, so that the operator can delete them.

### 4.2 API keys that are easy to set up

- A provider `anthropic`, with the vault secret `anthropic_api_key`. Claude's [OpenAI-compatible interface](https://platform.claude.com/docs/en/cli-sdks-libraries/libraries/openai-sdk) should work with the client that ULA has; Anthropic describes it as meant for testing, and it does not cache prompts. Measure first, and use the native API if the cost is much higher.
- A guide, "Use your AI subscription": for each plan one short path, including how to claim the monthly credits and to set a spending limit.

### 4.3 Login with OpenRouter

OpenRouter's [login](https://openrouter.ai/docs/guides/overview/auth/oauth.md) works for any app, also on a machine without a browser: it shows a code to paste. It gives an ordinary API key, which goes into the vault as `openrouter_api_key`. The user can set a limit and an end date in the browser; ULA suggests 10 USD and 90 days.

### 4.4 Login with ChatGPT

One command, `ula login chatgpt`, or **Continue with ChatGPT** in the dashboard. Details in section 5.

### 4.5 Remove the device login

`ula auth login` and `oauth_device` go away, unless a provider with a working device login is found. The renewal of tokens (T66) is reused for ChatGPT. The old command explains what to use instead.

### 4.6 Notice changes

- This table carries the date on which each provider was read. Before each release, a person reads the pages again; a release with a date older than 90 days is refused by a check.
- The nightly check of model names also checks that the login addresses still answer. It cannot check terms.

## 5. Login with ChatGPT in detail

### 5.1 Steps

1. `ulad` creates `state`, `nonce` and the PKCE verifier and returns the address to open. They stay in memory for 10 minutes and work once.
2. The user opens the address, signs in, names the app and agrees to **Use your ChatGPT plan**.
3. OpenAI sends the browser to `http://127.0.0.1:8420/auth/callback`, which is the dashboard's own port. Only the port may differ from one login to the next.
4. `ulad` checks `state`, exchanges the code, and checks the signature, issuer, audience, end and nonce of the ID token, and that the plan permission was granted.
5. The tokens go into the vault; account and client ID go into `oauth-sessions.json`. `ula` prints the account and how to end the login.

### 5.2 A machine without a browser

- **With an SSH tunnel to the dashboard** (`ssh -L 8420:127.0.0.1:8420`), which remote users have already, step 3 works unchanged.
- **Without one**, the browser shows an error page after the login, because nothing answers there. The user copies the address of that page and pastes it into `ula login chatgpt`. OpenAI's guide for remote machines describes another way, copying the saved login, so this one has to be tried first. Without the verifier in `ulad`, the pasted address is worthless to anyone else.

### 5.3 Security

| Risk | Rule |
| :--- | :--- |
| `UID ula` reads tokens | They exist only in `ulad` and the vault. `ula` and the browser never see them |
| `UID ula` reads the login address in the arguments of a process | The address contains no e-mail and no ID token. OpenAI's optional hints are left out; the price is one more click when logging in again |
| `UID ula` sends its own callback | Without the right `state` it is refused and does not end the login that is waiting |
| Another person's account is connected | `ula` and the dashboard show the account, and only an operator can start a login |
| The refresh token is used twice | One renewal at a time, as today. The new token is saved before the old one is dropped |
| A copied login | Rescue profiles already leave logins out (T63). Each machine makes its own login, with its own random host ID |
| Tokens in logs, the prompt history or exports | They are vault secrets, so the filter removes them; a test has to show it |

No new dependency: RSA signatures, JSON and streams are in Go's standard library.

### 5.4 Requests

The plan works only with the [Responses API](https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference), so this is a second request format next to the present one: `store: false`, `stream: true`, system text in `instructions`, no temperature. An answer counts only after `response.completed`. The models come from the account's own list.

| Answer | What ULA does |
| :--- | :--- |
| `subscription_sharing_usage_limit_exceeded` | Pauses the task and links to ChatGPT's usage page. The code does not say when the limit ends, so ULA does not guess a time |
| `subscription_sharing_user_not_eligible` | Fails the task with the reason. No retry |
| 503 | Waits and tries again a few times |
| The login was ended or has expired | Fails the task and names the command to log in |

**ULA never changes from the plan to a paid API key by itself.** Otherwise a full plan would become a bill.

### 5.5 What the user sees

- Before the login: eligible requests use their ChatGPT plan and its limits; Plus shares a five-hour limit with every other app and with Codex. A limit for ULA alone can be set in ChatGPT.
- Afterwards: "Using ChatGPT plan" next to the model, with a link **Manage usage**, as OpenAI's [interface rules](https://developers.openai.com/siwc/ui-ux-guidelines) ask.
- `ula logout chatgpt` ends the login at OpenAI as well, and says so if that could not be confirmed.
- ULA does not use the providers' logos or names as if they endorsed it.

## 6. Order and tests

1. **Section 4.1.** Tests: each refused program, and that no other provider is used instead.
2. **Section 4.2**, then **4.3**, then **4.4** with **4.5**. Each is a pull request of its own.
3. **Section 4.6.**

ChatGPT login: a fake provider covers wrong `state`, `nonce`, signature and audience, a declined permission, a used code, a lost connection during a renewal, and each error in 5.4. In the VM, `UID ula` must find no token in processes, files or logs. **Before it is released, a person with a real plan has to log in, run a task, reach or simulate the limit, stay logged in for more than an hour, and log out.** Automated tests cannot replace this, because the last login (T66) passed all of its tests against a fake provider, while the real addresses did not exist.

## 7. Decisions for the operator

1. **Stop offering `agy`, `claude` and `codex` (4.1)?** Recommended, and before anything else.
2. **Will ULA stay free and run on the user's own machine?** The ChatGPT login is allowed for this case. If ULA will be sold or hosted, apply to OpenAI before building it.
3. **Remove the device login (4.5)?** Recommended, because no built-in preset leads to a working model.
4. **Apply for Google's Ultra programme and ask Anthropic in writing?** Recommended, but only the operator can do it, in their own name. Nothing here waits for it.
