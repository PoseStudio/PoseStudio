# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

<#
.SYNOPSIS
  Sends one correctly signed PoseStudio error report, as the app does, so the server's handler
  (report.php) and the developers' view (errors.php) can be exercised without making the app fail.

.EXAMPLE
  .\send-test-report.ps1 -Key devtestkey                          # a new problem: one row in error_groups, one in error_reports
  .\send-test-report.ps1 -Key devtestkey                          # again: the same problem, reports = 2
  .\send-test-report.ps1 -Key devtestkey -Message 'Another one'   # another message = another problem
  .\send-test-report.ps1 -Key devtestkey -Kind crash -Category crash.exception
  .\send-test-report.ps1 -Key devtestkey -Tamper                  # wrong signature -> a bad_signature row in error_rejects
  .\send-test-report.ps1 -Key devtestkey -Url http://127.0.0.1:8766/report   # tools/errors/mock_server.py

  In production the response is always an empty HTTP 204 — look in the tables (or at /errors) to
  see whether the report was filed. With POSESTUDIO_REPORT_DEBUG defined on the server (README,
  "Troubleshooting") the response says "accepted: …", "rejected: <reason>" or "error: <message>".
#>
param(
  [string]$Url      = 'https://www.posestudio.io/report',
  [string]$Key      = '',
  [string]$Install  = '',
  [string]$Version  = '0.6.3',
  [ValidateSet('crash', 'error', 'failure', 'slow', 'unclean')]
  [string]$Kind     = 'failure',
  [string]$Category = 'import.test',
  [string]$Message  = 'A test report from send-test-report.ps1',
  [switch]$Tamper
)
if (-not $Key) { throw 'Pass -Key <the shared HMAC key> (the value defined as POSESTUDIO_PING_KEY on the server).' }
if (-not $Install) { $Install = [guid]::NewGuid().ToString() }
$ts = [int64]((Get-Date).ToUniversalTime() - [datetime]'1970-01-01').TotalSeconds

# The fingerprint as the app makes one: sixteen hex digits of a SHA-256 over what the problem IS
# (here simply the kind, the category and the message — the same three give the same problem).
$sha = [Security.Cryptography.SHA256]::Create()
$fingerprint = ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes("$Kind|$Category|$Message")))).Replace('-', '').ToLower().Substring(0, 16)

$report = [ordered]@{
  schema      = 1
  kind        = $Kind
  category    = $Category
  message     = $Message
  detail      = 'Sent by server/errors/send-test-report.ps1. A path the server scrubs again: C:\Users\someone\model.fbx'
  fingerprint = $fingerprint
  ts          = $ts
  sent        = $ts
  session     = 'test-session'
  install     = $Install
  stack       = @('PoseStudio+0x1a2b3c', 'Qt6Core+0x4d5e6f')
  during      = @('import.figure')
  app         = [ordered]@{ version = $Version; kind = 'portable'; qt = '6.12.1'; build = 'release' }
  system      = [ordered]@{ os = 'windows'; os_version = 'Windows 11 Version 24H2'; arch = 'x86_64'
                            gpu = [ordered]@{ name = 'Test Graphics Card'; driver = '1.2.3' } }
  scene       = [ordered]@{ figures = 1; lights = 2 }
  log         = "[test] the end of the session's log would be here"
}
$body  = $report | ConvertTo-Json -Depth 6 -Compress
$bytes = [Text.Encoding]::UTF8.GetBytes($body)

$hmac = New-Object System.Security.Cryptography.HMACSHA256
$hmac.Key = [Text.Encoding]::UTF8.GetBytes($Key)
$sig = ([BitConverter]::ToString($hmac.ComputeHash($bytes))).Replace('-', '').ToLower()
if ($Tamper) { $sig = ('0' * 64) }

$headers = @{ 'X-PoseStudio-Signature' = $sig; 'User-Agent' = "PoseStudio/$Version (send-test-report.ps1)" }
try {
  $resp = Invoke-WebRequest -Uri $Url -Method Post -ContentType 'application/json' -Headers $headers -Body $bytes -UseBasicParsing
  "HTTP $($resp.StatusCode)   fingerprint=$fingerprint   install=$Install   tampered=$($Tamper.IsPresent)"
  $content = [string]$resp.Content
  if ($content) { "server says: $($content.Trim())" }
} catch {
  # (As in send-test-ping.ps1: where a 4xx / 5xx body is depends on the PowerShell that runs this.)
  $r = $_.Exception.Response
  if (-not $r) { throw }
  $text = ''
  if ($_.ErrorDetails -and $_.ErrorDetails.Message) {
    $text = [string]$_.ErrorDetails.Message
  } elseif ($r.PSObject.Methods['GetResponseStream']) {
    $text = (New-Object IO.StreamReader($r.GetResponseStream())).ReadToEnd()
  }
  "HTTP $([int]$r.StatusCode)   fingerprint=$fingerprint   install=$Install   tampered=$($Tamper.IsPresent)"
  "server says: $($text.Trim())"
}
