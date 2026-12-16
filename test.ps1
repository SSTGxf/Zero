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
'ZERO tests passed'
