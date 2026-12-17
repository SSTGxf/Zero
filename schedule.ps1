param(
    [ValidateSet('schedule','tune','stress','compare')][string]$Action='schedule',
    [ValidatePattern('^(adaptive|dedicated|performance|balanced|gaming|[1-9]|1[0-6])$')][string]$Profile='adaptive',
    [ValidateSet('fixed','repack')][string]$Packing='repack',
    [ValidateRange(16,2048)][int]$Size=1024,
    [switch]$Sensors
)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\zero.exe'
if (!(Test-Path $exe)) { throw 'Run .\build.cmd first.' }
$dir = Join-Path $PSScriptRoot 'results'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$idString = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$file = Join-Path $dir "scheduler-$idString.json"
$parameters = @("--$($Action.ToLowerInvariant())",$Profile.ToLowerInvariant(),$Packing.ToLowerInvariant(),$Size)
$proc = Start-Process -FilePath $exe -ArgumentList $parameters -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -RedirectStandardOutput "$file.partial" -RedirectStandardError "$file.log" -PassThru
$samples = @()
if ($Sensors) {
    # Windows system counters and optional read-only LibreHardwareMonitor sensors.
    $paths = @('\System\Context Switches/sec','\Processor Information(_Total)\% Processor Performance','\Processor Information(_Total)\Processor Frequency')
    $readHardware = $true
    while (!$proc.HasExited) {
        $row = [ordered]@{ timestamp = (Get-Date).ToString('o') }
        try {
            $values = Get-Counter -Counter $paths -ErrorAction SilentlyContinue
            foreach ($sample in $values.CounterSamples) {
                if ($sample.Status -in 0,1) {
                    $row[($sample.Path -split '\\')[-1]] = $sample.CookedValue
                }
            }
        } catch { }
        if ($readHardware) {
            try {
                $devices = Get-CimInstance -Namespace root/LibreHardwareMonitor -ClassName Sensor -OperationTimeoutSec 2
                foreach ($item in $devices) {
                    if ($item.Identifier -match 'cpu' -and $item.SensorType -in 'Temperature','Power','Clock') {
                        $row[$item.Identifier] = $item.Value
                    }
                }
            } catch { $readHardware = $false }
        }
        if ($row.Count -gt 1) { $samples += [pscustomobject]$row }
        Start-Sleep -Milliseconds 400
    }
}
$proc.WaitForExit()
if ($proc.ExitCode -ne 0) { throw (Get-Content "$file.log" -Raw) }
$r = Get-Content "$file.partial" -Raw | ConvertFrom-Json
$s = $r.scheduler
if ($Action -eq 'compare') {
    if ($s.pairs_gflops.Count -ne 9 -or !$s.challenger.panel -or $s.size -ne $Size -or
        $s.baseline_gflops -le 0 -or $s.panel_gflops -le 0) {
        throw 'Incomplete paired comparison'
    }
} elseif (!$s -or $s.size -ne $Size -or $s.gflops -le 0 -or
    $s.lanes.Count -ne $s.selected.workers -or ($Action -eq 'stress' -and $s.seconds -lt 60)) {
    throw 'Incomplete scheduler report'
}
Move-Item -LiteralPath "$file.partial" -Destination $file
if ($samples.Count) { ConvertTo-Json -InputObject $samples | Set-Content "$file.sensors.json" }
elseif ($Sensors) { Write-Warning 'No optional counters or hardware sensors were available.' }
"ZERO $($r.version) | $($r.cpu.Trim()) | $Packing B | $Size x $Size"
if ($Action -eq 'compare') {
    $s.challenger | Format-Table
    $s | Format-Table baseline_gflops,panel_gflops,pair_gain_pct,wins
    "Saved $file"
    return
}
$s.selected | Format-Table
$s | Format-Table gflops,cv_pct,seconds,baseline_gflops,candidate_gflops,fallback,cache_hit
"Saved $file"
