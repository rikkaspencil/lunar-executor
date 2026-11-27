#requires -Version 5.1
<#
.SYNOPSIS
Audits first-party module sources for network destinations, telemetry, anti-debug and VMP.

.DESCRIPTION
Scans module/ (recursively, Dependencies/ and build output excluded) for:
  URL         http(s) URLs. Loopback addresses and documentation hosts are allowlisted.
              Every other destination is a DENY.
  WEBHOOK     Discord webhook endpoints. DENY.
  NET_SOCKET  raw socket / connect / resolver APIs. DENY.
  NET_HTTP    WinHTTP / InternetOpen / URLDownloadToFile / libcurl entry points. REVIEW
              (the executor ships an HTTP library for Luau, so this is expected but listed).
  ANTIDEBUG   debugger detection APIs. DENY.
  VMP         VMProtect / VMP markers. REVIEW (markers are opt-in no-ops in VMP.hpp).
  HARDPATH    hardcoded C:\Users\... style paths. DENY.
  DEBUGSINK   OutputDebugString logging. INFO only.
An optional suppression file at scripts/audit-allowlist.txt can allow specific matches:
each non-comment line is "<RULE_ID> <regex>" with an optional "# reason".
Writes out/audit-report.txt and out/audit-summary.json. Exits non-zero when a DENY is
found, unless -ReportOnly is passed.

.PARAMETER ModuleRoot
Directory to scan. Default: <repo>/module

.PARAMETER OutFile
Report path. Default: <repo>/out/audit-report.txt

.PARAMETER AllowlistFile
Suppression file. Default: <repo>/scripts/audit-allowlist.txt

.PARAMETER ReportOnly
Always exit 0 (the report still shows the verdict).

.PARAMETER FailOnReview
Also fail when REVIEW findings are present.
#>
[CmdletBinding()]
param(
    [string]$ModuleRoot,
    [string]$OutFile,
    [string]$AllowlistFile,
    [switch]$ReportOnly,
    [switch]$FailOnReview
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '_lib.ps1')

$repo = Get-RepoRoot
if (-not $ModuleRoot) { $ModuleRoot = Join-Path $repo 'module' }
if (-not $OutFile) { $OutFile = Join-Path (Join-Path $repo 'out') 'audit-report.txt' }
if (-not $AllowlistFile) { $AllowlistFile = Join-Path $PSScriptRoot 'audit-allowlist.txt' }
$ModuleRoot = (Resolve-Path -LiteralPath $ModuleRoot).Path

$sourceExtensions = @('.cpp', '.c', '.cc', '.cxx', '.hpp', '.h', '.hxx', '.inl', '.lua', '.asm')
$excludePattern = '[\\/]Dependencies[\\/]|[\\/]build[\\/]|[\\/]x64[\\/]|[\\/]obj[\\/]'

# ---------------------------------------------------------------- rules
$rules = New-Object System.Collections.Generic.List[object]
[void]$rules.Add(@{ id = 'URL'; severity = 'high'; description = 'external http(s) URL'; pattern = 'https?://[^\s"''<>()]+' })
[void]$rules.Add(@{ id = 'WEBHOOK'; severity = 'high'; description = 'Discord webhook endpoint'; pattern = 'discord(app)?\.com/api|/api/webhooks' })
[void]$rules.Add(@{ id = 'NET_SOCKET'; severity = 'high'; description = 'raw socket / resolver API'; pattern = '\b(WSAStartup|WSASocket[AW]?|getaddrinfo|inet_addr|inet_pton|gethostbyname)\s*\(|\bsocket\s*\(|\bconnect\s*\(' })
[void]$rules.Add(@{ id = 'NET_HTTP'; severity = 'review'; description = 'http transport API'; pattern = '\b(InternetOpen[AW]?|InternetOpenUrl[AW]?|InternetConnect[AW]?|InternetReadFile|HttpSendRequest[AW]?|WinHttpOpen|WinHttpConnect|WinHttpSendRequest|WinHttpReceiveResponse|WinHttpReadData|WinHttpQueryDataAvailable|URLDownloadToFile[AW]?|curl_easy_init|curl_easy_perform)\b' })
[void]$rules.Add(@{ id = 'ANTIDEBUG'; severity = 'high'; description = 'debugger detection API'; pattern = '\b(IsDebuggerPresent|CheckRemoteDebuggerPresent|NtQueryInformationProcess|NtSetInformationThread|ThreadHideFromDebugger|BeingDebugged|ProcessDebugPort|ProcessDebugFlags|ProcessDebugObjectHandle)\b' })
[void]$rules.Add(@{ id = 'VMP'; severity = 'review'; description = 'VMProtect / VMP marker'; pattern = '\bVMProtect(Begin|End|BeginMutate|EndMutate|BeginVirtualize|EndVirtualize|SDK)?\b|\bVMP_[A-Z0-9_]+\b|\bLUNAR_VMP[A-Z0-9_]*\b' })
[void]$rules.Add(@{ id = 'HARDPATH'; severity = 'high'; description = 'hardcoded user profile path'; pattern = '[A-Za-z]:[\\/]{1,2}Users[\\/]|[A-Za-z]:[\\/]{1,2}Documents and Settings[\\/]' })
[void]$rules.Add(@{ id = 'DEBUGSINK'; severity = 'info'; description = 'OutputDebugString logging'; pattern = '\bOutputDebugString[AW]?\b' })

