param([switch]$CheckOnly,[switch]$Fermi,[switch]$Fast)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $exe = '.\build\zero-gpu.exe'
    if (!(Test-Path $exe)) { throw 'Build with .\rt_gpu_build.cmd first.' }
    $mode = if ($Fermi) { '--fermi' } else { '--gpu' }
    $model = if ($Fermi) { 'NVIDIA GeForce GTX 570' } else { 'AMD Radeon RX 5700 XT' }
    $prefix = if ($Fermi) { 'gtx570' } else { 'radeon' }
    if ($Fast) {
        if (!$Fermi) { throw 'Use -Fast with -Fermi' }
        $mode += '-fast'
        $prefix += '-fast'
    }
    if ($CheckOnly) { $mode += '-check' }
    $raw = & $exe $mode
    if ($LASTEXITCODE -ne 0) { throw "GPU test exited with $LASTEXITCODE" }
    $result = $raw | ConvertFrom-Json
    if ($result.runs.Count -ne 12 -or $result.gpu -ne $model) {
        throw 'Incomplete benchmark or wrong adapter'
    }
    $rows = foreach ($r in $result.runs) {
        $pixels = $r.width * $r.width * 9 / 16
        if ($r.outliers -gt $pixels * .001 -or $r.mae -gt .15 -or
            [math]::Abs($r.cpu_rays - $r.gpu_rays) -gt .001 * $r.cpu_rays) { throw 'Output mismatch' }
        $row = [ordered]@{ Tris=$r.triangles; Width=$r.width; Pass=$r.pass; Outliers=$r.outliers }
        if (!$CheckOnly) {
            if ($r.trials.Count -ne 3) { throw 'Missing trial' }
            foreach ($device in 'cpu','gpu') {
                $rates = foreach ($trial in $r.trials) {
                    $m = $trial.$device
                    if ($m.frames -lt 10 -or $m.seconds -lt 1.25 -or
                        [math]::Abs($m.frames/$m.seconds - $m.fps) -gt .01) { throw 'Timer check failed' }
                    $m.fps
                }
                $row[$device] = [math]::Round(($rates | Sort-Object)[1],2)
            }
            $row['GPU_over_CPU'] = [math]::Round($row.gpu / $row.cpu,2)
        }
        [pscustomobject]$row
    }
    $file = "results\$prefix-$(Get-Date -Format yyyyMMdd-HHmmss-fff).json"
    $raw | Set-Content -Encoding utf8 $file
    "$($result.gpu) vs $($result.cpu_workers) CPU workers"
    $rows | Format-Table
    "Saved $file"
} finally { Pop-Location }
