# The sweep comp (tests/ae/sweep_setup.jsx: each frame another combination of parameters, then frames that move),
# rendered on the CPU and on the GPU (CUDA) by aerender with MFR off, timed and judged (check_test9.py).
#   pwsh tests/ae/run_sweep.ps1 [-Fonts "<words>"] [-SkipSetup] [-Dump] [-Mfr OFF] [-Frames <dir>]
# Projects, logs and combos.txt (what each frame is): build/test/sweep. The frames (TIFF, 8 MB each, 71 x 2) go to
# -Frames, by default %LOCALAPPDATA%\fuchidory_test\sweep: the build drive has little room (12/10: it filled up).
# -Dump writes every render's input and result too (hundreds of MB): only with room for it. docs/13_ae_test_harness.md.
param([string]$Fonts = "TsukuGo;筑紫ゴシック",  # the text layers' font (FOT-TsukuGoPro-U), as in run_test9.ps1
      [switch]$SkipSetup, [int]$RenderTimeoutSec = 900, [switch]$Dump, [string]$Mfr = "OFF",
      [string]$Frames = (Join-Path $env:LOCALAPPDATA "fuchidory_test\sweep"))
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$out = Join-Path $root "build\test\sweep"
New-Item -ItemType Directory -Force $Frames | Out-Null
if (-not $SkipSetup) {
    $env:FUCHIDORY_AE_FONTS = $Fonts
    $env:FUCHIDORY_FRAMES_DIR = $Frames -replace '\\', '/'
    & (Join-Path $PSScriptRoot "run_jsx.ps1") -Jsx tests/ae/sweep_setup.jsx -Name sweep -TimeoutSec 400 -Expect "^done"
    $code = $LASTEXITCODE
    Remove-Item env:FUCHIDORY_AE_FONTS, env:FUCHIDORY_FRAMES_DIR -ErrorAction SilentlyContinue
    if ($code -ne 0) { Write-Host "SWEEP FAIL (setup)"; exit 1 }
}
$nf = [int]([regex]::Match((Get-Content (Join-Path $out "jsx.log") -Raw), "frames (\d+)").Groups[1].Value)
& (Join-Path $PSScriptRoot "render_pair.ps1") -Out $out -Frames $Frames -RenderTimeoutSec $RenderTimeoutSec -Dump:$Dump -Mfr $Mfr
& (Join-Path $root "tools\.venv\Scripts\python.exe") -I (Join-Path $PSScriptRoot "check_test9.py") $out $nf SWEEP $Frames
exit $LASTEXITCODE
