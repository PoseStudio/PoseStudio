# Error reports (`https://www.posestudio.io/report` and `/errors`)

When something goes wrong in the desktop app — a crash, an error, a file that would not import, a
hang — and the user has agreed to it, the app sends a report (see
[`src/diagnostics/errorreporter.h`](../../src/diagnostics/errorreporter.h)). This folder is the
server's side:

| File | What it is |
|---|---|
| [`report.php`](report.php) | Receives a report at `/report`, verifies it, files it. |
| [`errors.php`](errors.php) | The developers' view at `/errors`: the problems, their reports, their status. HTML for a browser, JSON for tools. |
| [`schema.sql`](schema.sql) | The four tables. |
| [`send-test-report.ps1`](send-test-report.ps1) | Sends a correctly signed test report. |

The developer's reader — what an editor's assistant uses to list the open problems, read one and
mark it fixed — is [`tools/errors/errors.py`](../../tools/errors/errors.py).

## What the client sends

```
POST /report HTTP/1.1
Content-Type: application/json
User-Agent: PoseStudio/0.6.3
X-PoseStudio-Signature: <lowercase hex HMAC-SHA256 over the raw body, keyed with the ping's secret>

{"schema":1,"kind":"failure","category":"import.fbx","message":"The file holds no mesh.",
 "detail":"…","fingerprint":"3f9c0a1b22d4e6f8","ts":1798700000,"sent":1798700003,
 "session":"20261231-101500-4242","install":"c26adb1e-5641-4dc1-a95b-96984236253e",
 "stack":["PoseStudio+0x1a2b3c"],"during":["import.figure"],
 "app":{…},"system":{…},"memory":{…},"performance":{…},"scene":{…},"log":"…"}
```

- `kind` is `crash`, `error`, `failure`, `slow` (the interface stopped answering and came back) or
  `unclean` (a session that neither closed nor crashed).
- `fingerprint` is the client's hash of what the problem IS (kind, category, the message with its
  numbers taken out, the top of the stack). Reports with the same fingerprint are one problem.
- `install` is the install ping's random id. `app` and `system` are facts about the build and the
  computer (version, operating system, processor, memory, graphics card and driver, screens,
  locale); `scene` is counts only; `log` is the end of the session's log.
- The client takes file and folder names, the account's and the computer's names and e-mail
  addresses out of every text before it sends, and sends nothing until the user has said yes.
- Every response is `204 No Content`, whether or not the report was filed. The body may be up to
  64 KiB.

## Deploy

1. **Tables**: `mysql -u <user> -p <database> < schema.sql`
2. **Keys**: nothing new for receiving — `report.php` verifies with `POSESTUDIO_PING_KEY` and
   hashes addresses with `POSESTUDIO_IP_HASH_KEY`, both already in
   `../includes/posestudio_inc.php` for the ping ([`../ping/README.md`](../ping/README.md)).
3. **The viewer's token**: in the same include, define a long random string that is given to the
   developers and to nobody else — NOT the ping key, which is in every release executable:
   ```php
   define('POSESTUDIO_ERRORS_TOKEN', 'paste-a-long-random-string-here');   // openssl rand -hex 32
   ```
   Without it `/errors` answers 404.
4. **Handlers**: make `report.php` the script that serves `/report` and `errors.php` the one that
   serves `/errors` (as `ping.php` serves `/ping`). Both must be reached over HTTPS only.
5. **Authorization header**: if PHP runs as CGI / FastCGI behind Apache, the `Authorization`
   header may not reach it. Either pass it on (`CGIPassAuth On`, or
   `SetEnvIf Authorization "(.*)" HTTP_AUTHORIZATION=$1`) or rely on the
   `X-PoseStudio-Token` header, which `errors.php` reads too: `errors.py` sends the token in both
   headers by default (`errors.py list --token-header bearer` or `x` sends one alone).
6. **Proxy check**: as for the ping — `getUserIP()` must return the real client address.

## Test it

```powershell
.\send-test-report.ps1 -Key <the ping key>             # -> a new problem at /errors
.\send-test-report.ps1 -Key <the ping key>             # -> the same problem, 2 reports
.\send-test-report.ps1 -Key <the ping key> -Tamper     # -> nothing filed; a bad_signature row in error_rejects
```

