$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $raw = & .\build\zero-gpu.exe --fermi-pairs
    if ($LASTEXITCODE -ne 0) { throw 'Fermi comparison failed' }
    $r = $raw | ConvertFrom-Json
    if ($r.device_id -ne 0x1081 -or $r.runs.Count -ne 12) { throw 'Wrong device or incomplete run' }
    $rows = foreach ($s in $r.runs) {
        if ($s.pairs.Count -ne 5) { throw 'Expected five pairs' }
        $wins = 0
        $changes = foreach ($trial in $s.pairs) {
            if ($trial.original -le 0 -or $trial.grouped -le 0) { throw 'Invalid rate' }
            if ($trial.grouped -gt $trial.original) { $wins++ }
            100 * ($trial.grouped / $trial.original - 1)
        }
        [pscustomobject]@{
            Triangles = $s.triangles
            Width = $s.width
            Pass = $s.pass
            Original = [math]::Round(($s.pairs.original | Sort-Object)[2],2)
            Grouped = [math]::Round(($s.pairs.grouped | Sort-Object)[2],2)
            MedianChangePct = [math]::Round(($changes | Sort-Object)[2],2)
            Wins = $wins
        }
    }
    $file = "results\fermi-pairs-$(Get-Date -Format yyyyMMdd-HHmmss-fff).json"
    $raw | Set-Content -Encoding utf8 $file
    $rows | Format-Table
    "Saved $file"
} finally { Pop-Location }
