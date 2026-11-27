param(
    [string]$LogPath = "<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild\module\build111\Logs.log",
    [switch]$Json,
    [string]$OutFile
)

$SymPass = [string][char]0x2705
$SymFail = [string][char]0x274C
$SymSkip = [char]::ConvertFromUtf32(0x1F533)
$SymUnknown = [string][char]0x23FA + [string][char]0xFE0F

$lines = Get-Content -LiteralPath $LogPath -Encoding utf8 -ErrorAction Stop
$printLines = @()
foreach ($line in $lines) {
    $idx = $line.IndexOf("print: ")
    if ($idx -ge 0) { $printLines += $line.Substring($idx + 7) }
}

$start = -1
for ($i = $printLines.Count - 1; $i -ge 0; $i--) {
    if ($printLines[$i] -match "Enhanced UNC Benchmark") { $start = $i; break }
}
if ($start -lt 0) { Write-Error "eUNC block not found in $LogPath"; exit 1 }

$block = $printLines[$start..($printLines.Count - 1)]
$entries = @()
foreach ($line in $block) {
    if ($line -match "^(?<sym>\S+)\s+(?<name>[A-Za-z0-9_]+)\s*$") {
        $sym = $Matches["sym"]; $name = $Matches["name"]
        $status = $null
        if ($sym -eq $SymPass) { $status = "pass" }
        elseif ($sym -eq $SymFail) { $status = "fail" }
        elseif ($sym -eq $SymUnknown) { $status = "unknown" }
        elseif ($sym -eq $SymSkip) { $status = "skip" }
        if ($status) {
            $cat = ($name -split "_")[0]
            $entries += [pscustomobject]@{ Name = $name; Status = $status; Category = $cat }
        }
    }
}

$total = $entries.Count
$pass = ($entries | Where-Object Status -eq "pass").Count
$fail = ($entries | Where-Object Status -eq "fail").Count
$unknown = ($entries | Where-Object Status -eq "unknown").Count
$skip = ($entries | Where-Object Status -eq "skip").Count

$byCat = $entries | Group-Object Category | ForEach-Object {
    $c = $_.Name
    $items = $_.Group
    $p = ($items | Where-Object Status -eq "pass").Count
    [pscustomobject]@{
        Category = $c
        Total = $items.Count
        Pass = $p
        Fail = ($items | Where-Object Status -eq "fail").Count
        Unknown = ($items | Where-Object Status -eq "unknown").Count
        Pct = if ($items.Count -gt 0) { [math]::Round(100.0 * $p / $items.Count, 1) } else { 0 }
    }
} | Sort-Object Category

$result = [pscustomobject]@{
    Total = $total
    Pass = $pass
    Fail = $fail
    Unknown = $unknown
    Skip = $skip
    ScorePct = if ($total -gt 0) { [math]::Round(100.0 * $pass / $total, 2) } else { 0 }
    Categories = $byCat
    Passed = ($entries | Where-Object Status -eq "pass" | Select-Object -ExpandProperty Name)
}

if ($Json) {
    $text = $result | ConvertTo-Json -Depth 5
    if ($OutFile) { Set-Content -LiteralPath $OutFile -Value $text -Encoding utf8 }
    $text
} else {
    "Total: {0}  Pass: {1}  Fail: {2}  Unknown: {3}  Skip: {4}" -f $total, $pass, $fail, $unknown, $skip
    "Score: {0}%" -f $result.ScorePct
    ""
    $byCat | Format-Table -AutoSize | Out-String
    if ($result.Passed.Count -gt 0) { "Passed: " + ($result.Passed -join ", ") }
}
