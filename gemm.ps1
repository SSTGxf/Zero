$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\zero.exe'
if (!(Test-Path $exe)) { throw 'Run .\build.cmd first.' }
$raw = & $exe --gemm
if ($LASTEXITCODE -ne 0) { throw 'GEMM failed' }
$r = $raw | ConvertFrom-Json
if (!$r.gemm) {
    if ($r.avx2 -and $r.fma -and $r.os_ymm) { throw 'Missing GEMM report' }
    'GEMM skipped. Requires AVX2, FMA and OS YMM support.'
    return
}
if ($r.gemm.size -ne 1024 -or !$r.gemm.runs.Count) { throw 'Incomplete benchmark' }
foreach ($run in $r.gemm.runs) {
    $rate = 2.0 * [math]::Pow($r.gemm.size,3) * $run.calls / $run.seconds / 1e9
    if ($run.trials_gflops.Count -ne 7 -or $run.seconds -lt 1 -or
        $run.median_gflops -le 0 -or [math]::Abs($rate - $run.sustained_gflops) -gt 0.02) {
        throw 'Invalid throughput accounting'
    }
}
$dir = Join-Path $PSScriptRoot 'results'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$file = Join-Path $dir ("gemm-{0}.json" -f (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$raw | Set-Content -Path $file -Encoding utf8
"ZERO Vector $($r.version)   $($r.cpu.Trim())   FP32 GEMM 1024 x 1024"
$r.gemm.runs | Format-Table workers,fixed_b,median_gflops,sustained_gflops,calls,seconds,@{Label='max_abs_error'; Expression={ '{0:E4}' -f $_.max_abs_error }}
"Saved $file"
