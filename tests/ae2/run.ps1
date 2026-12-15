# Fuchidory2 in After Effects: tests/ae2/setup.jsx saves test_8 / 16 / 32.aep, aerender draws them on the CPU (MFR off),
# tests/ae2/check.py judges the frames. Only while the user's AE is closed (tools/ae/ae_guard.ps1 refuses otherwise).
#   pwsh tests/ae2/run.ps1 [-SkipSetup] [-Frames <dir>]
# Projects and logs: build/test/fd2. Frames (TIFF): -Frames, default %LOCALAPPDATA%\fuchidory2_test\frames (C: the build drive is small).
param([switch]$SkipSetup, [int]$RenderTimeoutSec = 1800, [string]$Fonts = "TsukuGo;筑紫ゴシック",
      [string]$Frames = (Join-Path $env:LOCALAPPDATA "fuchidory2_test\frames"))
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$out = Join-Path $root "build\test\fd2"
New-Item -ItemType Directory -Force $Frames | Out-Null
if (-not $SkipSetup) {
    $env:FUCHIDORY_AE_FONTS = $Fonts
    $env:FUCHIDORY_FRAMES_DIR = $Frames -replace '\\', '/'
    & (Join-Path $root "tests\ae\run_jsx.ps1") -Jsx tests/ae2/setup.jsx -Name fd2 -TimeoutSec 400 -Expect "^done"
    $code = $LASTEXITCODE
    Remove-Item env:FUCHIDORY_AE_FONTS, env:FUCHIDORY_FRAMES_DIR -ErrorAction SilentlyContinue
    if ($code -ne 0) { Write-Host "FD2 FAIL (setup)"; exit 1 }
}
. (Join-Path $root "tools\ae\ae_guard.ps1")
$sf = "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files"
$enc = [Text.Encoding]::GetEncoding(932)
$env:FUCHIDORY_CACHE_SALT = [guid]::NewGuid().ToString()
foreach ($b in 8, 16, 32) {
    for ($w = 0; $w -lt 90 -and (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue); $w++) { Start-Sleep -Seconds 1 }
    if (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue) { throw "AfterFX/aerender is already running. Close it first." }
    $null = Repair-AeCrashState
    Get-ChildItem -Path "$Frames\*" -Include "f${b}_*.tif" -ErrorAction SilentlyContinue | Remove-Item -Confirm:$false
    $log = Join-Path $out "aerender_$b.log"
    $env:FUCHIDORY2_LOG = Join-Path $out "plugin_$b.log"
    if (Test-Path $env:FUCHIDORY2_LOG) { Remove-Item $env:FUCHIDORY2_LOG }
    $p = Start-Process -FilePath (Join-Path $sf "aerender.exe") -PassThru -NoNewWindow -RedirectStandardOutput $log `
        -ArgumentList @("-project", "`"$(Join-Path $out "test_$b.aep")`"", "-mfr", "OFF", "100", "-v", "ERRORS_AND_PROGRESS")
    if (-not $p.WaitForExit($RenderTimeoutSec * 1000)) {
        Write-Host "TIMEOUT: aerender ($b bpc) did not finish in $RenderTimeoutSec s: ended"
        foreach ($k in @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" -ErrorAction SilentlyContinue)) { Stop-Process -Id $k.ProcessId -Force -ErrorAction SilentlyContinue }
        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
        $null = Repair-AeCrashState
    }
    Remove-Item env:FUCHIDORY2_LOG -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 500
    $fs = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite'); $t = (New-Object IO.StreamReader($fs, $enc)).ReadToEnd(); $fs.Close()
    if ($t -match "aerender ERROR|Unable to receive") { Write-Host "WARNING ($b bpc): aerender reported an error" }
    $total = [regex]::Match($t, "合計経過時間 : ([^\r\n]+)")
    Write-Host ("{0} bpc: {1} frames, render {2}, aerender exit {3}" -f $b, ([regex]::Matches($t, "\((\d+)\): ")).Count, $(if ($total.Success) { $total.Groups[1].Value } else { "(no total)" }), $p.ExitCode)
}
Remove-Item env:FUCHIDORY_CACHE_SALT -ErrorAction SilentlyContinue
& (Join-Path $root "tools\.venv\Scripts\python.exe") -I (Join-Path $PSScriptRoot "check.py") $out $Frames
exit $LASTEXITCODE
