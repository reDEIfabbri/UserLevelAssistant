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
    def __init__(self, key, upstream, models, out, limit, gap):
        self.key, self.upstream, self.models = key, upstream, models
        self.out, self.limit, self.gap = out, limit, gap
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
            if not reason and self.failures.get(model, 0) >= DOWN_AFTER:
                reason = "model unavailable"
            if reason:
                self.log(kind="refused", model=model, error=reason)
                return 503, json.dumps({"error": reason}).encode()

            body.pop("temperature", None)  # only for local models
            time.sleep(max(0.0, self.last + self.gap - time.monotonic()))
            self.sent += 1
            started = time.monotonic()
            status, answer, error = self.ask(body)
            self.last = time.monotonic()
            if self.key.encode() in answer:
                answer, status, error = b"", 502, "the key appeared in an answer"
                self.stopped = error
            self.failures[model] = 0 if status == 200 else self.failures.get(model, 0) + 1
            text = None
            if status == 200:
                message = json.loads(answer)["choices"][0]["message"]
                text = message.get("content") or ""
            self.log(kind="request", model=model, status=status, error=error, seconds=round(self.last - started, 1),
                     messages=body.get("messages"), answer=text)
            if status == 200 and time.monotonic() - arrived > ULAD_TIMEOUT:
                self.late[digest] = answer
            return status, answer or json.dumps({"error": error}).encode()

    def ask(self, body):
        req = urllib.request.Request(self.upstream, json.dumps(body).encode(), {
            "Content-Type": "application/json", "Authorization": "Bearer " + self.key})
        try:
            with self.opener.open(req, timeout=UPSTREAM_TIMEOUT) as r:
                answer = r.read(4 << 20)
            doc = json.loads(answer)
            if not doc.get("choices"):  # OpenRouter also reports errors with HTTP 200
                return 502, b"", str(doc.get("error", "no choices"))[:500]
            return 200, answer, ""
        except urllib.error.HTTPError as e:
            return e.code if e.code >= 400 else 502, b"", e.read(500).decode("utf-8", "replace")
        except (OSError, ValueError) as e:
            return 504, b"", str(e)[:500]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--model", action="append", required=True)
    ap.add_argument("--limit", type=int, default=40)
    ap.add_argument("--gap", type=float, default=4.0)
    ap.add_argument("--upstream", default="https://openrouter.ai/api/v1/chat/completions")
    args = ap.parse_args()
    if any(not m.endswith(":free") for m in args.model):
        sys.exit("only free models")
    key = sys.stdin.readline().strip()
    if len(key) < 8:
        sys.exit("no key on standard input")
    relay = Relay(key, args.upstream, args.model, args.out, args.limit, args.gap)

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
