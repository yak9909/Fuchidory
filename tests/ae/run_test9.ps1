# The user's test project, frames 0..8 on the CPU and on the GPU (CUDA), rendered by aerender with MFR off; timed and
# judged (check_test9.py). docs/13_ae_test_harness.md.
#   pwsh tests/ae/run_test9.ps1 [-Aep <path>] [-Fonts "<words>"] [-SkipSetup] [-Dump]
# 1. a copy of the project (the user's file is never opened: AE saves a changed project when it closes)
# 2. test9_setup.jsx in the hidden test AE saves test_cpu.aep / test_gpu.aep with the frames in the render queue
# 3. aerender renders each (-mfr OFF: "合計経過時間" / frames is the time per frame); plugin log per run
# 4. check_test9.py: each run rendered every frame without error, the CPU and GPU frames agree
param([string]$Aep = (Join-Path $env:USERPROFILE "Desktop\fuchidory_test.aep"),
      # the test AE's fonts besides AE's own (the text layers' fonts). Each word must be in the font's file name AND in
      # its GDI face names, English and Japanese (aefonts filters the font folders by file name and GDI's list by face
      # name): FOT-TsukuGoPro-U.otf = "FOT-TsukuGo Pro U" / "FOT-筑紫ゴシック Pro U", FOT-RaglanPunchStd-UB.otf =
      # "FOT-RaglanPunch Std UB" / "FOT-ラグランパンチ Std UB"
      [string]$Fonts = "TsukuGo;筑紫ゴシック;RaglanPunch;ラグランパンチ",
      [switch]$SkipSetup, [int]$RenderTimeoutSec = 600,
      [switch]$Dump,
      [string]$Mfr = "OFF")  # ON: several frames at once (P-04: safe under MFR?). Times are per frame only with OFF  # every render's parameters, input and result into <out>/dump_cpu, dump_gpu (FUCHIDORY_DUMP; fd_cli reads them)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$out = Join-Path $root "build\test\test9"
if (-not $SkipSetup) {
    $inDir = Join-Path $root "build\test\test9_in"
    New-Item -ItemType Directory -Force $inDir | Out-Null
    $copy = Join-Path $inDir "user_copy.aep"
    Copy-Item -LiteralPath (Resolve-Path -LiteralPath $Aep).Path $copy -Force
    $env:FUCHIDORY_USER_AEP = $copy -replace '\\', '/'
    $env:FUCHIDORY_AE_FONTS = $Fonts
    & (Join-Path $PSScriptRoot "run_jsx.ps1") -Jsx tests/ae/test9_setup.jsx -Name test9 -TimeoutSec 400 -Expect "^done"
    $code = $LASTEXITCODE
    Remove-Item env:FUCHIDORY_USER_AEP, env:FUCHIDORY_AE_FONTS -ErrorAction SilentlyContinue
    if ($code -ne 0) { Write-Host "TEST9 FAIL (setup)"; exit 1 }
}
& (Join-Path $PSScriptRoot "render_pair.ps1") -Out $out -RenderTimeoutSec $RenderTimeoutSec -Dump:$Dump -Mfr $Mfr
& (Join-Path $root "tools\.venv\Scripts\python.exe") -I (Join-Path $PSScriptRoot "check_test9.py") $out
exit $LASTEXITCODE
