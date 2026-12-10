# Renders <Out>/test_cpu.aep and <Out>/test_gpu.aep with aerender, one after the other (docs/13_ae_test_harness.md).
# Used by run_test9.ps1 and run_sweep.ps1 after their setup script saved the two projects.
#   . render_pair.ps1 -Out <dir> [-RenderTimeoutSec 600] [-Dump] [-Mfr OFF]
# Per run: <Out>/aerender_<m>.log, plugin_<m>.log (FUCHIDORY_LOG), with -Dump every render's parameters, input and
# result in <Frames>/dump_<m> (FUCHIDORY_DUMP; fd_cli reads them). Prints frames and aerender's total time per run.
param([Parameter(Mandatory)][string]$Out, [int]$RenderTimeoutSec = 600, [switch]$Dump,
      [string]$Mfr = "OFF",  # ON: several frames at once. Times are per frame only with OFF
      [string]$Frames = "")  # where the projects write their frames (old ones are removed first); default $Out
$ErrorActionPreference = "Stop"
if (-not $Frames) { $Frames = $Out }
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
. (Join-Path $root "tools\ae\ae_guard.ps1")
$sf = "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files"
$enc = [Text.Encoding]::GetEncoding(932)  # aerender's log (Japanese AE)
# AE keeps rendered frames in its disk cache across runs: a new salt in the effect's cache key makes it render again
$env:FUCHIDORY_CACHE_SALT = [guid]::NewGuid().ToString()
foreach ($m in "cpu", "gpu") {
    # the setup's AE (or the last aerender) may still be closing: it took more than 30 s once (12/10)
    for ($w = 0; $w -lt 90 -and (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue); $w++) { Start-Sleep -Seconds 1 }
    if ($w -gt 0) { Write-Host "(${m}: waited $w s for AfterFX/aerender to end)" }
    $left = @(Get-CimInstance Win32_Process -Filter "Name='AfterFX.exe' OR Name='aerender.exe'")
    if ($left) {
        foreach ($l in $left) { Write-Host ("still running: {0} pid {1} started {2}: {3}" -f $l.Name, $l.ProcessId, $l.CreationDate, $l.CommandLine) }
        throw "AfterFX/aerender is already running. Close it first."
    }
    $null = Repair-AeCrashState
    Get-ChildItem -Path "$Frames\*" -Include "${m}_*.tif" -ErrorAction SilentlyContinue | Remove-Item -Confirm:$false
    $log = Join-Path $Out "aerender_$m.log"
    $env:FUCHIDORY_LOG = Join-Path $Out "plugin_$m.log"
    if (Test-Path $env:FUCHIDORY_LOG) { Remove-Item $env:FUCHIDORY_LOG }
    if ($Dump) {
        $dd = Join-Path $Frames "dump_$m"  # (beside the frames: with -Frames off the small build drive)
        if (Test-Path $dd) { Remove-Item $dd -Recurse -Force -Confirm:$false }
        New-Item -ItemType Directory -Force $dd | Out-Null
        $env:FUCHIDORY_DUMP = $dd
    }
    $p = Start-Process -FilePath (Join-Path $sf "aerender.exe") -PassThru -NoNewWindow -RedirectStandardOutput $log `
        -ArgumentList @("-project", "`"$(Join-Path $Out "test_$m.aep")`"", "-mfr", $Mfr, "100", "-v", "ERRORS_AND_PROGRESS")
    # a render can hang (DupliX 4.1): never wait forever
    if (-not $p.WaitForExit($RenderTimeoutSec * 1000)) {
        Write-Host "TIMEOUT: aerender ($m) did not finish in $RenderTimeoutSec s: ended"
        foreach ($k in @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" -ErrorAction SilentlyContinue)) { Stop-Process -Id $k.ProcessId -Force -ErrorAction SilentlyContinue }
        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
        $null = Repair-AeCrashState
    }
    Remove-Item env:FUCHIDORY_LOG, env:FUCHIDORY_DUMP -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 500  # aerender's child may still hold the redirected log
    $fs = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
    $t = (New-Object IO.StreamReader($fs, $enc)).ReadToEnd()
    $fs.Close()
    # aerender can exit 0 although its AE died ("Unable to receive"): read the log
    if ($t -match "aerender ERROR|Unable to receive") { Write-Host "WARNING ($m): aerender reported an error (AE host crashed?)" }
    $total = [regex]::Match($t, "合計経過時間 : ([^\r\n]+)")
    # (not $frames: PowerShell's names ignore case, and that would overwrite -Frames for the next run: 12/10, the GPU's
    # dumps went to a folder named after the CPU run's frame count)
    $nDone = ([regex]::Matches($t, "\((\d+)\): ")).Count
    Write-Host ("{0}: {1} frames, render {2} (MFR {3}; with OFF, render / frames = time per frame), aerender exit {4}" -f
        $m, $nDone, $(if ($total.Success) { $total.Groups[1].Value } else { "(no total)" }), $Mfr, $p.ExitCode)
}
Remove-Item env:FUCHIDORY_CACHE_SALT -ErrorAction SilentlyContinue
