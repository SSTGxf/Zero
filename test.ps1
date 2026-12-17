$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\zero.exe'
$t = & $exe --test | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$t.self_test) { throw 'Self-test failed' }
if ($t.avx2 -and $t.fma -and $t.os_ymm -and $t.gemm_tests -ne 4) { throw 'Missing GEMM tests' }
$i = & $exe --info | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$i.cpu -or !$i.core_masks.Count -or $i.threads -lt $i.core_masks.Count) { throw 'Invalid topology' }
& $exe --invalid
if ($LASTEXITCODE -ne 2) { throw 'Invalid arguments should exit 2' }
& "$PSScriptRoot\run.ps1"
& "$PSScriptRoot\gemm.ps1"
if ($t.avx2 -and $t.fma -and $t.os_ymm) {
    if ($t.panel_tests -ne 56 -or $t.scheduler_tests -ne 96 -or !$t.math_tests) { throw 'Scheduler tests incomplete' }
    Push-Location $PSScriptRoot
    try {
        foreach ($action in '--tune','--schedule') {
            $report = & $exe $action gaming fixed 127 | ConvertFrom-Json
            $s = $report.scheduler
            if ($LASTEXITCODE -ne 0 -or !$s -or $s.cache_hit -ne ($action -eq '--schedule') -or
                $s.selected.workers -ne [math]::Min(2,$i.core_masks.Count) -or
                $s.samples_gflops.Count -ne 7 -or $s.lanes.Count -ne $s.selected.workers -or
                $s.max_abs_error -gt 0.001 -or $s.gflops -le 0) { throw 'Scheduler plan mismatch' }
            $rate = 2.0 * 127 * 127 * 127 * $s.calls / $s.seconds / 1e9
            if ([math]::Abs($rate - $s.gflops) -gt 0.02) { throw 'Invalid throughput' }
        }
        $comparison = & $exe --compare gaming repack 131 | ConvertFrom-Json
        $paired = $comparison.scheduler
        if ($LASTEXITCODE -ne 0 -or !$paired.challenger.panel -or $paired.pairs_gflops.Count -ne 9) {
            throw 'Paired validation failed'
        }
        foreach ($pair in $paired.pairs_gflops) {
            if ($pair.Count -ne 2 -or $pair[0] -le 0 -or $pair[1] -le 0) { throw 'Invalid batch rate' }
        }
        & $exe --schedule 17 fixed 127 | Out-Null
        if ($LASTEXITCODE -eq 0) { throw 'Invalid worker count accepted' }
    } finally { Pop-Location }
}
'ZERO tests passed'
