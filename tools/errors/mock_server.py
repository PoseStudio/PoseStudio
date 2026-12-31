#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""A stand-in for the error-report server, on this computer: for testing the whole path with no
key, no PHP and no database.

It answers the two addresses the real server has (server/errors/ in this repository):

  POST /report   what the application sends: the signature is verified (HMAC-SHA256 over the raw
                 body, as report.php does), the fields that group a report are checked, and the
                 report is written to the output folder as <n>-<fingerprint>.json.
  GET/POST /errors   the developers' view's JSON face, as errors.php gives it (list, show, one
                 report, stats, mark, delete, forget) — so tools/errors/errors.py can be run
                 against it. No HTML.

A build of PoseStudio with no signing key sends reports ONLY to a server on this computer, and
signs them with the test key below — so this is how a development build is made to report:

    python tools/errors/mock_server.py --out D:/scratch/reports
    # in another shell:
    $env:POSESTUDIO_REPORT_URL = 'http://127.0.0.1:8766/report'
    $env:POSESTUDIO_REPORT_CONSENT = '1'          # (or answer the prompt)
    $env:POSESTUDIO_REPORT_TEST = 'failure'       # error | failure | critical | crash | throw | abort | hang
    build/Release/PoseStudio.exe
    # and to read what arrived as a developer would:
    $env:POSESTUDIO_ERRORS_URL = 'http://127.0.0.1:8766/errors'; $env:POSESTUDIO_ERRORS_TOKEN = 'test-token'
    python tools/errors/errors.py list

