# AE's own Offset Paths / Trim Paths / Stroke on the test text's contours (tests/ae2ref/setup.jsx). Only while the user's AE is closed.
param([string]$Frames = (Join-Path $env:LOCALAPPDATA "fuchidory2_test\ref"))
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$env:FUCHIDORY_FRAMES_DIR = $Frames -replace '\\', '/'
& (Join-Path $root "tests\ae\run_jsx.ps1") -Jsx tests/ae2ref/setup.jsx -Name fd2ref -TimeoutSec 400 -Expect "^done"
if ($LASTEXITCODE -ne 0) { Write-Host "setup failed"; exit 1 }
for ($w = 0; $w -lt 90 -and (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue); $w++) { Start-Sleep -Seconds 1 }
if (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue) { throw "AfterFX/aerender is running" }
& "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files\aerender.exe" -project (Join-Path $root "build\test\fd2ref\ref.aep") -mfr OFF 100 -v ERRORS | Out-Host
exit $LASTEXITCODE
