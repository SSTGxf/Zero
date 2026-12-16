$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\zero.exe'
$t = & $exe --test | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$t.self_test) { throw 'Self-test failed' }
$i = & $exe --info | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$i.cpu -or !$i.core_masks.Count -or $i.threads -lt $i.core_masks.Count) { throw 'Invalid topology' }
& $exe --invalid
if ($LASTEXITCODE -ne 2) { throw 'Invalid arguments should exit 2' }
& "$PSScriptRoot\run.ps1"
'ZERO tests passed'
