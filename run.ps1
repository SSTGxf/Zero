$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\zero.exe'
if (!(Test-Path $exe)) { throw 'Run .\build.cmd first.' }
$raw = & $exe --bench
if ($LASTEXITCODE -ne 0) { throw 'Benchmark failed' }
$r = $raw | ConvertFrom-Json
$n = $r.core_masks.Count
if ($r.pairs.Count -ne ($n * ($n-1)/2) -or $r.loads.Count -ne 5) { throw 'Incomplete report' }
$dir = Join-Path $PSScriptRoot 'results'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$file = Join-Path $dir ("zero-{0}.json" -f (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$raw | Set-Content -Path $file -Encoding utf8
"ZERO $($r.version)   $($r.cpu.Trim())"
"$n cores / $($r.threads) threads / $($r.l3.Count) L3 groups"
if ($r.fp32_gflops) {
    $f = $r.fp32_gflops
    "FP32 FMA (GFLOPS)    single $($f.single)    physical $($f.physical)    logical $($f.logical)"
} else { 'FP32 FMA skipped. Check --info for feature support.' }
$groups = @{}
foreach ($p in $r.pairs) {
    $a = $r.l3 | Where-Object { $_.mask -band ([long]1 -shl $p.a) }
    $b = $r.l3 | Where-Object { $_.mask -band ([long]1 -shl $p.b) }
    if (!$a -or !$b) { continue }
    $label = if ($a.mask -eq $b.mask) { 'Same L3' } else { 'Across L3' }
    $groups[$label] = @($groups[$label]) + $p.round_trip_ns
}
foreach ($key in $groups.Keys) {
    $v = @($groups[$key] | Where-Object { $null -ne $_ } | Sort-Object)
    $m = ($v[[int][math]::Floor(($v.Count-1)/2)] + $v[[int][math]::Floor($v.Count/2)]) / 2
    "$key median round trip    $([math]::Round($m,2)) ns ($($v.Count) pairs)"
}
$r.loads | Format-Table KiB,ns
"Saved $file"
