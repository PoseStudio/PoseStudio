<?php
// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * PoseStudio error reports — THE DEVELOPERS' VIEW. Served at https://www.posestudio.io/errors
 *
 * Shows what report.php has filed: the PROBLEMS (groups of reports that share a fingerprint),
 * most recent first, and for each the reports themselves — the message, the stack, the computer,
 * the end of the session's log. Two faces of the same pages:
 *
 *   - HTML, for a browser;
 *   - JSON (add format=json), for tools — tools/errors/errors.py in the PoseStudio repository
 *     reads it, which is how an editor's assistant lists the open problems, reads one, and marks
 *     it fixed once the fix is in.
 *
 * ACCESS: a token, POSESTUDIO_ERRORS_TOKEN, defined in ../includes/posestudio_inc.php (a long
 * random string; NOT the ping key, which is in every release executable). With no token
 * defined the page does not exist (404). A tool sends it as "Authorization: Bearer <token>" (or
 * X-PoseStudio-Token); a browser signs in once on the page's form and gets a cookie that holds
 * a keyed hash of the token, never the token. Twenty wrong tokens an hour from one address and
 * that address is refused for the rest of the hour.
 *
 * READING (GET):
 *   (nothing)            the problems. Filters: status=open|fixed|ignored|all (open), kind=…,
 *                        version=… (last seen in), q=… (in the message or the category),
 *                        sort=recent|reports|installs|first, limit=… (50, at most 500), offset=…
 *   fp=<fingerprint>     one problem with its newest reports (reports=… of them: 5, at most 50)
 *   id=<n>               one report, whole
 *   view=stats           counts: by status and kind, by version, by day over the last 30 days
 *
 * CHANGING (POST; from the browser with the form's csrf field):
 *   action=mark    fp, status=open|fixed|ignored, [fixed_in=<version>], [note=<text>]
 *   action=delete  fp                — a problem and all its reports, for good
 *   action=forget  install=<uuid>    — every report of one install (a user asked for their
 *                                      data to be deleted: the id is on the app's Preferences →
 *                                      General page)
 */
declare(strict_types=1);

ini_set('display_errors', '0');
ini_set('log_errors', '1');
mysqli_report(MYSQLI_REPORT_ERROR | MYSQLI_REPORT_STRICT);

$errorsInclude = __DIR__ . '/../includes/posestudio_inc.php';
if (!is_file($errorsInclude)) {
    $errorsInclude = '../includes/posestudio_inc.php';
}
include_once $errorsInclude;

const ERRORS_COOKIE        = 'posestudio_errors';
const ERRORS_COOKIE_DAYS   = 30;
const ERRORS_MAX_AUTH_FAILS = 20; // an hour, an address

header('Cache-Control: no-store');
header('X-Robots-Tag: noindex, nofollow');
header('X-Content-Type-Options: nosniff');
header('Referrer-Policy: no-referrer');
header("Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'");

$errorsToken = defined('POSESTUDIO_ERRORS_TOKEN') ? (string) POSESTUDIO_ERRORS_TOKEN : '';
if (strlen($errorsToken) < 16) {
    // Not set up (or a token too short to be one): there is no such page.
    http_response_code(404);
    exit;
}

$wantsJson = (($_GET['format'] ?? $_POST['format'] ?? '') === 'json');

function errorsDb(): mysqli {
    static $db = null;
    if ($db === null) {
        $db = dbConnect();
        $db->set_charset('utf8mb4');
        $db->query("SET time_zone = '+00:00'");
    }
    return $db;
}

/** Rows of a prepared query as arrays (no mysqlnd needed). */
function errorsRows(string $sql, string $types = '', array $params = []): array {
    $stmt = errorsDb()->prepare($sql);
    if ($types !== '') {
        $stmt->bind_param($types, ...$params);
    }
    $stmt->execute();
    $rows = [];
    $meta = $stmt->result_metadata();
    if ($meta) {
        $stmt->store_result(); // (long text columns: buffers sized to what is there)
        $row  = [];
        $refs = [];
        foreach ($meta->fetch_fields() as $field) {
            $row[$field->name] = null;
            $refs[] = &$row[$field->name];
        }
        $stmt->bind_result(...$refs);
        while ($stmt->fetch()) {
            $copy = [];
            foreach ($row as $name => $value) {
                $copy[$name] = $value;
            }
            $rows[] = $copy;
        }
        $meta->free();
    }
    $stmt->close();
    return $rows;
}

/** Runs a prepared statement that changes rows; returns how many. */
function errorsRun(string $sql, string $types = '', array $params = []): int {
    $stmt = errorsDb()->prepare($sql);
    if ($types !== '') {
        $stmt->bind_param($types, ...$params);
    }
    $stmt->execute();
    $changed = (int) $stmt->affected_rows;
    $stmt->close();
    return $changed;
}

/**
 * The first $most characters of a UTF-8 text. With the mbstring extension where the server has
 * it (a package of its own on many systems: php-mbstring), by a pattern where it has not; a
 * text that is no UTF-8 is cut by bytes.
 */
function errorsCut(string $text, int $most): string {
    if (function_exists('mb_substr')) {
        return mb_substr($text, 0, $most);
    }
    if (preg_match('/^.{0,' . $most . '}/us', $text, $found)) {
        return $found[0];
    }
    return substr($text, 0, $most);
}

function errorsH($text): string {
    return htmlspecialchars((string) $text, ENT_QUOTES | ENT_SUBSTITUTE, 'UTF-8');
}

function errorsJson($value, int $status = 200): void {
    http_response_code($status);
    header('Content-Type: application/json; charset=utf-8');
    echo json_encode($value, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES | JSON_PARTIAL_OUTPUT_ON_ERROR);
    exit;
}

function errorsFail(string $message, int $status, bool $json): void {
    if ($json) {
        errorsJson(['ok' => false, 'error' => $message], $status);
    }
    http_response_code($status);
    header('Content-Type: text/plain; charset=utf-8');
    echo $message, "\n";
    exit;
}

// ---- Who is asking -----------------------------------------------------------------------------
$clientIp = function_exists('getUserIP') ? (string) getUserIP() : (string) ($_SERVER['REMOTE_ADDR'] ?? '');
$ipHash   = hash_hmac('sha256', $clientIp, $errorsToken . gmdate('Y-m-d'));
$cookieValue = hash_hmac('sha256', 'viewer-cookie', $errorsToken);
$csrfValue   = hash_hmac('sha256', 'viewer-csrf', $errorsToken);

function errorsAuthFails(string $ipHash): int {
    $rows = errorsRows(
        "SELECT COUNT(*) AS n FROM error_rejects WHERE reason = 'viewer_auth' AND ip_hash = ? " .
        'AND received_at >= NOW() - INTERVAL 1 HOUR', 's', [$ipHash]);
    return (int) ($rows[0]['n'] ?? 0);
}

function errorsNoteAuthFail(string $ipHash): void {
    $method = substr((string) ($_SERVER['REQUEST_METHOD'] ?? ''), 0, 8);
    errorsRun("INSERT INTO error_rejects (received_at, reason, method, ip_hash) VALUES (NOW(), 'viewer_auth', ?, ?)",
              'ss', [$method, $ipHash]);
}

try {
    $headerToken = '';
    $authorization = (string) ($_SERVER['HTTP_AUTHORIZATION'] ?? $_SERVER['REDIRECT_HTTP_AUTHORIZATION'] ?? '');
    if (stripos($authorization, 'Bearer ') === 0) {
        $headerToken = trim(substr($authorization, 7));
    } elseif (isset($_SERVER['HTTP_X_POSESTUDIO_TOKEN'])) {
        $headerToken = trim((string) $_SERVER['HTTP_X_POSESTUDIO_TOKEN']);
    }
    $byHeader = false;
    $byCookie = false;
    $signInFailed = false;

    if ($headerToken !== '' || isset($_POST['token'])) {
        if (errorsAuthFails($ipHash) >= ERRORS_MAX_AUTH_FAILS) {
            errorsFail('Too many wrong tokens from this address. Try again in an hour.', 429, $wantsJson);
        }
    }
    if ($headerToken !== '') {
        if (hash_equals($errorsToken, $headerToken)) {
            $byHeader = true;
        } else {
            errorsNoteAuthFail($ipHash);
            errorsFail('The token is not right.', 401, $wantsJson);
        }
    } elseif (isset($_POST['token'])) {
        // The browser's sign-in form.
        if (is_string($_POST['token']) && hash_equals($errorsToken, trim($_POST['token']))) {
            setcookie(ERRORS_COOKIE, $cookieValue, [
                'expires'  => time() + ERRORS_COOKIE_DAYS * 86400,
                'path'     => '/',
                'secure'   => true,
                'httponly' => true,
                'samesite' => 'Strict',
            ]);
            header('Location: ' . strtok((string) ($_SERVER['REQUEST_URI'] ?? '/errors'), '?'), true, 303);
            exit;
        }
        errorsNoteAuthFail($ipHash);
        $signInFailed = true;
    } elseif (isset($_COOKIE[ERRORS_COOKIE]) && is_string($_COOKIE[ERRORS_COOKIE])
              && hash_equals($cookieValue, $_COOKIE[ERRORS_COOKIE])) {
        $byCookie = true;
    }

    if (isset($_GET['signout'])) {
        setcookie(ERRORS_COOKIE, '', ['expires' => 1, 'path' => '/', 'secure' => true, 'httponly' => true, 'samesite' => 'Strict']);
        $byCookie = false;
    }

    if (!$byHeader && !$byCookie) {
        if ($wantsJson) {
            errorsFail('A token is needed: send "Authorization: Bearer <token>".', 401, true);
        }
        http_response_code(401);
        header('Content-Type: text/html; charset=utf-8');
        echo '<!doctype html><meta charset="utf-8"><meta name="robots" content="noindex"><title>PoseStudio error reports</title>',
             '<style>body{background:#1c1d1f;color:#d8d9da;font:15px/1.5 system-ui,sans-serif;margin:15% auto;max-width:22em}',
             'input{font:inherit;padding:.4em .6em;background:#2a2b2e;color:#fff;border:1px solid #55575b;border-radius:4px}',
             'p.bad{color:#e08a7a}</style>',
             '<h3>PoseStudio error reports</h3>',
             $signInFailed ? '<p class="bad">That token is not right.</p>' : '',
             '<form method="post"><input type="password" name="token" placeholder="Access token" autofocus> ',
             '<input type="submit" value="Sign in"></form>';
        exit;
    }

    // ---- Changes (POST) ------------------------------------------------------------------------
    if (($_SERVER['REQUEST_METHOD'] ?? '') === 'POST') {
        // A browser's POST rides the cookie, so it must carry the form's csrf field; a tool's
        // carries the token itself.
        if (!$byHeader && !(isset($_POST['csrf']) && is_string($_POST['csrf']) && hash_equals($csrfValue, $_POST['csrf']))) {
            errorsFail('This form has expired. Go back and reload the page.', 403, $wantsJson);
        }
        $action = (string) ($_POST['action'] ?? '');
        $result = ['ok' => true];
        $back   = '';

        if ($action === 'mark') {
            $fp     = (string) ($_POST['fp'] ?? '');
            $status = (string) ($_POST['status'] ?? '');
            if (!preg_match('/^[0-9a-f]{16}\z/', $fp) || !in_array($status, ['open', 'fixed', 'ignored'], true)) {
                errorsFail('mark needs fp and status=open|fixed|ignored.', 400, $wantsJson);
            }
            $fixedIn = trim((string) ($_POST['fixed_in'] ?? ''));
            if ($fixedIn !== '' && !preg_match('/^\d{1,3}\.\d{1,3}\.\d{1,3}\z/', $fixedIn)) {
                errorsFail('fixed_in is a version: 0.6.3', 400, $wantsJson);
            }
            if ($status !== 'fixed') {
                $fixedIn = '';
            }
            $changed = errorsRun('UPDATE error_groups SET status = ?, fixed_in = ?, regressed = 0 WHERE fingerprint = ?',
                                 'sss', [$status, $fixedIn, $fp]);
            if (isset($_POST['note']) && is_string($_POST['note'])) {
                $note = errorsCut(trim($_POST['note']), 4000);
                $changed += errorsRun('UPDATE error_groups SET note = ? WHERE fingerprint = ?', 'ss', [$note, $fp]);
            }
            $known = errorsRows('SELECT fingerprint FROM error_groups WHERE fingerprint = ?', 's', [$fp]);
            if (!$known) {
                errorsFail('No such problem: ' . $fp, 404, $wantsJson);
            }
            $result['fingerprint'] = $fp;
            $result['status'] = $status;
            $result['fixed_in'] = $fixedIn;
            $back = '?fp=' . $fp;
        } elseif ($action === 'delete') {
            $fp = (string) ($_POST['fp'] ?? '');
            if (!preg_match('/^[0-9a-f]{16}\z/', $fp)) {
                errorsFail('delete needs fp.', 400, $wantsJson);
            }
            $result['reports'] = errorsRun('DELETE FROM error_reports WHERE fingerprint = ?', 's', [$fp]);
            errorsRun('DELETE FROM error_group_installs WHERE fingerprint = ?', 's', [$fp]);
            $result['groups'] = errorsRun('DELETE FROM error_groups WHERE fingerprint = ?', 's', [$fp]);
        } elseif ($action === 'forget') {
            $install = strtolower(trim((string) ($_POST['install'] ?? '')));
            if (!preg_match('/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/', $install)) {
                errorsFail('forget needs install=<the install id>.', 400, $wantsJson);
            }
            // The groups keep their counts of REPORTS (a number, nobody's data); the install is
            // taken out of their counts of installs.
            errorsRun('UPDATE error_groups g JOIN error_group_installs i ON i.fingerprint = g.fingerprint ' .
                      'SET g.installs = GREATEST(g.installs, 1) - 1 WHERE i.install_id = ?', 's', [$install]);
            errorsRun('DELETE FROM error_group_installs WHERE install_id = ?', 's', [$install]);
            $result['reports'] = errorsRun('DELETE FROM error_reports WHERE install_id = ?', 's', [$install]);
            $back = '?forgot=' . (int) $result['reports'];
        } else {
            errorsFail('Unknown action.', 400, $wantsJson);
        }

        if ($wantsJson || $byHeader) {
            errorsJson($result);
        }
        header('Location: ' . strtok((string) ($_SERVER['REQUEST_URI'] ?? '/errors'), '?') . $back, true, 303);
        exit;
    }

    // ---- Reading (GET) -------------------------------------------------------------------------
    $self = strtok((string) ($_SERVER['REQUEST_URI'] ?? '/errors'), '?');

    /** A report row with its payload decoded, as the JSON face gives it. */
    $reportOut = function (array $row): array {
        $payload = json_decode((string) $row['payload'], true);
        return [
            'id'          => (int) $row['id'],
            'fingerprint' => $row['fingerprint'],
            'received_at' => $row['received_at'],
            'event_at'    => $row['event_at'],
            'install'     => $row['install_id'],
            'version'     => $row['version'],
            'kind'        => $row['kind'],
            'os'          => $row['os'],
            'gpu'         => $row['gpu'],
            'report'      => is_array($payload) ? $payload : null,
        ];
    };
    $groupOut = function (array $row): array {
        foreach (['reports', 'installs', 'regressed'] as $number) {
            $row[$number] = (int) $row[$number];
        }
        return $row;
    };

    // One report.
    if (isset($_GET['id'])) {
        $rows = errorsRows('SELECT * FROM error_reports WHERE id = ?', 'i', [(int) $_GET['id']]);
        if (!$rows) {
            errorsFail('No such report.', 404, $wantsJson);
        }
        if ($wantsJson) {
            errorsJson(['ok' => true, 'report' => $reportOut($rows[0])]);
        }
        header('Location: ' . $self . '?fp=' . $rows[0]['fingerprint'] . '#r' . (int) $rows[0]['id'], true, 303);
        exit;
    }

    // Counts.
    if (($_GET['view'] ?? '') === 'stats') {
        $stats = [
            'ok'        => true,
            'by_status' => errorsRows('SELECT status, kind, COUNT(*) AS problems, SUM(reports) AS reports FROM error_groups GROUP BY status, kind ORDER BY status, kind'),
            'by_version' => errorsRows('SELECT version, COUNT(*) AS reports, COUNT(DISTINCT fingerprint) AS problems, COUNT(DISTINCT install_id) AS installs ' .
                                       'FROM error_reports GROUP BY version ORDER BY MAX(received_at) DESC LIMIT 30'),
            'by_day'    => errorsRows('SELECT DATE(received_at) AS day, COUNT(*) AS reports, COUNT(DISTINCT install_id) AS installs ' .
                                      'FROM error_reports WHERE received_at >= CURDATE() - INTERVAL 30 DAY GROUP BY DATE(received_at) ORDER BY day DESC'),
            'rejected'  => errorsRows('SELECT reason, COUNT(*) AS requests FROM error_rejects WHERE received_at >= NOW() - INTERVAL 7 DAY GROUP BY reason ORDER BY requests DESC'),
        ];
        if ($wantsJson) {
            errorsJson($stats);
        }
    }

    // One problem.
    $group = null;
    $reports = [];
    $versions = [];
    if (isset($_GET['fp'])) {
        $fp = (string) $_GET['fp'];
        if (!preg_match('/^[0-9a-f]{16}\z/', $fp)) {
            errorsFail('A fingerprint is sixteen hex digits.', 400, $wantsJson);
        }
        $rows = errorsRows('SELECT * FROM error_groups WHERE fingerprint = ?', 's', [$fp]);
        if (!$rows) {
            errorsFail('No such problem: ' . $fp, 404, $wantsJson);
        }
        $group = $groupOut($rows[0]);
        $count = max(1, min(50, (int) ($_GET['reports'] ?? 5)));
        $reports = errorsRows('SELECT * FROM error_reports WHERE fingerprint = ? ORDER BY id DESC LIMIT ' . $count, 's', [$fp]);
        $versions = errorsRows('SELECT version, COUNT(*) AS reports, COUNT(DISTINCT install_id) AS installs, MAX(os) AS os_example ' .
                               'FROM error_reports WHERE fingerprint = ? GROUP BY version ORDER BY MAX(received_at) DESC', 's', [$fp]);
        if ($wantsJson) {
            errorsJson(['ok' => true, 'group' => $group, 'versions' => $versions,
                        'reports' => array_map($reportOut, $reports)]);
        }
    }

    // The problems.
    $groups = [];
    $total  = 0;
    $status = (string) ($_GET['status'] ?? 'open');
    $kind   = (string) ($_GET['kind'] ?? '');
    $version = (string) ($_GET['version'] ?? '');
    $q      = trim((string) ($_GET['q'] ?? ''));
    $sort   = (string) ($_GET['sort'] ?? 'recent');
    $limit  = max(1, min(500, (int) ($_GET['limit'] ?? 50)));
    $offset = max(0, (int) ($_GET['offset'] ?? 0));
    if ($group === null && ($_GET['view'] ?? '') !== 'stats') {
        $where = [];
        $types = '';
        $params = [];
        if (in_array($status, ['open', 'fixed', 'ignored'], true)) {
            $where[] = 'status = ?';
            $types .= 's';
            $params[] = $status;
        } else {
            $status = 'all';
        }
        if (in_array($kind, ['crash', 'error', 'failure', 'slow', 'unclean'], true)) {
            $where[] = 'kind = ?';
            $types .= 's';
            $params[] = $kind;
        } else {
            $kind = '';
        }
        if (preg_match('/^\d{1,3}\.\d{1,3}\.\d{1,3}\z/', $version)) {
            $where[] = 'last_version = ?';
            $types .= 's';
            $params[] = $version;
        } else {
            $version = '';
        }
        if ($q !== '') {
            $like = '%' . addcslashes(errorsCut($q, 100), '%_\\') . '%';
            $where[] = '(message LIKE ? OR category LIKE ? OR fingerprint = ?)';
            $types .= 'sss';
            $params[] = $like;
            $params[] = $like;
            $params[] = $q;
        }
        $orders = [
            'recent'   => 'last_seen DESC',
            'reports'  => 'reports DESC, last_seen DESC',
            'installs' => 'installs DESC, last_seen DESC',
            'first'    => 'first_seen DESC',
        ];
        if (!isset($orders[$sort])) {
            $sort = 'recent';
        }
        $whereSql = $where ? (' WHERE ' . implode(' AND ', $where)) : '';
        $countRows = errorsRows('SELECT COUNT(*) AS n FROM error_groups' . $whereSql, $types, $params);
        $total = (int) ($countRows[0]['n'] ?? 0);
        $groups = array_map($groupOut, errorsRows(
            'SELECT fingerprint, kind, category, message, first_seen, last_seen, first_version, last_version, ' .
            'reports, installs, status, fixed_in, regressed, note FROM error_groups' . $whereSql .
            ' ORDER BY ' . $orders[$sort] . ' LIMIT ' . $limit . ' OFFSET ' . $offset, $types, $params));
        if ($wantsJson) {
            errorsJson(['ok' => true, 'total' => $total, 'offset' => $offset, 'groups' => $groups]);
        }
    }

    // ---- The HTML face -------------------------------------------------------------------------
    header('Content-Type: text/html; charset=utf-8');
    echo '<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="robots" content="noindex">',
         '<meta name="viewport" content="width=device-width, initial-scale=1"><title>PoseStudio error reports</title><style>',
         'body{background:#1c1d1f;color:#d8d9da;font:14px/1.5 system-ui,Segoe UI,sans-serif;margin:1.2em 2em}',
         'a{color:#7fa6e6;text-decoration:none}a:hover{text-decoration:underline}',
         'h2{font-weight:600;margin:.2em 0 .6em}h3{margin:1.4em 0 .4em}',
         'table{border-collapse:collapse;width:100%}th,td{text-align:left;padding:.35em .7em;border-bottom:1px solid #34363a;vertical-align:top}',
         'th{color:#9a9c9f;font-weight:500}td.n{text-align:right;white-space:nowrap}td.t{white-space:nowrap;color:#a9abae}',
         '.k{display:inline-block;padding:0 .5em;border-radius:3px;font-size:12px;background:#33363b}',
         '.k.crash{background:#7a2f2a}.k.error{background:#6b4a1d}.k.failure{background:#4b4a22}.k.slow{background:#2a4a66}.k.unclean{background:#4a3566}',
         '.s.fixed{color:#7ec98a}.s.ignored{color:#8a8c8f}.s.open{color:#e6b56a}.re{color:#e08a7a;font-weight:600}',
         'pre{background:#141516;border:1px solid #34363a;border-radius:4px;padding:.7em 1em;overflow:auto;max-height:36em;white-space:pre-wrap;word-break:break-word}',
         'input,select,textarea{font:inherit;background:#2a2b2e;color:#fff;border:1px solid #55575b;border-radius:4px;padding:.25em .5em}',
         'textarea{width:100%;box-sizing:border-box}form.bar{margin:.6em 0 1em}form.bar>*{margin-right:.5em}',
         '.dim{color:#8a8c8f}.box{border:1px solid #34363a;border-radius:6px;padding:.8em 1.1em;margin:1em 0}details{margin:.4em 0}summary{cursor:pointer;color:#9fb9e8}',
         '</style></head><body>',
         '<h2><a href="', errorsH($self), '">PoseStudio error reports</a></h2>',
         '<p class="dim"><a href="', errorsH($self), '">Problems</a> · <a href="', errorsH($self), '?view=stats">Counts</a> · ',
         '<a href="', errorsH($self), '?signout=1">Sign out</a></p>';

    if (isset($_GET['forgot'])) {
        echo '<p class="s fixed">Deleted ', (int) $_GET['forgot'], ' report(s) of that install.</p>';
    }

    if (($_GET['view'] ?? '') === 'stats') {
        $table = function (string $title, array $rows): void {
            echo '<h3>', errorsH($title), '</h3>';
            if (!$rows) {
                echo '<p class="dim">Nothing.</p>';
                return;
            }
            echo '<table><tr>';
            foreach (array_keys($rows[0]) as $column) {
                echo '<th>', errorsH(str_replace('_', ' ', (string) $column)), '</th>';
            }
            echo '</tr>';
            foreach ($rows as $row) {
                echo '<tr>';
                foreach ($row as $value) {
                    echo '<td>', errorsH($value), '</td>';
                }
                echo '</tr>';
            }
            echo '</table>';
        };
        $table('Problems by status and kind', $stats['by_status']);
        $table('Reports by version', $stats['by_version']);
        $table('Reports by day (30 days, UTC)', $stats['by_day']);
        $table('Requests not filed (7 days)', $stats['rejected']);
        echo '<h3>Delete one install\'s reports</h3><p class="dim">For a user who asks for their data to be deleted: ',
             'the install id is shown on the app\'s Preferences → General page.</p>',
             '<form method="post" class="bar"><input type="hidden" name="csrf" value="', errorsH($csrfValue), '">',
             '<input type="hidden" name="action" value="forget"><input name="install" size="40" placeholder="install id"> ',
             '<input type="submit" value="Delete its reports"></form>';
    } elseif ($group !== null) {
        echo '<div class="box"><p><span class="k ', errorsH($group['kind']), '">', errorsH($group['kind']), '</span> ',
             '<b>', errorsH($group['category']), '</b> · <span class="s ', errorsH($group['status']), '">', errorsH($group['status']),
             ($group['status'] === 'fixed' && $group['fixed_in'] !== '' ? ' in ' . errorsH($group['fixed_in']) : ''), '</span>',
             ($group['regressed'] ? ' · <span class="re">came back after its fix</span>' : ''),
             ' · <span class="dim">', errorsH($group['fingerprint']), '</span></p>',
             '<pre>', errorsH($group['message']), '</pre>',
             '<p class="dim">', (int) $group['reports'], ' report(s) from ', (int) $group['installs'], ' install(s) · first ',
             errorsH($group['first_seen']), ' in ', errorsH($group['first_version']), ' · last ', errorsH($group['last_seen']),
             ' in ', errorsH($group['last_version']), ' (UTC)</p>';
        if ($versions) {
            echo '<p class="dim">By version: ';
            $parts = [];
            foreach ($versions as $row) {
                $parts[] = errorsH($row['version']) . ' × ' . (int) $row['reports'];
            }
            echo implode(' · ', $parts), '</p>';
        }
        echo '<form method="post" class="bar"><input type="hidden" name="csrf" value="', errorsH($csrfValue), '">',
             '<input type="hidden" name="action" value="mark"><input type="hidden" name="fp" value="', errorsH($group['fingerprint']), '">',
             '<select name="status">';
        foreach (['open', 'fixed', 'ignored'] as $option) {
            echo '<option', ($option === $group['status'] ? ' selected' : ''), '>', $option, '</option>';
        }
        echo '</select> fixed in <input name="fixed_in" size="8" placeholder="0.0.0" value="', errorsH($group['fixed_in']), '">',
             '<br><br><textarea name="note" rows="3" placeholder="Notes: the cause, the commit, what to watch for">',
             errorsH((string) ($group['note'] ?? '')), '</textarea><br><br><input type="submit" value="Save"></form>',
             '<form method="post" class="bar"><input type="hidden" name="csrf" value="', errorsH($csrfValue), '">',
             '<input type="hidden" name="action" value="delete"><input type="hidden" name="fp" value="', errorsH($group['fingerprint']), '">',
             '<input type="submit" value="Delete this problem and its reports"></form></div>';

        echo '<h3>The newest reports</h3>';
        foreach ($reports as $row) {
            $payload = json_decode((string) $row['payload'], true);
            $payload = is_array($payload) ? $payload : [];
            echo '<div class="box" id="r', (int) $row['id'], '"><p><b>#', (int) $row['id'], '</b> · ', errorsH($row['received_at']),
                 ' · ', errorsH($row['version']), ' · ', errorsH($row['os']), ' · ', errorsH($row['gpu']),
                 ' · <span class="dim">install ', errorsH($row['install_id']), '</span></p>';
            if (!empty($payload['message'])) {
                echo '<pre>', errorsH($payload['message']), '</pre>';
            }
            if (!empty($payload['detail'])) {
                echo '<details open><summary>Detail</summary><pre>', errorsH($payload['detail']), '</pre></details>';
            }
            if (!empty($payload['during']) && is_array($payload['during'])) {
                echo '<p class="dim">While: ', errorsH(implode(', ', array_map('strval', $payload['during']))), '</p>';
            }
            if (!empty($payload['stack']) && is_array($payload['stack'])) {
                echo '<details open><summary>Stack</summary><pre>', errorsH(implode("\n", array_map('strval', $payload['stack']))), '</pre></details>';
            }
            foreach (['app' => 'The application', 'system' => 'The computer', 'memory' => 'Memory',
                      'performance' => 'Performance', 'scene' => 'The scene (counts)'] as $key => $title) {
                if (!empty($payload[$key])) {
                    echo '<details><summary>', errorsH($title), '</summary><pre>',
                         errorsH(json_encode($payload[$key], JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES)),
                         '</pre></details>';
                }
            }
            if (!empty($payload['log'])) {
                echo '<details><summary>The end of the session\'s log</summary><pre>', errorsH($payload['log']), '</pre></details>';
            }
            echo '</div>';
        }
        if (!$reports) {
            echo '<p class="dim">Its reports have been deleted (they are kept 180 days); the counts above remain.</p>';
        }
    } else {
        echo '<form method="get" class="bar"><select name="status">';
        foreach (['open', 'fixed', 'ignored', 'all'] as $option) {
            echo '<option', ($option === $status ? ' selected' : ''), '>', $option, '</option>';
        }
        echo '</select><select name="kind"><option value="">every kind</option>';
        foreach (['crash', 'error', 'failure', 'slow', 'unclean'] as $option) {
            echo '<option', ($option === $kind ? ' selected' : ''), '>', $option, '</option>';
        }
        echo '</select><select name="sort">';
        foreach (['recent' => 'most recent', 'reports' => 'most reports', 'installs' => 'most installs', 'first' => 'newest problems'] as $value => $label) {
            echo '<option value="', $value, '"', ($value === $sort ? ' selected' : ''), '>', $label, '</option>';
        }
        echo '</select><input name="version" size="7" placeholder="version" value="', errorsH($version), '">',
             '<input name="q" size="24" placeholder="search" value="', errorsH($q), '"><input type="submit" value="Show"></form>',
             '<p class="dim">', $total, ' problem(s)', ($total > $limit ? ', showing ' . ($offset + 1) . '–' . min($total, $offset + $limit) : ''), '</p>',
             '<table><tr><th>Kind</th><th>Where</th><th>What</th><th>Reports</th><th>Installs</th><th>Versions</th><th>Last seen (UTC)</th><th>Status</th></tr>';
        foreach ($groups as $row) {
            echo '<tr><td><span class="k ', errorsH($row['kind']), '">', errorsH($row['kind']), '</span></td>',
                 '<td>', errorsH($row['category']), '</td>',
                 '<td><a href="', errorsH($self), '?fp=', errorsH($row['fingerprint']), '">', errorsH(errorsCut((string) $row['message'], 160)), '</a></td>',
                 '<td class="n">', (int) $row['reports'], '</td><td class="n">', (int) $row['installs'], '</td>',
                 '<td class="t">', errorsH($row['first_version']), ($row['first_version'] !== $row['last_version'] ? ' – ' . errorsH($row['last_version']) : ''), '</td>',
                 '<td class="t">', errorsH($row['last_seen']), '</td>',
                 '<td><span class="s ', errorsH($row['status']), '">', errorsH($row['status']), '</span>',
                 ($row['regressed'] ? ' <span class="re">again</span>' : ''), '</td></tr>';
        }
        echo '</table>';
        if ($total > $offset + $limit || $offset > 0) {
            $base = $self . '?' . http_build_query(['status' => $status, 'kind' => $kind, 'sort' => $sort, 'version' => $version, 'q' => $q, 'limit' => $limit]);
            echo '<p>';
            if ($offset > 0) {
                echo '<a href="', errorsH($base . '&offset=' . max(0, $offset - $limit)), '">← newer</a> ';
            }
            if ($total > $offset + $limit) {
                echo '<a href="', errorsH($base . '&offset=' . ($offset + $limit)), '">older →</a>';
            }
            echo '</p>';
        }
    }
    echo '</body></html>';
} catch (Throwable $e) {
    error_log('errors: ' . $e->getMessage());
    errorsFail('The reports could not be read (see the server\'s error log).', 500, $wantsJson);
}
