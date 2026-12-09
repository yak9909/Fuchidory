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
    Get-ChildItem $out -Filter "${m}_*.tif" -ErrorAction SilentlyContinue | Remove-Item -Confirm:$false
    $log = Join-Path $out "aerender_$m.log"
    $env:FUCHIDORY_LOG = Join-Path $out "plugin_$m.log"
    if (Test-Path $env:FUCHIDORY_LOG) { Remove-Item $env:FUCHIDORY_LOG }
    if ($Dump) {
        $dd = Join-Path $out "dump_$m"
        if (Test-Path $dd) { Remove-Item $dd -Recurse -Force -Confirm:$false }
        New-Item -ItemType Directory -Force $dd | Out-Null
        $env:FUCHIDORY_DUMP = $dd
    }
    $p = Start-Process -FilePath (Join-Path $sf "aerender.exe") -PassThru -NoNewWindow -RedirectStandardOutput $log `
        -ArgumentList @("-project", "`"$(Join-Path $out "test_$m.aep")`"", "-mfr", $Mfr, "100", "-v", "ERRORS_AND_PROGRESS")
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
    $frames = ([regex]::Matches($t, "\((\d+)\): ")).Count
    Write-Host ("{0}: {1} frames, render {2} (MFR {3}; with OFF, render / frames = time per frame), aerender exit {4}" -f
        $m, $frames, $(if ($total.Success) { $total.Groups[1].Value } else { "(no total)" }), $Mfr, $p.ExitCode)
}
Remove-Item env:FUCHIDORY_CACHE_SALT -ErrorAction SilentlyContinue
& (Join-Path $root "tools\.venv\Scripts\python.exe") -I (Join-Path $PSScriptRoot "check_test9.py") $out
exit $LASTEXITCODE
