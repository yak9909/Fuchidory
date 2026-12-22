# Fuchidory2 on moving layers (setup.jsx here): the border drawn from the layer's picture before its transform.
#   pwsh tests/ae2layer/run.ps1 [-SkipSetup] [-Tag x] [-Given] [-Mfr] [-Cases a,b] [-Bpc 8|16|32]
# -Given: the old way (the picture AE gives), to compare. -Mfr: multi-frame rendering on. Out: build/test/fd2layer (log
# plugin<tag>.log), frames %LOCALAPPDATA%\fuchidory2_test\layer<tag>. Only while the user's AE is closed.
param([switch]$SkipSetup, [string]$Tag = "", [switch]$Given, [switch]$Mfr, [string]$Cases = "", [int]$Bpc = 8, [int]$TimeoutSec = 900)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\.."); $out = Join-Path $root "build\test\fd2layer"
$base = Join-Path $env:LOCALAPPDATA "fuchidory2_test"; $frames = Join-Path $base "layer"; $assets = Join-Path $base "assets"
$py = Join-Path $root "tools\.venv\Scripts\python.exe"
New-Item -ItemType Directory -Force $frames, $assets | Out-Null
if (-not $SkipSetup) {
    & $py -I (Join-Path $root "tests\ae2probe\make_assets.py") $assets
    $env:FD2L_ASSETS = $assets -replace '\\', '/'; $env:FD2L_FRAMES = $frames -replace '\\', '/'; $env:FD2L_BPC = "$Bpc"; if ($Cases) { $env:FD2L_CASES = $Cases }
    & (Join-Path $root "tests\ae\run_jsx.ps1") -Jsx tests/ae2layer/setup.jsx -Name fd2layer -TimeoutSec 400 -Expect "^done"; $code = $LASTEXITCODE
    Remove-Item env:FD2L_ASSETS, env:FD2L_FRAMES, env:FD2L_CASES, env:FD2L_BPC -ErrorAction SilentlyContinue
    if ($code -ne 0) { Write-Host "FD2LAYER FAIL (setup)"; exit 1 }
}
. (Join-Path $root "tools\ae\ae_guard.ps1")
for ($w = 0; $w -lt 90 -and (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue); $w++) { Start-Sleep -Seconds 1 }
if (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue) { throw "AfterFX/aerender is already running. Close it first." }
$null = Repair-AeCrashState
Get-ChildItem "$frames\*.tif" -ErrorAction SilentlyContinue | Remove-Item -Confirm:$false
$env:FUCHIDORY_CACHE_SALT = [guid]::NewGuid().ToString(); $env:FUCHIDORY2_LOG = Join-Path $out "plugin$Tag.log"; if ($Given) { $env:FUCHIDORY2_GIVEN = "1" }
if (Test-Path $env:FUCHIDORY2_LOG) { Remove-Item $env:FUCHIDORY2_LOG }
$log = Join-Path $out "aerender$Tag.log"
$p = Start-Process -FilePath "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files\aerender.exe" -PassThru -NoNewWindow -RedirectStandardOutput $log `
    -ArgumentList @("-project", "`"$(Join-Path $out "layer.aep")`"", "-mfr", $(if ($Mfr) { "ON" } else { "OFF" }), "100", "-v", "ERRORS_AND_PROGRESS")
if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    Write-Host "TIMEOUT: aerender ended after $TimeoutSec s"
    foreach ($k in @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" -ErrorAction SilentlyContinue)) { Stop-Process -Id $k.ProcessId -Force -ErrorAction SilentlyContinue }
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = Repair-AeCrashState
}
Remove-Item env:FUCHIDORY2_LOG, env:FUCHIDORY_CACHE_SALT, env:FUCHIDORY2_GIVEN -ErrorAction SilentlyContinue
if ($Tag) { $dst = "$frames$Tag"; New-Item -ItemType Directory -Force $dst | Out-Null; Get-ChildItem "$dst\*.tif" | Remove-Item -Confirm:$false; Move-Item "$frames\*.tif" $dst }
Write-Host "aerender exit $($p.ExitCode), frames $(@(Get-ChildItem "$frames$Tag\*.tif").Count)"
& $py -I (Join-Path $PSScriptRoot "check.py") $out "plugin$Tag.log"
