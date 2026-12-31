#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""The developer's reader of PoseStudio's error reports — the problems users' copies have met,
from the project's server, in a terminal (which is where an editor's assistant reads them).

    python tools/errors/errors.py list                      the open problems, the latest first
    python tools/errors/errors.py list --kind crash --sort reports
    python tools/errors/errors.py show <fingerprint>        one problem: message, stack, computer, log
    python tools/errors/errors.py show <fingerprint> --map build/Release/PoseStudio.map
    python tools/errors/errors.py report <id>               one report, whole (JSON)
    python tools/errors/errors.py mark <fingerprint> fixed --in 0.6.4 --note "the cause, the commit"
    python tools/errors/errors.py mark <fingerprint> ignored --note "a driver's own fault"
    python tools/errors/errors.py stats
    python tools/errors/errors.py forget <install id>       a user asked for their reports to be deleted
    python tools/errors/errors.py delete <fingerprint>      a problem and its reports, for good

THE WORKING LOOP: `list` → `show` the one to fix → fix it → `mark … fixed --in <the version that
will carry the fix>`. A report of the same problem from that version or a later one reopens it
(the list then says "again").

ACCESS: the server's token in the environment — POSESTUDIO_ERRORS_TOKEN — never on the command
line (a shell's history keeps those); or --token-file <a file that holds it>. The address is
POSESTUDIO_ERRORS_URL (https://www.posestudio.io/errors). Against tools/errors/mock_server.py:
POSESTUDIO_ERRORS_URL=http://127.0.0.1:8766/errors and POSESTUDIO_ERRORS_TOKEN=test-token.

A CRASH'S STACK is modules and offsets (PoseStudio+0x1a2b3c): a release executable carries no
names. --map <PoseStudio.map> — the linker's map file of THAT build (a build writes one next to
the executable; a release's is kept with the release) — puts the function's name beside each
frame of PoseStudio's own.

What a report holds, and what it never holds, is docs/manual/privacy-updates.md; treat what you
read here accordingly: it is users' data, given to fix the application with.
Standard library only. `--json` on any reading command prints the server's answer as it came.
"""

import argparse
import bisect
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request

DEFAULT_URL = "https://www.posestudio.io/errors"


class Failure(Exception):
    pass


# ---- the server ---------------------------------------------------------------------------------

def token_of(args):
    if args.token_file:
        try:
            with open(args.token_file, "r", encoding="utf-8") as handle:
                return handle.read().strip()
        except OSError as error:
            raise Failure("The token file could not be read: %s" % error)
    token = os.environ.get("POSESTUDIO_ERRORS_TOKEN", "").strip()
    if not token:
        raise Failure("No token: set POSESTUDIO_ERRORS_TOKEN (the server's POSESTUDIO_ERRORS_TOKEN), or pass --token-file.")
    return token


def ask(args, query=None, form=None):
    """One request to the server's JSON face; the decoded answer."""
    url = (args.url or os.environ.get("POSESTUDIO_ERRORS_URL", "") or DEFAULT_URL).strip()
    parts = urllib.parse.urlparse(url)
    local = parts.hostname in ("127.0.0.1", "localhost", "::1")
    if parts.scheme != "https" and not local:
        raise Failure("The address must be https (the token travels with the request): %s" % url)
    fields = {"format": "json"}
    fields.update({key: value for key, value in (query or {}).items() if value not in (None, "")})
    request = urllib.request.Request(url + "?" + urllib.parse.urlencode(fields))
    token = token_of(args)
    # Both headers by default: a server that runs PHP as CGI / FastCGI may drop "Authorization"
    # before the page sees it, and the page reads whichever of the two arrives.
    if args.token_header in ("both", "x"):
        request.add_header("X-PoseStudio-Token", token)
    if args.token_header in ("both", "bearer"):
        request.add_header("Authorization", "Bearer " + token)
    request.add_header("User-Agent", "posestudio-errors-tool/1")
    request.add_header("Accept", "application/json")
    data = None
    if form is not None:
        data = urllib.parse.urlencode(form).encode("utf-8")
        request.add_header("Content-Type", "application/x-www-form-urlencoded")
    try:
        with urllib.request.urlopen(request, data=data, timeout=30) as response:
            body = response.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as error:
        body = error.read().decode("utf-8", "replace")
        try:
            message = json.loads(body).get("error", "")
        except ValueError:
            message = ""
        if error.code == 404 and not message:
            message = "the server has no such page (is POSESTUDIO_ERRORS_TOKEN defined there?)"
        raise Failure("The server answered HTTP %d: %s" % (error.code, message or body.strip()[:200]))
    except (urllib.error.URLError, OSError) as error:
        raise Failure("The server could not be reached: %s" % getattr(error, "reason", error))
    try:
        answer = json.loads(body)
    except ValueError:
        raise Failure("The server's answer is no JSON (is this the errors page?): %s" % body.strip()[:200])
    if not isinstance(answer, dict) or not answer.get("ok", False):
        raise Failure("The server said: %s" % (answer.get("error", "no") if isinstance(answer, dict) else answer))
    return answer


# ---- names for a crash's frames -----------------------------------------------------------------

class SymbolMap:
    """A linker's map file (MSVC's /MAP): which function an offset into the executable is in."""

    def __init__(self, path):
        self.module = module_name(os.path.basename(path))
        self.offsets = []
        self.names = []
        base = None
        entries = []
        pattern = re.compile(r"^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{8,16})\s")
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as handle:
                for line in handle:
                    if base is None:
                        match = re.search(r"Preferred load address is ([0-9a-fA-F]+)", line)
                        if match:
                            base = int(match.group(1), 16)
                        continue
                    match = pattern.match(line)
                    if match:
                        address = int(match.group(2), 16)
                        if address >= base:
                            entries.append((address - base, match.group(1)))
        except OSError as error:
            raise Failure("The map file could not be read: %s" % error)
        if base is None or not entries:
            raise Failure("%s is no linker map file (no 'Preferred load address', or no symbols)." % path)
        entries.sort()
        self.offsets = [offset for offset, _ in entries]
        self.names = [name for _, name in entries]

    def name_at(self, offset):
        index = bisect.bisect_right(self.offsets, offset) - 1
        if index < 0:
            return ""
        return "%s +0x%x" % (plain_name(self.names[index]), offset - self.offsets[index])


def module_name(text):
    """A module as the map and a frame both name it: posestudio for PoseStudio.exe and PoseStudio.map."""
    return os.path.splitext(text.strip())[0].lower()


def plain_name(decorated):
    """A decorated C++ name made readable enough to find the function: ns::Class::function."""
    if not decorated.startswith("?"):
        return decorated
    if "<lambda" in decorated:
        # A lambda's call operator: named after the function it was written in.
        match = re.search(r"\?\?(\w+)@((?:\w+@)*)@", decorated[2:])
        if match:
            scope = [part for part in match.group(2).split("@") if part]
            scope.reverse()
            return "::".join(scope + [match.group(1)]) + " (a lambda)"
        return decorated
    body = decorated[1:]
    special = ""
    if body.startswith("?0"):
        special, body = "(constructor)", body[2:]
    elif body.startswith("?1"):
        special, body = "(destructor)", body[2:]
    elif body.startswith("?"):
        return decorated  # an operator or a compiler's own helper: left as it is
    scope = body.split("@@", 1)[0]
    parts = [part for part in scope.split("@") if part and not part.startswith("?")]
    if not parts:
        return decorated
    parts.reverse()
    if special:
        parts.append(special)
    return "::".join(parts)


def frame_text(frame, symbols):
    if symbols is None:
        return frame
    match = re.match(r"^(.+?)\+0x([0-9a-fA-F]+)\Z", frame)
    if not match or module_name(match.group(1)) != symbols.module:
        return frame
    name = symbols.name_at(int(match.group(2), 16))
    return "%-28s %s" % (frame, name) if name else frame


# ---- printing -----------------------------------------------------------------------------------

def short(text, width):
    text = " ".join(str(text).split())
    return text if len(text) <= width else text[: width - 1] + "…"


def print_groups(answer):
    groups = answer.get("groups", [])
    if not groups:
        print("No problems match.")
        return
    print("%-16s  %-8s %-22s %5s %5s  %-15s %-16s %s" % ("fingerprint", "kind", "where", "rep.", "inst.", "versions", "last seen (UTC)", "what"))
    for group in groups:
        versions = group["first_version"] if group["first_version"] == group["last_version"] else "%s–%s" % (group["first_version"], group["last_version"])
        status = "" if group["status"] == "open" else " [%s%s]" % (group["status"], (" in " + group["fixed_in"]) if group.get("fixed_in") else "")
        again = " [again]" if group.get("regressed") else ""
        print("%-16s  %-8s %-22s %5d %5d  %-15s %-16s %s%s%s" % (
            group["fingerprint"], group["kind"], short(group["category"], 22), group["reports"], group["installs"],
            versions, str(group["last_seen"])[:16], short(group["message"], 90), status, again))
    total = answer.get("total", len(groups))
    if total > len(groups):
        print("… %d more (use --limit / --offset)." % (total - len(groups) - answer.get("offset", 0)))


def summary_of(report):
    """The computer and the session in a few lines."""
    lines = []
    app = report.get("app") or {}
    system = report.get("system") or {}
    gpu = system.get("gpu") or {}
    memory = report.get("memory") or {}
    lines.append("app      PoseStudio %s (%s), Qt %s, up %s s%s" % (
        app.get("version", "?"), app.get("kind", "?"), app.get("qt", "?"), app.get("uptime_s", "?"),
        ", reported by %s" % app["reported_by"] if app.get("reported_by") else ""))
    lines.append("system   %s, %s, %s threads, %s MB RAM, locale %s" % (
        system.get("os_version", system.get("os", "?")), system.get("cpu", "?"), system.get("threads", "?"),
        system.get("ram_mb", "?"), system.get("locale", "?")))
    if gpu:
        lines.append("graphics %s (%s), driver %s, Vulkan %s, %s MB, %sx MSAA" % (
            gpu.get("name", "?"), gpu.get("type", "?"), gpu.get("driver", "?"), gpu.get("vulkan", "?"),
            gpu.get("memory_mb", "?"), gpu.get("samples", "?")))
    if system.get("other_gpus"):
        lines.append("         also: %s" % ", ".join(str(name) for name in system["other_gpus"]))
    screens = system.get("screens") or []
    if screens:
        lines.append("screens  %s" % ", ".join("%sx%s @%s (x%s)" % (s.get("w"), s.get("h"), s.get("hz"), s.get("scale")) for s in screens))
    if memory:
        lines.append("memory   process %s MB (peak %s), system free %s MB" % (
            memory.get("process_mb", "?"), memory.get("process_peak_mb", "?"), memory.get("system_free_mb", "?")))
    scene = report.get("scene") or {}
    if scene:
        lines.append("scene    %s" % ", ".join("%s %s" % (value, key) for key, value in scene.items()))
    performance = report.get("performance") or {}
    frames = performance.get("frames") or {}
    if frames:
        lines.append("frames   %s drawn, mean %s ms, longest %s ms; over 33 ms: %s, over 100 ms: %s, over 1 s: %s" % (
            frames.get("count"), frames.get("mean_ms"), frames.get("max_ms"), frames.get("over_33ms", "?"),
            frames.get("over_100ms", "?"), frames.get("over_1s", "?")))
    operations = performance.get("operations") or []
    if operations:
        slowest = sorted(operations, key=lambda op: -float(op.get("max_ms", 0)))[:6]
        lines.append("slowest  %s" % ", ".join("%s %s ms (x%s)" % (op.get("name"), op.get("max_ms"), op.get("count")) for op in slowest))
    return lines


def print_problem(answer, args, symbols):
    group = answer["group"]
    status = group["status"] + ((" in " + group["fixed_in"]) if group.get("fixed_in") else "")
    print("%s  %s  %s  [%s]%s" % (group["fingerprint"], group["kind"], group["category"], status,
                                 "  CAME BACK after its fix" if group.get("regressed") else ""))
    print("  %d report(s) from %d install(s); first %s in %s, last %s in %s (UTC)" % (
        group["reports"], group["installs"], group["first_seen"], group["first_version"], group["last_seen"], group["last_version"]))
    for row in answer.get("versions", []):
        print("  version %s: %s report(s), %s install(s)" % (row.get("version"), row.get("reports"), row.get("installs")))
    if group.get("note"):
        print("  note: %s" % group["note"])
    print()
    print(group["message"])
    reports = answer.get("reports", [])
    if not reports:
        print("\n(Its reports have been deleted — they are kept 180 days; the counts remain.)")
        return
    for position, row in enumerate(reports):
        report = row.get("report") or {}
        print("\n--- report #%s, received %s, install %s ---" % (row["id"], row["received_at"], row["install"]))
        if report.get("message") and report["message"] != group["message"]:
            print(report["message"])
        if report.get("detail"):
            print("\ndetail:\n%s" % report["detail"])
        if report.get("during"):
            print("\nwhile: %s" % ", ".join(str(name) for name in report["during"]))
        if report.get("stack"):
            print("\nstack (innermost first):")
            for frame in report["stack"]:
                print("  " + frame_text(str(frame), symbols))
        print()
        for line in summary_of(report):
            print(line)
        # The log of the newest report only (they are long), unless asked.
        if report.get("log") and (position == 0 or args.all_logs):
            lines = str(report["log"]).splitlines()
            shown = lines if args.log_lines <= 0 else lines[-args.log_lines:]
            print("\nthe end of its session's log (%d of %d lines):" % (len(shown), len(lines)))
            for line in shown:
                print("  " + line)


# ---- the commands -------------------------------------------------------------------------------

def run(args):
    symbols = SymbolMap(args.map) if getattr(args, "map", None) else None
    if args.command == "list":
        answer = ask(args, {"status": args.status, "kind": args.kind, "version": args.version, "q": args.search,
                            "sort": args.sort, "limit": args.limit, "offset": args.offset})
        return print(json.dumps(answer, indent=2, ensure_ascii=False)) if args.json else print_groups(answer)
    if args.command == "show":
        answer = ask(args, {"fp": args.fingerprint, "reports": args.reports})
        return print(json.dumps(answer, indent=2, ensure_ascii=False)) if args.json else print_problem(answer, args, symbols)
    if args.command == "report":
        answer = ask(args, {"id": args.id})
        return print(json.dumps(answer["report"], indent=2, ensure_ascii=False))
    if args.command == "stats":
        answer = ask(args, {"view": "stats"})
        if args.json:
            return print(json.dumps(answer, indent=2, ensure_ascii=False))
        for title, key in (("Problems by status and kind", "by_status"), ("Reports by version", "by_version"),
                           ("Reports by day (UTC)", "by_day"), ("Requests not filed, 7 days", "rejected")):
            print(title + ":")
            rows = answer.get(key, [])
            if not rows:
                print("  nothing")
            for row in rows:
                print("  " + ", ".join("%s %s" % (name.replace("_", " "), value) for name, value in row.items()))
        return None
    if args.command == "mark":
        if args.fixed_in and args.status != "fixed":
            raise Failure("--in goes with 'fixed'.")
        if args.status == "fixed" and not args.fixed_in:
            raise Failure("Say which version carries the fix: mark %s fixed --in <version> (a report from it or later reopens the problem)." % args.fingerprint)
        form = {"action": "mark", "fp": args.fingerprint, "status": args.status, "fixed_in": args.fixed_in or ""}
        if args.note is not None:
            form["note"] = args.note
        ask(args, form=form)
        return print("%s is %s%s." % (args.fingerprint, args.status, (" in " + args.fixed_in) if args.fixed_in else ""))
    if args.command == "delete":
        answer = ask(args, form={"action": "delete", "fp": args.fingerprint})
        return print("Deleted the problem and %s report(s)." % answer.get("reports", 0))
    if args.command == "forget":
        answer = ask(args, form={"action": "forget", "install": args.install})
        return print("Deleted %s report(s) of install %s." % (answer.get("reports", 0), args.install))
    raise Failure("Unknown command.")


def main():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--url", default="", help="the errors page (default: POSESTUDIO_ERRORS_URL, else %s)" % DEFAULT_URL)
    common.add_argument("--token-file", default="", help="a file holding the token (default: POSESTUDIO_ERRORS_TOKEN)")
    common.add_argument("--token-header", choices=("both", "bearer", "x"), default="both",
                        help="send the token as Authorization: Bearer, as X-PoseStudio-Token, or as both (default)")
    common.add_argument("--json", action="store_true", help="print the server's answer as it came")

    parser = argparse.ArgumentParser(description="Read PoseStudio's error reports from the project's server.")
    commands = parser.add_subparsers(dest="command", required=True)

    one = commands.add_parser("list", parents=[common], help="the problems")
    one.add_argument("--status", default="open", choices=("open", "fixed", "ignored", "all"))
    one.add_argument("--kind", default="", choices=("", "crash", "error", "failure", "slow", "unclean"))
    one.add_argument("--version", default="", help="last seen in this version")
    one.add_argument("--search", default="", help="words in the message or the category")
    one.add_argument("--sort", default="recent", choices=("recent", "reports", "installs", "first"))
    one.add_argument("--limit", type=int, default=50)
    one.add_argument("--offset", type=int, default=0)

    one = commands.add_parser("show", parents=[common], help="one problem and its newest reports")
    one.add_argument("fingerprint")
    one.add_argument("--reports", type=int, default=3, help="how many of its newest reports (3)")
    one.add_argument("--log-lines", type=int, default=60, help="how much of the log's end (60; 0 = all)")
    one.add_argument("--all-logs", action="store_true", help="the log of every report shown, not the newest's alone")
    one.add_argument("--map", default="", help="the build's linker map file: names for a crash's frames")

    one = commands.add_parser("report", parents=[common], help="one report, whole")
    one.add_argument("id", type=int)

    commands.add_parser("stats", parents=[common], help="counts")

    one = commands.add_parser("mark", parents=[common], help="set a problem's status")
    one.add_argument("fingerprint")
    one.add_argument("status", choices=("open", "fixed", "ignored"))
    one.add_argument("--in", dest="fixed_in", default="", help="the version that carries the fix")
    one.add_argument("--note", default=None, help="the cause, the commit, what to watch for")

    one = commands.add_parser("delete", parents=[common], help="a problem and all its reports, for good")
    one.add_argument("fingerprint")

    one = commands.add_parser("forget", parents=[common], help="every report of one install (a deletion request)")
    one.add_argument("install")

    args = parser.parse_args()
    try:
        run(args)
    except Failure as failure:
        sys.stderr.write("errors.py: %s\n" % failure)
        return 1
    except BrokenPipeError:
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
