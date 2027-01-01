# ZERO manifest scripts (Genesis Phase II Division II), PowerShell wrapper.
# Offline/synthetic only: creates, validates, compares manifests and runs
# the manifest-gated synthetic checksum. No physical benchmark is run.
#
# Examples:
#   .\scripts\zero-manifest.ps1 make --name gemm-f32-1024 --workload gemm-f32 `
#       --hardware-id ryzen-7-3800x --param m=1024 --param threads=8 `
#       --out build\gemm-f32-1024.json
#   .\scripts\zero-manifest.ps1 check build\gemm-f32-1024.json
#   .\scripts\zero-manifest.ps1 run --manifest build\gemm-f32-1024.json `
#       --hardware-id ryzen-7-3800x --out build\result.json
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateSet("make", "check", "run")]
    [string]$Command,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$Rest
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$script = switch ($Command) {
    "make"  { Join-Path $here "make_manifest.py" }
    "check" { Join-Path $here "check_manifest.py" }
    "run"   { Join-Path $here "run_synthetic.py" }
}
& python $script @Rest
exit $LASTEXITCODE
