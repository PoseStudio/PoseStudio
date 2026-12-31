<?php
// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * PoseStudio error-report endpoint — served at https://www.posestudio.io/report
 *
 * Receives the reports the app sends when something goes wrong (src/diagnostics/errorreporter.h
 * in the PoseStudio repository: a crash, an error, a failed operation, a hang, a session that
 * did not end by itself), verifies each, and files it for the developers (errors.php shows them).
 *
 * THE CONTRACT, as the client emits it:
 *
 *   POST, Content-Type: application/json, body at most 64 KiB:
 *     {"schema":1,"kind":"crash|error|failure|slow|unclean","category":"import.fbx",
 *      "message":"…","detail":"…","fingerprint":"<16 hex>","ts":<unix s>,"sent":<unix s>,
 *      "session":"…","install":"<uuid v4>","stack":["PoseStudio+0x1a2b3c",…],"during":["import.figure"],
 *      "app":{"version":"0.6.3","kind":"installer",…},"system":{"os":"windows","gpu":{…},…},
 *      "scene":{…},"memory":{…},"performance":{…},"log":"…"}
 *   Header X-PoseStudio-Signature: lowercase hex HMAC-SHA256 over the RAW body bytes, keyed with
 *   the secret release builds are compiled with — the install ping's key (POSESTUDIO_PING_KEY).
 *
 * Every response is a 204 with no body, accepted or not.
 *
 * HOW REPORTS ARE FILED: reports with the same FINGERPRINT (the client's hash of the kind, the
 * category, the message with its numbers taken out, and the top of the stack) are one GROUP
 * (error_groups) — one problem, with how many reports and how many installs have met it, its
 * first and last version, and the developers' status for it (open / fixed / ignored). The
 * reports themselves (error_reports) are kept whole, the newest REPORT_KEEP_PER_GROUP of a
 * group. A report for a group marked FIXED, from a version at or after the one it was fixed in,
 * reopens it (a regression).
 *
 * PRIVACY — what this endpoint is careful about (the client is careful first: it takes file and
 * folder names, the user's and the computer's name and e-mail addresses out of every text, and
 * sends only with the user's consent):
 *   - no raw address is stored, only the install ping's daily-rotating keyed hash of it;
 *   - every text of a report is scrubbed AGAIN here (reportScrub: home-folder paths, e-mail
 *     addresses) — the signing key is in every release executable, so what arrives signed is
 *     not thereby well-behaved;
 *   - reports are deleted after REPORT_KEEP_DAYS, and a user's reports can be deleted on
 *     request by their install id (errors.php, "forget").
 *
 * Setup (see README.md): run schema.sql; the include ../includes/posestudio_inc.php already
 * defines POSESTUDIO_PING_KEY and POSESTUDIO_IP_HASH_KEY for the ping and provides dbConnect()
 * and getUserIP(). Troubleshooting: define('POSESTUDIO_REPORT_DEBUG', true) there and the
 * endpoint answers 400 "rejected: <reason>" / 200 "accepted: …" / 500 with the exception text.
 */
declare(strict_types=1);

ini_set('display_errors', '0');
ini_set('log_errors', '1');
mysqli_report(MYSQLI_REPORT_ERROR | MYSQLI_REPORT_STRICT);

$reportInclude = __DIR__ . '/../includes/posestudio_inc.php';
if (!is_file($reportInclude)) {
    $reportInclude = '../includes/posestudio_inc.php';
}
include_once $reportInclude;

define('REPORT_DEBUG', defined('POSESTUDIO_REPORT_DEBUG') && (bool) POSESTUDIO_REPORT_DEBUG);
if (REPORT_DEBUG) {
    ini_set('display_errors', '1');
    error_reporting(E_ALL);
}

// ---- Tunables ----------------------------------------------------------------------------------
const REPORT_MAX_BODY_BYTES      = 65536;
const REPORT_CLOCK_WINDOW        = 6 * 3600;   // |client "sent" - server time| allowed
const REPORT_MAX_AGE_SECONDS     = 21 * 86400; // how old the event itself ("ts") may be: the client retries for 14 days
const REPORT_MAX_PER_INSTALL_DAY = 60;         // the client's own limit is 40
const REPORT_MAX_PER_IP_DAY      = 300;        // an office behind one address is real
const REPORT_KEEP_PER_GROUP      = 50;         // whole reports kept per group (the group's counts go on)
const REPORT_KEEP_DAYS           = 180;        // retention: older reports are deleted
const REPORT_LOG_REJECTS         = true;

http_response_code(204);
header('Cache-Control: no-store');

$reportKey = defined('POSESTUDIO_PING_KEY') ? (string) POSESTUDIO_PING_KEY : '';
$clientIp  = function_exists('getUserIP') ? (string) getUserIP() : (string) ($_SERVER['REMOTE_ADDR'] ?? '');
$hashKey   = (defined('POSESTUDIO_IP_HASH_KEY') && (string) POSESTUDIO_IP_HASH_KEY !== '')
    ? (string) POSESTUDIO_IP_HASH_KEY
    : $reportKey;
$ipHash = hash_hmac('sha256', $clientIp, $hashKey . gmdate('Y-m-d'));

function reportDb(): mysqli {
    static $db = null;
    if ($db === null) {
        $db = dbConnect();
        $db->set_charset('utf8mb4');
        $db->query("SET time_zone = '+00:00'"); // one clock: UTC days, as the address hash rotates
    }
    return $db;
}

/** Records why a request was ignored (never telling the sender), then ends the request. */
function reportReject(string $reason, string $ipHash): void {
    $logError = '';
    if (REPORT_LOG_REJECTS) {
        try {
            $method = substr((string) ($_SERVER['REQUEST_METHOD'] ?? ''), 0, 8);
            $stmt = reportDb()->prepare(
                'INSERT INTO error_rejects (received_at, reason, method, ip_hash) VALUES (NOW(), ?, ?, ?)');
            $stmt->bind_param('sss', $reason, $method, $ipHash);
            $stmt->execute();
            $stmt->close();
        } catch (Throwable $e) {
            $logError = $e->getMessage();
            error_log('report: could not log rejection (' . $reason . '): ' . $logError);
        }
    }
    if (REPORT_DEBUG) {
        http_response_code($logError === '' ? 400 : 500);
        header('Content-Type: text/plain');
        echo 'rejected: ', $reason, "\n";
        if ($logError !== '') {
            echo 'error: could not write error_rejects: ', $logError, "\n";
        }
    }
    exit;
}

/**
 * The first $most characters of a UTF-8 text. With the mbstring extension where the server has
 * it (a package of its own on many systems: php-mbstring), by a pattern where it has not; a
 * text that is no UTF-8 is cut by bytes.
 */
function reportCut(string $text, int $most): string {
    if (function_exists('mb_substr')) {
        return mb_substr($text, 0, $most);
    }
    if (preg_match('/^.{0,' . $most . '}/us', $text, $found)) {
        return $found[0];
    }
    return substr($text, 0, $most);
}

function reportScalar(mysqli $db, string $sql, string $value): int {
    $stmt = $db->prepare($sql);
    $stmt->bind_param('s', $value);
    $stmt->execute();
    $result = 0;
    $stmt->bind_result($result);
    $stmt->fetch();
    $stmt->close();
    return (int) $result;
}

/**
 * One text of a report, scrubbed once more: what is under a home folder, and e-mail addresses.
 * (The client's scrubber is the thorough one — reportscrub.h; this is the net under it.)
 */
function reportScrubText(string $text): string {
    $text = preg_replace('~([A-Za-z]:[\\\\/]+Users[\\\\/]+)[^\\\\/\s"\'<>|:*?]+~u', '$1<user>', $text) ?? $text;
    $text = preg_replace('~(/(?:home|Users)/)[^/\s"\'<>]+~u', '$1<user>', $text) ?? $text;
    $text = preg_replace('~[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+~u', '<email>', $text) ?? $text;
    // No control characters but line breaks and tabs.
    return preg_replace('/[^\P{C}\n\t]/u', '', $text) ?? '';
}

/** Scrubs every string of a decoded report, and bounds its shape (depth, entries, lengths). */
function reportScrubValue($value, int $depth = 0) {
    if (is_string($value)) {
        return reportScrubText(reportCut($value, 30000));
    }
    if (is_array($value)) {
        if ($depth >= 6) {
            return null;
        }
        $out = [];
        $n = 0;
        foreach ($value as $key => $entry) {
            if (++$n > 200) {
                break;
            }
            $cleanKey = is_string($key) ? reportCut(reportScrubText($key), 64) : $key;
            $out[$cleanKey] = reportScrubValue($entry, $depth + 1);
        }
        return $out;
    }
    if (is_int($value) || is_float($value) || is_bool($value) || $value === null) {
        return $value;
    }
    return null;
}

/** A short text field of the report ("" when absent or not a string). */
function reportText(array $from, string $key, int $most): string {
    $value = $from[$key] ?? '';
    return is_string($value) ? reportCut($value, $most) : '';
}

try {
    // 1. Shape.
    if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
        reportReject('method', $ipHash);
    }
    $contentType = strtolower(trim((string) ($_SERVER['CONTENT_TYPE'] ?? $_SERVER['HTTP_CONTENT_TYPE'] ?? '')));
    if (strncmp($contentType, 'application/json', 16) !== 0) {
        reportReject('content_type', $ipHash);
    }
    $input = fopen('php://input', 'rb');
    $raw = '';
    if ($input !== false) {
        $raw = (string) stream_get_contents($input, REPORT_MAX_BODY_BYTES + 1);
        fclose($input);
    }
    if ($raw === '') {
        reportReject('empty_body', $ipHash);
    }
    if (strlen($raw) > REPORT_MAX_BODY_BYTES) {
        reportReject('too_large', $ipHash);
    }

    // 2. Signature over the RAW bytes; with no key configured nothing is accepted.
    if ($reportKey === '') {
        reportReject('no_key_configured', $ipHash);
    }
    $signature = strtolower(trim((string) ($_SERVER['HTTP_X_POSESTUDIO_SIGNATURE'] ?? '')));
    if (!preg_match('/^[0-9a-f]{64}\z/', $signature)) {
        reportReject('no_signature', $ipHash);
    }
    if (!hash_equals(hash_hmac('sha256', $raw, $reportKey), $signature)) {
        reportReject('bad_signature', $ipHash);
    }

    // 3. Fields. What groups and lists a report is checked strictly; the rest is free-form JSON,
    //    scrubbed and bounded, kept for a developer to read.
    $report = json_decode($raw, true, 12);
    if (!is_array($report)) {
        reportReject('bad_json', $ipHash);
    }
    if (($report['schema'] ?? null) !== 1) {
        reportReject('bad_field:schema', $ipHash);
    }
    $rules = [
        'kind'        => '/^(crash|error|failure|slow|unclean)\z/',
        'category'    => '/^[A-Za-z0-9_.:-]{1,64}\z/',
        'fingerprint' => '/^[0-9a-f]{16}\z/',
        'install'     => '/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}\z/',
    ];
    foreach ($rules as $field => $pattern) {
        if (!isset($report[$field]) || !is_string($report[$field]) || !preg_match($pattern, $report[$field])) {
            reportReject('bad_field:' . $field, $ipHash);
        }
    }
    if (!isset($report['message']) || !is_string($report['message']) || $report['message'] === ''
        || strlen($report['message']) > 2400) {
        reportReject('bad_field:message', $ipHash);
    }
    $app    = (isset($report['app']) && is_array($report['app'])) ? $report['app'] : [];
    $system = (isset($report['system']) && is_array($report['system'])) ? $report['system'] : [];
    $version = reportText($app, 'version', 16);
    if (!preg_match('/^\d{1,3}\.\d{1,3}\.\d{1,3}\z/', $version)) {
        reportReject('bad_field:app.version', $ipHash);
    }
    $now = time();
    if (!isset($report['sent']) || !is_int($report['sent']) || abs($report['sent'] - $now) > REPORT_CLOCK_WINDOW) {
        reportReject('stale_sent', $ipHash);
    }
    if (!isset($report['ts']) || !is_int($report['ts']) || $report['ts'] > $now + REPORT_CLOCK_WINDOW
        || $report['ts'] < $now - REPORT_MAX_AGE_SECONDS) {
        reportReject('stale_ts', $ipHash);
    }

    // 4. Quotas.
    $db = reportDb();
    if (reportScalar($db, 'SELECT COUNT(*) FROM error_reports WHERE install_id = ? AND received_at >= CURDATE()',
                     $report['install']) >= REPORT_MAX_PER_INSTALL_DAY) {
        reportReject('install_rate_limit', $ipHash);
    }
    if (reportScalar($db, 'SELECT COUNT(*) FROM error_reports WHERE ip_hash = ? AND received_at >= CURDATE()',
                     $ipHash) >= REPORT_MAX_PER_IP_DAY) {
        reportReject('ip_rate_limit', $ipHash);
    }

    // 5. Scrub (again) and file.
    $report      = reportScrubValue($report);
    $kind        = $report['kind'];
    $category    = $report['category'];
    $fingerprint = $report['fingerprint'];
    $install     = $report['install'];
    $message     = reportCut((string) $report['message'], 600);
    $os          = reportCut(reportText($system, 'os', 32) . ' ' . reportText($system, 'os_version', 64), 96);
    $gpu         = (isset($system['gpu']) && is_array($system['gpu'])) ? reportText($system['gpu'], 'name', 96) : '';
    $payload     = json_encode($report, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES | JSON_PARTIAL_OUTPUT_ON_ERROR);
    if (!is_string($payload)) {
        reportReject('unstorable', $ipHash);
    }

    // The group: made at its first report, counted at each one. (ON DUPLICATE KEY UPDATE assigns
    // left to right.)
    $stmt = $db->prepare(
        'INSERT INTO error_groups (fingerprint, kind, category, message, first_seen, last_seen, ' .
        '                          first_version, last_version, reports, installs, status) ' .
        "VALUES (?, ?, ?, ?, NOW(), NOW(), ?, ?, 1, 0, 'open') " .
        'ON DUPLICATE KEY UPDATE last_seen = NOW(), last_version = VALUES(last_version), reports = reports + 1');
    $stmt->bind_param('ssssss', $fingerprint, $kind, $category, $message, $version, $version);
    $stmt->execute();
    $stmt->close();

    // Which installs have met it (a random id per copy of PoseStudio; no person behind it).
    $stmt = $db->prepare(
        'INSERT INTO error_group_installs (fingerprint, install_id, first_seen, last_seen, reports) ' .
        'VALUES (?, ?, NOW(), NOW(), 1) ' .
        'ON DUPLICATE KEY UPDATE last_seen = NOW(), reports = reports + 1');
    $stmt->bind_param('ss', $fingerprint, $install);
    $stmt->execute();
    $newInstall = $stmt->affected_rows === 1; // (1 = inserted, 2 = updated)
    $stmt->close();
    if ($newInstall) {
        $stmt = $db->prepare('UPDATE error_groups SET installs = installs + 1 WHERE fingerprint = ?');
        $stmt->bind_param('s', $fingerprint);
        $stmt->execute();
        $stmt->close();
    }

    // A REGRESSION: the group was marked fixed, and this report comes from a version at or after
    // the one the fix went into.
    $stmt = $db->prepare("SELECT status, fixed_in FROM error_groups WHERE fingerprint = ?");
    $stmt->bind_param('s', $fingerprint);
    $stmt->execute();
    $status = '';
    $fixedIn = '';
    $stmt->bind_result($status, $fixedIn);
    $stmt->fetch();
    $stmt->close();
    if ($status === 'fixed' && (string) $fixedIn !== '' && version_compare($version, (string) $fixedIn, '>=')) {
        $stmt = $db->prepare("UPDATE error_groups SET status = 'open', regressed = 1 WHERE fingerprint = ?");
        $stmt->bind_param('s', $fingerprint);
        $stmt->execute();
        $stmt->close();
    }

    $stmt = $db->prepare(
        'INSERT INTO error_reports (fingerprint, received_at, event_at, install_id, version, kind, os, gpu, ip_hash, payload) ' .
        'VALUES (?, NOW(), FROM_UNIXTIME(?), ?, ?, ?, ?, ?, ?, ?)');
    $eventAt = (int) $report['ts'];
    $stmt->bind_param('sisssssss', $fingerprint, $eventAt, $install, $version, $kind, $os, $gpu, $ipHash, $payload);
    $stmt->execute();
    $reportId = (int) $stmt->insert_id;
    $stmt->close();

    // 6. Housekeeping: a group keeps its newest reports; old reports go (retention).
    $stmt = $db->prepare(
        'SELECT id FROM error_reports WHERE fingerprint = ? ORDER BY id DESC LIMIT 1 OFFSET ' . (int) REPORT_KEEP_PER_GROUP);
    $stmt->bind_param('s', $fingerprint);
    $stmt->execute();
    $cutId = 0;
    $stmt->bind_result($cutId);
    $haveCut = $stmt->fetch();
    $stmt->close();
    if ($haveCut) {
        $stmt = $db->prepare('DELETE FROM error_reports WHERE fingerprint = ? AND id <= ?');
        $stmt->bind_param('si', $fingerprint, $cutId);
        $stmt->execute();
        $stmt->close();
    }
    if (random_int(1, 40) === 1) {
        $days = (int) REPORT_KEEP_DAYS;
        $db->query("DELETE FROM error_reports WHERE received_at < NOW() - INTERVAL $days DAY");
        $db->query("DELETE FROM error_group_installs WHERE last_seen < NOW() - INTERVAL $days DAY");
        $db->query("DELETE FROM error_rejects WHERE received_at < NOW() - INTERVAL 30 DAY");
    }

    if (REPORT_DEBUG) {
        http_response_code(200);
        header('Content-Type: text/plain');
        echo 'accepted: report ', $reportId, ' in group ', $fingerprint, "\n";
    }
} catch (Throwable $e) {
    error_log('report: ' . $e->getMessage());
    if (REPORT_DEBUG) {
        http_response_code(500);
        header('Content-Type: text/plain');
        echo 'error: ', $e->getMessage(), "\n";
    }
}
