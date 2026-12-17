param([switch]$HD)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $exe = '.\build\zero-rt.exe'
    $checks = & $exe --test | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0 -or !$checks.deterministic -or $checks.rays_checked -ne 4096) {
        throw 'RT accuracy test failed'
    }
    $mode = if ($HD) { '--bench-hd' } else { '--bench' }
    $raw = & $exe $mode
    if ($LASTEXITCODE -ne 0) { throw 'Benchmark failed' }
    $report = $raw | ConvertFrom-Json
    $counts = @(1,4,6,$checks.physical_workers,$checks.logical_workers | Where-Object { $_ -le $checks.logical_workers } | Sort-Object -Unique)
    if ($report.runs.Count -ne $counts.Count * 3) { throw 'Incomplete benchmark' }
    foreach ($n in $counts) {
        foreach ($pass in 'primary','shadow','shaded') {
            $set = @($report.runs | Where-Object { $_.workers -eq $n -and $_.pass -eq $pass })
            if ($set.Count -ne 1) { throw "Missing $pass at $n cores" }
            $entry = $set[0]
            $rays = $entry.primary + $entry.shadow + $entry.reflections
            $expected = $rays * $entry.frames_s / 1e6
            if ($entry.seconds -lt 1 -or $entry.frames -lt 5 -or $entry.p95_ms -lt $entry.p50_ms -or
                [math]::Abs($entry.mrays_s - $expected) -gt .002 -or $rays -lt $report.width*$report.height -or
                ($pass -eq 'shaded' -and (!$entry.reflections -or !$entry.shadow))) {
                throw "Timing or accounting failed for $pass on $n workers"
            }
        }
    }
    New-Item -ItemType Directory -Path results -Force | Out-Null
    $file = "results\rt-$(Get-Date -Format yyyyMMdd-HHmmss-fff).json"
    $raw | Set-Content -Encoding utf8 $file
    $report.runs | Format-Table workers,pass,mrays_s,frames_s,p50_ms,p95_ms
    "ZERO RT checks passed. Saved $file"
} finally { Pop-Location }