Options: --port (8766), --key (the test key), --token (test-token), --out <folder>,
--status <code> (answer every report with it: 500 makes the application keep its reports),
--fail-first <n> (answer the first n reports with 500, the rest as usual).
Standard library only.
"""

import argparse
import hashlib
import hmac
import json
import os
import re
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

TEST_KEY = "posestudio-test-key"  # ErrorReporter's kTestKey: what a keyless build signs with, to a local server only
MAX_BODY = 65536

FIELD_RULES = {
    "kind": r"^(crash|error|failure|slow|unclean)\Z",
    "category": r"^[A-Za-z0-9_.:-]{1,64}\Z",
    "fingerprint": r"^[0-9a-f]{16}\Z",
    "install": r"^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}\Z",
}


def now_text():
    return time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime())


class Store:
    """The reports received, grouped as the real server groups them. In memory (and on disk)."""

    def __init__(self, out_dir):
        self.lock = threading.Lock()
        self.out_dir = out_dir
        self.groups = {}   # fingerprint -> group
        self.reports = []  # newest last
        self.rejects = {}  # reason -> count
        self.received = 0

    def reject(self, reason):
        with self.lock:
            self.rejects[reason] = self.rejects.get(reason, 0) + 1

    def file(self, report):
        with self.lock:
            self.received += 1
            number = self.received
            fingerprint = report["fingerprint"]
            version = report.get("app", {}).get("version", "")
            system = report.get("system", {}) if isinstance(report.get("system"), dict) else {}
            gpu = system.get("gpu", {}) if isinstance(system.get("gpu"), dict) else {}
            group = self.groups.get(fingerprint)
            if group is None:
                group = {
                    "fingerprint": fingerprint, "kind": report["kind"], "category": report["category"],
                    "message": report["message"][:600], "first_seen": now_text(), "last_seen": now_text(),
                    "first_version": version, "last_version": version, "reports": 0, "installs": 0,
                    "status": "open", "fixed_in": "", "regressed": 0, "note": None, "_installs": set(),
                }
                self.groups[fingerprint] = group
            group["reports"] += 1
            group["last_seen"] = now_text()
            group["last_version"] = version
            group["_installs"].add(report["install"])
            group["installs"] = len(group["_installs"])
            if group["status"] == "fixed" and group["fixed_in"] and version_key(version) >= version_key(group["fixed_in"]):
                group["status"] = "open"
                group["regressed"] = 1
            row = {
                "id": number, "fingerprint": fingerprint, "received_at": now_text(),
                "event_at": time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(report.get("ts", 0))),
                "install": report["install"], "version": version, "kind": report["kind"],
                "os": (str(system.get("os", "")) + " " + str(system.get("os_version", ""))).strip(),
                "gpu": str(gpu.get("name", "")), "report": report,
            }
            self.reports.append(row)
            if self.out_dir:
                os.makedirs(self.out_dir, exist_ok=True)
                path = os.path.join(self.out_dir, "%04d-%s.json" % (number, fingerprint))
                with open(path, "w", encoding="utf-8") as handle:
                    json.dump(report, handle, indent=2, ensure_ascii=False)
            return number


def version_key(text):
    return tuple(int(part) for part in re.findall(r"\d+", text)[:3])


def public_group(group):
    return {key: value for key, value in group.items() if not key.startswith("_")}


class Handler(BaseHTTPRequestHandler):
    server_version = "PoseStudioMockErrors/1"

    def log_message(self, fmt, *args):  # quiet: the lines below say what matters
        pass

    def say(self, text):
        sys.stdout.write(text + "\n")
        sys.stdout.flush()

    def send_json(self, value, status=200):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def send_empty(self, status):
        self.send_response(status)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def read_body(self):
        length = int(self.headers.get("Content-Length", "0") or "0")
        return self.rfile.read(min(length, MAX_BODY + 1)) if length > 0 else b""

    def authorized(self):
        token = ""
        authorization = self.headers.get("Authorization", "")
        if authorization.lower().startswith("bearer "):
            token = authorization[7:].strip()
        token = token or self.headers.get("X-PoseStudio-Token", "").strip()
        return hmac.compare_digest(token, self.server.options.token)

    # ---- what the application sends -----------------------------------------------------------
    def receive_report(self):
        store = self.server.store
        options = self.server.options
        raw = self.read_body()

        def refuse(reason):
            store.reject(reason)
            self.say("[mock] REJECTED (%s)" % reason)
            self.send_empty(204)  # as the real server: a 204 either way

        if not self.headers.get("Content-Type", "").lower().startswith("application/json"):
            return refuse("content_type")
        if not raw:
            return refuse("empty_body")
        if len(raw) > MAX_BODY:
            return refuse("too_large")
        signature = self.headers.get("X-PoseStudio-Signature", "").strip().lower()
        if not re.match(r"^[0-9a-f]{64}\Z", signature):
            return refuse("no_signature")
        expected = hmac.new(options.key.encode("utf-8"), raw, hashlib.sha256).hexdigest()
        if not hmac.compare_digest(expected, signature):
            return refuse("bad_signature")
        try:
            report = json.loads(raw.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            return refuse("bad_json")
        if not isinstance(report, dict) or report.get("schema") != 1:
            return refuse("bad_field:schema")
        for field, pattern in FIELD_RULES.items():
            if not isinstance(report.get(field), str) or not re.match(pattern, report[field]):
                return refuse("bad_field:" + field)
        if not isinstance(report.get("message"), str) or not report["message"] or len(report["message"].encode("utf-8")) > 2400:
            return refuse("bad_field:message")
        app = report.get("app") if isinstance(report.get("app"), dict) else {}
        if not re.match(r"^\d{1,3}\.\d{1,3}\.\d{1,3}\Z", str(app.get("version", ""))):
            return refuse("bad_field:app.version")
        now = int(time.time())
        if not isinstance(report.get("sent"), int) or abs(report["sent"] - now) > 6 * 3600:
            return refuse("stale_sent")
        if not isinstance(report.get("ts"), int) or report["ts"] > now + 6 * 3600 or report["ts"] < now - 21 * 86400:
            return refuse("stale_ts")

        with store.lock:
            fail = options.fail_first > 0
            if fail:
                options.fail_first -= 1
        if fail or options.status >= 400:
            status = 500 if fail else options.status
            self.say("[mock] a %s report arrived, answered HTTP %d (as asked)" % (report["kind"], status))
            return self.send_empty(status)

        number = store.file(report)
        self.say("[mock] report %d: %s (%s) %s — %d bytes, fingerprint %s"
                 % (number, report["kind"], report["category"], report["message"][:90], len(raw), report["fingerprint"]))
        self.send_empty(options.status if options.status else 204)

    # ---- what a developer's tool asks ------------------------------------------------------------
    def view(self, query, form=None):
        store = self.server.store
        if not self.authorized():
            return self.send_json({"ok": False, "error": 'A token is needed: send "Authorization: Bearer <token>".'}, 401)
        get = lambda name, default="": (query.get(name, [default])[0])
        with store.lock:
            if form is not None:
                action = form.get("action", [""])[0]
                fingerprint = form.get("fp", [""])[0]
                if action == "mark":
                    group = store.groups.get(fingerprint)
                    status = form.get("status", [""])[0]
                    if group is None:
                        return self.send_json({"ok": False, "error": "No such problem: " + fingerprint}, 404)
                    if status not in ("open", "fixed", "ignored"):
                        return self.send_json({"ok": False, "error": "mark needs fp and status=open|fixed|ignored."}, 400)
                    group["status"] = status
                    group["fixed_in"] = form.get("fixed_in", [""])[0] if status == "fixed" else ""
                    group["regressed"] = 0
                    if "note" in form:
                        group["note"] = form["note"][0]
                    return self.send_json({"ok": True, "fingerprint": fingerprint, "status": status, "fixed_in": group["fixed_in"]})
                if action == "delete":
                    before = len(store.reports)
                    store.reports = [row for row in store.reports if row["fingerprint"] != fingerprint]
                    removed = 1 if store.groups.pop(fingerprint, None) else 0
                    return self.send_json({"ok": True, "reports": before - len(store.reports), "groups": removed})
                if action == "forget":
                    install = form.get("install", [""])[0].lower()
                    before = len(store.reports)
                    store.reports = [row for row in store.reports if row["install"] != install]
                    for group in store.groups.values():
                        group["_installs"].discard(install)
                        group["installs"] = len(group["_installs"])
                    return self.send_json({"ok": True, "reports": before - len(store.reports)})
                return self.send_json({"ok": False, "error": "Unknown action."}, 400)

            if get("id"):
                for row in store.reports:
                    if str(row["id"]) == get("id"):
                        return self.send_json({"ok": True, "report": row})
                return self.send_json({"ok": False, "error": "No such report."}, 404)
            if get("view") == "stats":
                by_status = {}
                for group in store.groups.values():
                    key = (group["status"], group["kind"])
                    entry = by_status.setdefault(key, {"status": key[0], "kind": key[1], "problems": 0, "reports": 0})
                    entry["problems"] += 1
                    entry["reports"] += group["reports"]
                by_version = {}
                for row in store.reports:
                    entry = by_version.setdefault(row["version"], {"version": row["version"], "reports": 0})
                    entry["reports"] += 1
                return self.send_json({
                    "ok": True, "by_status": list(by_status.values()), "by_version": list(by_version.values()),
                    "by_day": [{"day": now_text()[:10], "reports": len(store.reports)}],
                    "rejected": [{"reason": reason, "requests": count} for reason, count in store.rejects.items()],
                })
            if get("fp"):
                group = store.groups.get(get("fp"))
                if group is None:
                    return self.send_json({"ok": False, "error": "No such problem: " + get("fp")}, 404)
                count = max(1, min(50, int(get("reports", "5") or "5")))
                rows = [row for row in reversed(store.reports) if row["fingerprint"] == group["fingerprint"]][:count]
                return self.send_json({"ok": True, "group": public_group(group), "versions": [], "reports": rows})

            status = get("status", "open")
            groups = [public_group(group) for group in store.groups.values()
                      if (status not in ("open", "fixed", "ignored") or group["status"] == status)
                      and (not get("kind") or group["kind"] == get("kind"))
                      and (not get("version") or group["last_version"] == get("version"))
                      and (not get("q") or get("q").lower() in (group["message"] + " " + group["category"]).lower())]
            order = {"reports": lambda g: -g["reports"], "installs": lambda g: -g["installs"]}.get(get("sort"))
            groups.sort(key=order if order else (lambda g: g["last_seen"]), reverse=order is None)
            limit = max(1, min(500, int(get("limit", "50") or "50")))
            return self.send_json({"ok": True, "total": len(groups), "offset": 0, "groups": groups[:limit]})

    def do_POST(self):
        url = urlparse(self.path)
        if url.path.rstrip("/") == "/report":
            return self.receive_report()
        if url.path.rstrip("/") == "/errors":
            form = parse_qs(self.read_body().decode("utf-8", "replace"), keep_blank_values=True)
            return self.view(parse_qs(url.query), form)
        self.send_empty(404)

    def do_GET(self):
        url = urlparse(self.path)
        if url.path.rstrip("/") == "/errors":
            return self.view(parse_qs(url.query))
        if url.path.rstrip("/") == "/report":
            self.server.store.reject("method")
            return self.send_empty(204)
        self.send_empty(404)


def main():
    parser = argparse.ArgumentParser(description="A local stand-in for PoseStudio's error-report server.")
    parser.add_argument("--port", type=int, default=8766)
    parser.add_argument("--key", default=TEST_KEY, help="the signing key reports are verified with")
    parser.add_argument("--token", default="test-token", help="the token /errors asks for")
    parser.add_argument("--out", default="", help="a folder to write each report into")
    parser.add_argument("--status", type=int, default=0, help="answer every report with this HTTP status")
    parser.add_argument("--fail-first", type=int, default=0, help="answer the first N reports with 500")
    options = parser.parse_args()

    server = ThreadingHTTPServer(("127.0.0.1", options.port), Handler)
    server.options = options
    server.store = Store(options.out)
    print("[mock] listening on http://127.0.0.1:%d  (/report receives, /errors?format=json shows)" % options.port)
    sys.stdout.flush()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
