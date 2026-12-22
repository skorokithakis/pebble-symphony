#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""A local stand-in for the Symphony API, with invented tickets.

For emulator tests and store screenshots only; it is not part of the app. The app only
talks HTTPS, so this creates a throwaway certificate, and a replacement `certifi` module
that makes an emulator started with the printed environment variable trust it.

POST /mock/scenario/NAME switches between: default, reordered, many, empty, error.
POST /mock/reply/ID adds a new agent reply to a ticket.

Replies and actions work (SYM-15 asks questions, SYM-7 one with 30 options), and are printed as they arrive. Two more scenarios apply to them:
refuse answers 409, and lost stores a reply but answers 500, as if the answer had been lost;
slow takes eight seconds to store a reply.
"""

import argparse
import json
import ssl
import subprocess
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

TOKEN = "mock-token"

Ticket = dict[str, str | bool]


def ticket(number: int, title: str, state: str, minute: int, unread: bool = False) -> Ticket:
    return {
        "id": f"SYM-{number}",
        "title": title,
        "state": state,
        "state_changed_at": f"2026-11-25T09:{minute:02}:12.345678+00:00",
        "unread": unread,
    }


TICKETS = [
    ticket(12, "Add a dry run flag to the importer", "Needs Input", 41, unread=True),
    ticket(9, "Fix the timezone of weekly reports", "QA", 30),
    ticket(15, "Cache product images", "Needs Input", 12, unread=True),
    ticket(7, "Upgrade the payment library and remove the old checkout flow", "Needs Input", 5),
    ticket(16, "Write release notes for 2.4", "In Progress", 50),
    ticket(14, "Speed up the search page", "In Progress", 20),
    ticket(3, "Rename the settings screen", "Done", 1),
]

def comment(number: int, body: str, kind: str | None = "final") -> dict[str, object]:
    author = "human" if kind is None else "agent"
    footer = "" if kind is None else f"\n\n*Symphony · {kind}*"
    return {
        "id": f"c-{number}",
        "author": author,
        "kind": kind,
        "body": body + footer,
        "questions": [],
        "files": [],
        "created_at": f"2026-11-25T09:{number:02}:12.345678+00:00",
    }


LONG_REPLY = """## Importer dry run

I added **--dry-run** to the importer → nothing is written, and the summary lists what *would* change.

| File | Change |
|------|--------|
| `importer.py` | new flag |
| `test_importer.py` | 3 tests |

```python
if not arguments.dry_run:
    database.commit()
```

""" + "\n\n".join(
    f"Step {step}: checked batch {step} of the sample data and compared the totals with the "
    "earlier run. They match, so this part behaves as before." for step in range(1, 25)
) + """

![screenshot](/api/v1/tickets/SYM-12/files/summary.png)

> [!QUESTION] Should the summary also list skipped rows?
> - **Yes (recommended)**: they explain the totals.
> - No