Then, from the repository (the token in the environment, never on a command line that is logged):

```powershell
$env:POSESTUDIO_ERRORS_TOKEN = '<the token>'
python tools/errors/errors.py list
python tools/errors/errors.py show <fingerprint>
python tools/errors/errors.py mark <fingerprint> fixed --in 0.6.4 --note "what the cause was"
```

To send from a development build of the app, configure it with the ping key (it is the reports'
key too): `cmake -B build -DPOSESTUDIO_PING_KEY=<key>`. A build without a key sends nothing to
the real server; it can send to a server on the same computer — `tools/errors/mock_server.py` —
which is how the whole path is tested with no key at all (see `tools/README.md`).

## Troubleshooting

`define('POSESTUDIO_REPORT_DEBUG', true);` in the include makes `/report` say what it did:
`400 rejected: <reason>`, `200 accepted: report <id> in group <fingerprint>` or
`500 error: <message>` (a missing table: run `schema.sql`). Remove it afterwards.

Without it: `error_rejects` holds every request that was not filed with its reason, and the web
server's error log has the lines that start with `report:` and `errors:`.

| Reason (`error_rejects.reason`) | Trigger |
|---|---|
| `method`, `content_type`, `empty_body` | not a JSON POST: a browser, a crawler |
| `too_large` | a body over 64 KiB (the app cuts its log to stay under 60,000 bytes) |
| `no_key_configured` | the server has no `POSESTUDIO_PING_KEY` |
| `no_signature`, `bad_signature` | the header is missing, or the HMAC does not verify |
| `bad_json`, `bad_field:<name>` | not the documented shape |
| `stale_sent`, `stale_ts` | the client's clock is more than 6 h off, or the event is older than 21 days |
| `install_rate_limit`, `ip_rate_limit` | more than 60 reports a day from one install, 300 from one address |
| `viewer_auth` | a wrong token at `/errors` (twenty an hour and the address is refused) |

## How reports are kept

- **A problem** (`error_groups`) is permanent: its message as first reported, how many reports
  and installs, its first and last version, and the developers' status — `open`, `fixed` (with
  the version the fix is in) or `ignored` — and note.
- **A regression**: a report for a problem marked `fixed`, from a version at or after `fixed_in`,
  sets it back to `open` and flags it ("came back after its fix"). So mark a problem fixed with
  the version that will carry the fix, and reports from older versions leave it fixed.
- **The reports themselves** (`error_reports`): a problem keeps its newest 50; all are deleted
  after 180 days (`REPORT_KEEP_PER_GROUP`, `REPORT_KEEP_DAYS` in `report.php`; the purge runs
  with about one report in forty).
- **Rotating the ping key** also retires old builds' reports: they are rejected from then on.

## Privacy

What these tables hold, and the rules they are kept by. (A maintainer's reading of what
data-protection law asks, not legal advice.)

- **Sent only with consent.** The app asks once, the first time it has something to send, showing
  the report; the answer is a switch in Preferences → General from then on. A user who says no
  sends nothing, and the reports that were waiting on their computer are deleted.
- **What is in a report**: the error; facts about the build and the computer (operating system,
  processor, memory, graphics card and driver, screen sizes, locale); counts of what the scene
  held; timings; the end of the session's log. **What is not**: file or folder names, the
  account's or the computer's name, e-mail addresses (taken out by the app, and again here), the
  scene itself, a memory dump, the user's address (only a daily-rotating keyed hash is stored,
  for the quotas).
- **The install id** is a random number made by the app, the same one the install ping uses. It
  ties a copy of PoseStudio's reports together; it is tied to no name, account or address.
- **Retention**: 180 days for reports, 30 for rejected requests.
- **Deletion on request**: a user who wants their reports deleted sends the install id shown on
  the app's Preferences → General page; `/errors` → Counts → *Delete one install's reports* (or
  `errors.py forget <id>`) removes every report of that install.
- **Who can read them**: whoever holds `POSESTUDIO_ERRORS_TOKEN`. Keep it to the developers;
  change it when someone leaves (signed-in browsers are signed out by the change).
- **The controller** is PoseFoundation LLC; requests go to `community@posestudio.org`. The user
  manual's *Privacy and Updates* page says all of this to the user — keep the two in step.