$severityVerdict = @{ high = 'DENY'; review = 'REVIEW'; info = 'INFO' }

$docHosts = @(
    'learn.microsoft.com',
    'docs.microsoft.com',
    'developer.mozilla.org',
    'en.cppreference.com',
    'cppreference.com',
    'luau.org',
    'create.roblox.com',
    'doc.rust-lang.org',
    'docs.rs',
    'learn.microsoft.com'
)

$loopbackHosts = @('127.0.0.1', 'localhost', '[::1]', '::1')

# ------------------------------------------------------- suppressions file
$suppressions = New-Object System.Collections.Generic.List[object]
$suppressionWarnings = New-Object System.Collections.Generic.List[string]
if (Test-Path -LiteralPath $AllowlistFile) {
    $lineNo = 0
    foreach ($raw in [System.IO.File]::ReadAllLines($AllowlistFile)) {
        $lineNo++
        $line = $raw.Trim()
        if ($line.Length -eq 0) { continue }
        if ($line.StartsWith('#')) { continue }
        $reason = ''
        $hashIndex = $line.IndexOf('#')
        if ($hashIndex -gt 0) {
            $reason = $line.Substring($hashIndex + 1).Trim()
            $line = $line.Substring(0, $hashIndex).Trim()
        }
        if ($line -match '^(\S+)\s+(.+)$') {
            $ruleId = $Matches[1]
            $expr = $Matches[2]
            try {
                $rx = New-Object System.Text.RegularExpressions.Regex($expr)
                [void]$suppressions.Add(@{ rule = $ruleId; regex = $rx; reason = $reason; source = ($AllowlistFile + ':' + $lineNo) })
            } catch {
                [void]$suppressionWarnings.Add('bad suppression regex at line ' + $lineNo + ': ' + $expr)
            }
        } else {
            [void]$suppressionWarnings.Add('bad suppression line ' + $lineNo + ': ' + $raw)
        }
    }
}

function Test-UrlAllowed {
    param([string]$Url)
    $hostName = ''
    if ($Url -match '^[A-Za-z]+://([^/:?#]+)') { $hostName = $Matches[1].ToLowerInvariant() }
    if (-not $hostName) { return @{ allowed = $false; reason = 'no host' } }
    foreach ($h in $loopbackHosts) {
        if ($hostName -eq $h) { return @{ allowed = $true; reason = 'loopback' } }
    }
    foreach ($h in $docHosts) {
        if ($hostName -eq $h) { return @{ allowed = $true; reason = 'documentation host' } }
    }
    return @{ allowed = $false; reason = 'external destination' }
}

function Get-HitVerdict {
    param([string]$RuleId, [string]$Text)
    $meta = $null
    foreach ($r in $rules) {
        if ($r.id -eq $RuleId) { $meta = $r; break }
    }
    if (-not $meta) { return @{ verdict = 'REVIEW'; reason = 'unknown rule' } }

    if ($RuleId -eq 'URL') {
        $urlAllowed = Test-UrlAllowed -Url $Text
        if ($urlAllowed.allowed) { return @{ verdict = 'ALLOW'; reason = $urlAllowed.reason } }
        return @{ verdict = $severityVerdict['high']; reason = $urlAllowed.reason }
    }
    return @{ verdict = $severityVerdict[[string]$meta.severity]; reason = [string]$meta.description }
}