That is the last line of the reply."""

def card(kind: str, question: str, *options: tuple[str, str]) -> dict[str, object]:
    return {
        "kind": kind,
        "question": question,
        "options": [
            {"label": label, "detail": detail, "recommended": index == 0}
            for index, (label, detail) in enumerate(options)
        ],
    }


QUESTION = card(
    "choose-one",
    "Should the summary also list skipped rows?",
    ("Yes", "they explain the totals."),
    ("No", ""),
)

CARDS = [
    card(
        "choose-one",
        "Which storage should the cache use, given that the importer runs on two machines "
        "and both of them must see the same entries after a restart?",
        ("Redis", "survives a restart, and both machines can share one instance of it."),
        ("In-memory", "simplest, but each machine would have its own copy."),
        ("No cache", "slowest, and always current."),
    ),
    card("choose-many", "Which should I remove?", ("The retry loop", "it hides real failures."),
         ("The cron shim", "")),
    card("free-text", "What should the new table be called?"),
]

def callout(entry: dict[str, object]) -> str:
    return f"> [!QUESTION] {entry['question']}\n" + "\n".join(
        f"> - **{option['label']}**: {option['detail']}" for option in entry["options"]
    )


# More options than the watch lists on a question's screen.
BIG_CARD = card(
    "choose-one",
    "Which region should the backups go to?",
    *((f"Region {number}", f"data centre number {number}.") for number in range(1, 31)),
)

CARDS_REPLY = "Three things to decide before I go on.\n\n" + "\n\n".join(map(callout, CARDS))

# Comments of each ticket, oldest first. Tickets that are not here have none.
COMMENTS: dict[str, list[dict[str, object]]] = {
    "SYM-12": [
        comment(1, "Workspace ready.", "workspace"),
        comment(2, "I have started reading the importer."),
        comment(3, "Please also cover the CSV path.", None),
        {**comment(4, LONG_REPLY), "questions": [QUESTION]},
        comment(5, "The daemon will not read the last comment.", "ignored"),
    ],
    "SYM-15": [{**comment(1, CARDS_REPLY), "questions": CARDS}],
    "SYM-7": [{**comment(1, callout(BIG_CARD)), "questions": [BIG_CARD]}],
    "SYM-9": [comment(n, f"Note number {n} about the weekly report.", None) for n in range(1, 56)],
}

SCENARIOS = {
    "default": TICKETS,
    # A new ticket arrives at the top, which shifts every row below it.
    "reordered": [ticket(17, "Rotate the backup keys", "Needs Input", 59, unread=True), *TICKETS],
    # More than one page of the watch's list.
    "many": [ticket(100 + n, f"Invented task {n}", "In Progress", n % 60) for n in range(230)],
    "empty": [],
    "error": TICKETS,
    "refuse": TICKETS,
    "lost": TICKETS,
    "slow": TICKETS,
}

ALLOWED_ACTIONS = {
    "Needs Input": ["qa", "done", "park", "reply"],
    "QA": ["needs_input", "done", "park", "reply"],
    "In Progress": ["stop"],
    "Done": ["reopen"],
    "Parked": ["reopen"],
}

NEW_STATES = {"done": "Done", "park": "Parked", "qa": "QA", "stop": "Needs Input"}

# Replies already stored, by ticket and idempotency key.
STORED: dict[tuple[str, str], dict[str, object]] = {}


class Handler(BaseHTTPRequestHandler):
    scenario = "default"

    def reply(self, status: int, body: dict[str, object]) -> None:
        content = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(content)))
        self.end_headers()
        self.wfile.write(content)

    def ticket_detail(self, ticket_id: str) -> None:
        found = [t for t in SCENARIOS[Handler.scenario] if t["id"] == ticket_id]
        if not found:
            self.reply(404, {"error": "No such ticket.", "hint": "List the tickets."})
            return
        self.reply(200, {
            **found[0],
            "allowed_actions": ALLOWED_ACTIONS[str(found[0]["state"])],
            "description": f"{found[0]['title']}. Keep the change small.",
            "created_at": "2026-11-25T09:00:00+00:00",
            "files": [],
            "comments": COMMENTS.get(ticket_id, []),
        })

    def do_OPTIONS(self) -> None:
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST")
        self.send_header("Access-Control-Allow-Headers", "Authorization, Content-Type")
        self.end_headers()

    def write_to_ticket(self, ticket_id: str, kind: str, body: dict[str, str]) -> None:
        found = [t for t in TICKETS if t["id"] == ticket_id]
        if not found:
            self.reply(404, {"error": "No such ticket.", "hint": "List the tickets."})
            return
        state = str(found[0]["state"])
        allowed = ALLOWED_ACTIONS[state]
        print(f"{ticket_id} {kind} {json.dumps(body)}", flush=True)
        key = (ticket_id, body.get("idempotency_key", ""))
        if kind == "comments" and key in STORED:
            self.reply(200, STORED[key])
        elif Handler.scenario == "refuse" or (
            "reply" if kind == "comments" else body["action"]
        ) not in allowed:
            self.reply(409, {"error": "Not allowed now.", "hint": f"Allowed: {allowed}."})
        elif kind == "comments":
            if Handler.scenario == "slow":
                time.sleep(8)
            comments = COMMENTS.setdefault(ticket_id, [])
            stored = comment(len(comments) + 1, body["body"], None)
            comments.append(stored)
            STORED[key] = stored
            if Handler.scenario == "lost":
                self.reply(500, {"error": "Lost.", "hint": "Retry."})
            else:
                self.reply(201, stored)
        else:
            found[0]["state"] = NEW_STATES[body["action"]]
            self.reply(200, {})

    def do_POST(self) -> None:
        parts = self.path.split("/")
        if self.path.startswith("/api/v1/tickets/") and parts[-1] in ("comments", "actions"):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            if self.headers["Authorization"] != f"Bearer {TOKEN}":
                self.reply(401, {"error": "Wrong token.", "hint": f"Use {TOKEN}."})
            else:
                self.write_to_ticket(parts[-2], parts[-1], body)
            return
        if self.path.endswith("/seen"):
            self.reply(200, {})
            return
        if self.path.startswith("/mock/reply/"):
            comments = COMMENTS.setdefault(self.path.removeprefix("/mock/reply/"), [])
            number = len(comments) + 1
            comments.append(comment(number, f"New reply number {number}: the tests pass."))
            self.reply(200, {"comments": len(comments)})
            return
        name = self.path.removeprefix("/mock/scenario/")
        if name not in SCENARIOS:
            self.reply(404, {"error": "Unknown path.", "hint": "See the script's help."})
            return
        Handler.scenario = name
        self.reply(200, {"scenario": name})

    def do_GET(self) -> None:
        url = urlsplit(self.path)
        if self.headers["Authorization"] != f"Bearer {TOKEN}":
            self.reply(401, {"error": "Wrong token.", "hint": f"Use {TOKEN}."})
        elif Handler.scenario == "error":
            self.reply(500, {"error": "The mock server is set to fail.", "hint": "Switch scenario."})
        elif url.path.startswith("/api/v1/tickets/"):
            self.ticket_detail(url.path.removeprefix("/api/v1/tickets/"))
        elif url.path != "/api/v1/tickets":
            self.reply(404, {"error": "Unknown path.", "hint": "Only tickets exist."})
        else:
            state = parse_qs(url.query).get("state", [None])[0]
            tickets = [t for t in SCENARIOS[Handler.scenario] if state in (None, t["state"])]
            self.reply(200, {"tickets": tickets})


def create_certificate(directory: Path) -> tuple[Path, Path]:
    directory.mkdir(parents=True, exist_ok=True)
    certificate = directory / "certificate.pem"
    key = directory / "key.pem"
    if not certificate.exists():
        subprocess.run(
            [
                "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "30",
                "-subj", "/CN=localhost",
                "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1",
                "-addext", "keyUsage=digitalSignature,keyEncipherment,keyCertSign",
                "-keyout", str(key), "-out", str(certificate),
            ],
            check=True,
            capture_output=True,
        )
    package = directory / "python" / "certifi"
    package.mkdir(parents=True, exist_ok=True)
    (package / "__init__.py").write_text(f"def where() -> str:\n    return {str(certificate)!r}\n")
    return certificate, key


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8443)
    parser.add_argument("--directory", type=Path, default=Path("/tmp/mock-symphony"))
    arguments = parser.parse_args()

    certificate, key = create_certificate(arguments.directory.resolve())
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certificate, key)
    server = ThreadingHTTPServer(("127.0.0.1", arguments.port), Handler)
    server.socket = context.wrap_socket(server.socket, server_side=True)

    print(f"Symphony URL: https://localhost:{arguments.port}")
    print(f"API token: {TOKEN}")
    print("Start the emulator with:")
    print(f"  export PYTHONPATH={certificate.parent / 'python'}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
