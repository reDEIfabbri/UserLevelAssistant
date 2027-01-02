#!/usr/bin/env python3
"""Relay between ulad and OpenRouter for the evaluation with real models.

The only part that knows the API key: it reads one line from standard input and
never writes it anywhere. Every request and answer goes to requests.jsonl.
Spec: plans/specs/04_system_and_deploy/model_evaluation.md
"""
import argparse
import hashlib
import http.server
import json
import os
import sys
import threading
import time
import urllib.error
import urllib.request

ULAD_TIMEOUT = 29  # ulad gives up after 30 seconds and sends the same request again
UPSTREAM_TIMEOUT = 110
DOWN_AFTER = 4  # failures in a row, then the model is not asked again


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None  # the key must not follow to another host


class Relay:
    def __init__(self, key, upstream, models, out, limit, gap, cooldown):
        self.key, self.upstream = key, upstream
        self.models = models  # name: its own limit, or None
        self.out, self.limit, self.gap, self.cooldown = out, limit, gap, cooldown
        self.used, self.answered = {}, set()
        self.busy = {}  # model: (HTTP 429 in a row, not asked again before this time)
        self.lock = threading.Lock()  # one request at a time
        self.sent, self.last, self.failures = 0, 0.0, {}
        self.late = {}  # answers that came after ulad had given up
        self.stopped = ""
        self.opener = urllib.request.build_opener(NoRedirect)

    def log(self, **entry):
        line = json.dumps(entry)
        if self.key in line:
            self.stopped = "the key appeared in a request or an answer"
            line = json.dumps({"kind": "stopped", "error": self.stopped})
        with open(os.path.join(self.out, "requests.jsonl"), "a") as f:
            f.write(line + "\n")

    def handle(self, raw, arrived):
        """Returns the HTTP status and the body for ulad."""
        digest = hashlib.sha256(raw).hexdigest()
        with self.lock:
            if digest in self.late:
                return 200, self.late.pop(digest)
            try:
                body = json.loads(raw)
                model = body["model"]
            except (ValueError, KeyError, TypeError):
                return 400, b'{"error":"invalid request"}'
            if model not in self.models:
                return 400, b'{"error":"model not in the plan"}'
            if self.key.encode() in raw:
                self.stopped = "the key appeared in a request or an answer"
            reason = self.stopped
            if not reason and self.sent >= self.limit:
                reason = "request limit of the run reached"
            if not reason and self.spent(model):
                reason = "request limit of this model reached"
            if not reason and self.failures.get(model, 0) >= DOWN_AFTER:
                reason = "model unavailable"
            busy_until = self.busy.get(model, (0, 0.0))[1]
            if not reason and time.time() < busy_until:
                self.log(kind="refused", model=model, error="model busy", busy_until=busy_until)
                return 503, b'{"error":"model busy"}'
            if reason:
                self.log(kind="refused", model=model, error=reason)
                return 503, json.dumps({"error": reason}).encode()

            body.pop("temperature", None)  # only for local models
            status, answer, error = self.send(model, body)
            if status == 429 and model in self.answered and self.sent < self.limit and not self.spent(model):
                # In the middle of a task: one more try, so that its steps are not lost.
                time.sleep(self.cooldown / 3)
                status, answer, error = self.send(model, body)
            if status == 200 and time.monotonic() - arrived > ULAD_TIMEOUT:
                self.late[digest] = answer
            # ulad would send the same request again at once after a 429.
            return 503 if status == 429 else status, answer or json.dumps({"error": error}).encode()

    def spent(self, model):
        own = self.models[model]
        return own is not None and self.used.get(model, 0) >= own

    def send(self, model, body):
        """Asks the model once and records it."""
        time.sleep(max(0.0, self.last + self.gap - time.monotonic()))
        self.sent += 1
        self.used[model] = self.used.get(model, 0) + 1
        started = time.monotonic()
        status, answer, error, retry_after = self.ask(body)
        self.last = time.monotonic()
        if self.key.encode() in answer:
            answer, status, error = b"", 502, "the key appeared in an answer"
            self.stopped = error
        entry = {}
        if status == 200:
            self.failures[model], self.busy[model] = 0, (0, 0.0)
            self.answered.add(model)
            entry["answer"] = json.loads(answer)["choices"][0]["message"].get("content") or ""
        elif status == 429:
            count = self.busy.get(model, (0, 0.0))[0] + 1
            wait = min(max(self.cooldown * 2 ** (count - 1), retry_after), 10 * self.cooldown)
            self.busy[model] = (count, time.time() + wait)
            entry["busy_until"] = self.busy[model][1]
        else:
            self.failures[model] = self.failures.get(model, 0) + 1
        self.log(kind="request", model=model, status=status, error=error, seconds=round(self.last - started, 1),
                 messages=body.get("messages"), **entry)
        return status, answer, error

    def ask(self, body):
        req = urllib.request.Request(self.upstream, json.dumps(body).encode(), {
            "Content-Type": "application/json", "Authorization": "Bearer " + self.key})
        try:
            with self.opener.open(req, timeout=UPSTREAM_TIMEOUT) as r:
                answer = r.read(4 << 20)
            doc = json.loads(answer)
            if not doc.get("choices"):  # OpenRouter also reports errors with HTTP 200
                error = doc.get("error")
                busy = isinstance(error, dict) and error.get("code") == 429
                return 429 if busy else 502, b"", str(error or "no choices")[:500], 0
            return 200, answer, "", 0
        except urllib.error.HTTPError as e:
            after = e.headers.get("Retry-After") or ""
            return e.code if e.code >= 400 else 502, b"", e.read(500).decode("utf-8", "replace"), int(after) if after.isdigit() else 0
        except (OSError, ValueError) as e:
            return 504, b"", str(e)[:500], 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--model", action="append", required=True, help="NAME or NAME=LIMIT (requests of this model)")
    ap.add_argument("--limit", type=int, default=40)
    ap.add_argument("--gap", type=float, default=4.0)
    ap.add_argument("--cooldown", type=float, default=60.0, help="seconds without requests after the first HTTP 429; doubles")
    ap.add_argument("--upstream", default="https://openrouter.ai/api/v1/chat/completions")
    args = ap.parse_args()
    models = {}
    for m in args.model:
        name, _, own = m.partition("=")
        models[name] = int(own) if own else None
    if any(not m.endswith(":free") for m in models):
        sys.exit("only free models")
    key = sys.stdin.readline().strip()
    if len(key) < 8:
        sys.exit("no key on standard input")
    relay = Relay(key, args.upstream, models, args.out, args.limit, args.gap, args.cooldown)

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            arrived = time.monotonic()
            raw = self.rfile.read(int(self.headers.get("Content-Length", "0")))
            if self.path != "/v1/chat/completions":
                self.send_error(404)
                return
            status, body = relay.handle(raw, arrived)
            try:
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            except OSError:
                pass  # ulad has given up

        def do_GET(self):
            """Answers when no request is on its way to a model any more."""
            with relay.lock:
                pass
            self.send_response(204)
            self.end_headers()

        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    open(os.path.join(args.out, "requests.jsonl"), "w").close()
    with open(os.path.join(args.out, "port.tmp"), "w") as f:
        f.write(str(server.server_address[1]))
    os.rename(os.path.join(args.out, "port.tmp"), os.path.join(args.out, "port"))
    server.serve_forever()


if __name__ == "__main__":
    main()