# ------------------------------------------------------------------- scan
$allFiles = @(Get-ChildItem -LiteralPath $ModuleRoot -Recurse -File -ErrorAction SilentlyContinue)
$sourceFiles = @($allFiles | Where-Object { $sourceExtensions -contains $_.Extension.ToLowerInvariant() } | Where-Object { $_.FullName -notmatch $excludePattern } | Sort-Object -Property FullName)
$skipped = $allFiles.Count - $sourceFiles.Count

$hits = New-Object System.Collections.Generic.List[object]
$unreadable = New-Object System.Collections.Generic.List[string]

foreach ($file in $sourceFiles) {
    $relative = $file.FullName.Substring($ModuleRoot.Length).TrimStart([char]92, [char]47)
    $lines = $null
    try {
        $lines = [System.IO.File]::ReadAllLines($file.FullName)
    } catch {
        [void]$unreadable.Add($relative)
        continue
    }
    $lineNo = 0
    foreach ($line in $lines) {
        $lineNo++
        if ($line.Length -eq 0) { continue }
        foreach ($rule in $rules) {
            $matches = [regex]::Matches($line, $rule.pattern)
            if ($matches.Count -eq 0) { continue }
            $seen = 0
            foreach ($m in $matches) {
                if ($seen -ge 20) { break }
                $seen++
                $text = $m.Value.Trim()
                if ($text.Length -gt 200) { $text = $text.Substring(0, 200) + '...' }
                $verdictInfo = Get-HitVerdict -RuleId $rule.id -Text $text
                $verdict = $verdictInfo.verdict
                $reason = $verdictInfo.reason
                foreach ($s in $suppressions) {
                    if ($verdict -eq 'ALLOW') { continue }
                    if ([string]$s.rule -ne [string]$rule.id) { continue }
                    if ($s.regex.IsMatch($text)) {
                        $verdict = 'ALLOW'
                        $reason = 'suppressed'
                        if ($s.reason) { $reason = 'suppressed: ' + $s.reason }
                        break
                    }
                }
                [void]$hits.Add((New-Object psobject -Property ([ordered]@{
                    rule = [string]$rule.id
                    verdict = $verdict
                    reason = $reason
                    path = $relative
                    line = $lineNo
                    text = $text
                })))
            }
        }
    }
}

$sorted = @($hits | Sort-Object -Property rule, path, line)

# ----------------------------------------------------------------- report
$reportLines = New-Object System.Collections.Generic.List[string]
[void]$reportLines.Add('executor-rebuild audit report')
[void]$reportLines.Add('generated:   ' + (Get-Date).ToString('o'))
[void]$reportLines.Add('repo:        ' + $repo)
[void]$reportLines.Add('module root: ' + $ModuleRoot)
[void]$reportLines.Add('files:       ' + $sourceFiles.Count + ' scanned, ' + $skipped + ' non-source/excluded skipped')
[void]$reportLines.Add('exclusions:  Dependencies, build, x64, obj')
[void]$reportLines.Add('suppressions: ' + $suppressions.Count + ' rule(s) from ' + $AllowlistFile)
foreach ($w in $suppressionWarnings) { [void]$reportLines.Add('warning:     ' + $w) }
foreach ($u in $unreadable) { [void]$reportLines.Add('warning:     unreadable file ' + $u) }
[void]$reportLines.Add('')
[void]$reportLines.Add('rules: URL, WEBHOOK, NET_SOCKET, NET_HTTP, ANTIDEBUG, VMP, HARDPATH, DEBUGSINK')
[void]$reportLines.Add('allowlist: loopback hosts, documentation hosts, scripts/audit-allowlist.txt')
[void]$reportLines.Add(('-' * 100))

$deny = @($sorted | Where-Object { $_.verdict -eq 'DENY' })
$review = @($sorted | Where-Object { $_.verdict -eq 'REVIEW' })
$allowed = @($sorted | Where-Object { $_.verdict -eq 'ALLOW' })
$info = @($sorted | Where-Object { $_.verdict -eq 'INFO' })

function Write-HitSection {
    param([string]$Title, $Items)
    if ($Items.Count -eq 0) { return }
    [void]$reportLines.Add('')
    [void]$reportLines.Add($Title + ' (' + $Items.Count + ')')
    foreach ($h in $Items) {
        [void]$reportLines.Add('  [' + $h.rule + '] ' + $h.path + ':' + $h.line + '  ' + $h.text)
        [void]$reportLines.Add('      reason: ' + $h.reason)
    }
}

Write-HitSection -Title 'DENY: unexpected destinations or instrumentation' -Items $deny
Write-HitSection -Title 'REVIEW: expected but inspect' -Items $review
Write-HitSection -Title 'ALLOW: loopback, documentation or suppressed' -Items $allowed
Write-HitSection -Title 'INFO: debug logging' -Items $info

[void]$reportLines.Add('')
[void]$reportLines.Add(('-' * 100))
[void]$reportLines.Add('SUMMARY')
foreach ($rule in $rules) {
    $ruleHits = @($sorted | Where-Object { $_.rule -eq $rule.id })
    $ruleDeny = @($ruleHits | Where-Object { $_.verdict -eq 'DENY' }).Count
    $ruleReview = @($ruleHits | Where-Object { $_.verdict -eq 'REVIEW' }).Count
    $ruleAllow = @($ruleHits | Where-Object { $_.verdict -eq 'ALLOW' }).Count
    $ruleInfo = @($ruleHits | Where-Object { $_.verdict -eq 'INFO' }).Count
    [void]$reportLines.Add(('  {0,-11} total={1,-4} deny={2,-4} review={3,-4} allow={4,-4} info={5}' -f $rule.id, $ruleHits.Count, $ruleDeny, $ruleReview, $ruleAllow, $ruleInfo))
}
[void]$reportLines.Add('')
[void]$reportLines.Add('  deny:   ' + $deny.Count)
[void]$reportLines.Add('  review: ' + $review.Count)
[void]$reportLines.Add('  allow:  ' + $allowed.Count)
[void]$reportLines.Add('  info:   ' + $info.Count)

$verdictText = 'PASS'
if ($deny.Count -gt 0) { $verdictText = 'FAIL' }
elseif ($review.Count -gt 0) { $verdictText = 'REVIEW' }
[void]$reportLines.Add('')
[void]$reportLines.Add('VERDICT: ' + $verdictText)

Ensure-Directory (Split-Path -Parent $OutFile) | Out-Null
Write-Utf8NoBom -Path $OutFile -Text (($reportLines -join [Environment]::NewLine) + [Environment]::NewLine)

# machine readable summary for ci.ps1
$summary = [ordered]@{
    schema = 1
    generatedAt = (Get-Date).ToString('o')
    moduleRoot = $ModuleRoot
    filesScanned = $sourceFiles.Count
    filesSkipped = $skipped
    suppressions = $suppressions.Count
    verdict = $verdictText
    counts = [ordered]@{ deny = $deny.Count; review = $review.Count; allow = $allowed.Count; info = $info.Count }
    denyByRule = [ordered]@{}
    report = $OutFile
}
foreach ($rule in $rules) {
    $summary.denyByRule[$rule.id] = @($sorted | Where-Object { $_.rule -eq $rule.id -and $_.verdict -eq 'DENY' }).Count
}
$summaryPath = Join-Path (Split-Path -Parent $OutFile) 'audit-summary.json'
Write-Utf8NoBom -Path $summaryPath -Text (($summary | ConvertTo-Json -Depth 8) + [Environment]::NewLine)

# ----------------------------------------------------------------- console
Write-Host ''
Write-Host ('audit: ' + $sourceFiles.Count + ' files scanned, ' + $deny.Count + ' deny, ' + $review.Count + ' review, ' + $allowed.Count + ' allow, ' + $info.Count + ' info')
foreach ($d in $deny) {
    Write-Host ('  DENY [' + $d.rule + '] ' + $d.path + ':' + $d.line + ' ' + $d.text)
}
Write-Host ('  report: ' + $OutFile)
Write-Host ('  summary: ' + $summaryPath)
Write-Host ('AUDIT ' + $verdictText)

$failed = $false
if ($deny.Count -gt 0) { $failed = $true }
if ($FailOnReview -and $review.Count -gt 0) { $failed = $true }
if ($ReportOnly) { $failed = $false }
if ($failed) { exit 1 }
exit 0
