# tests/ae2probe: build the comps (setup.jsx, hidden AE) and render them with aerender, with the FD2Probe effects logging.
#   pwsh tests/ae2probe/run.ps1 [-Stage basic|upstream|item|param] [-SkipSetup]
# Needs dist/FD2ProbeSmart.aex and dist/FD2ProbeLegacy.aex (.\build.ps1 -Target FD2ProbeSmart / FD2ProbeLegacy).
# Only while the user's AE is closed. Out: build/test/ae2probe_<stage> (aep, logs); images and frames on C:
# (%LOCALAPPDATA%\fd2probe\<stage>\img, ...\frames\<stage>).
#   -Stage motion uses setup_motion.jsx (continuous motion, tools/fd2lab/xform_jitter.py). -Tag <t>: a variant of the same stage
#   (images in <stage><t>\img, log probe<t>.log; with -SkipSetup the saved aep is rendered again)
param([string]$Stage = "basic", [switch]$SkipSetup, [int]$RenderTimeoutSec = 600, [string]$Tag = "",
      [string]$Roi = "",   # FDPROBE_ROI for the override stage: keep | margin:N | box:t,l,b,r
      [string]$Ovs = "", [string]$Toff = "", [string]$Ds = "", [string]$Hook = "", [string]$Force = "", [string]$Plain = "", [string]$Allow3D = "", [string]$Tex = "", [string]$TexFull = "")   # FDPROBE_TEXFULL=1 asks the textures at scale 1, whole layer; FDPROBE_TEX=1 copies the 3D renderer's layer textures; FDPROBE_ALLOW3D=1 tries 3D continuously rasterized layers too; FDPROBE_PLAIN=1 clears the EffectInput root-node parameter; FDPROBE_HOOK=1 logs Rasterize2DGraph calls, FDPROBE_FORCE=1 forces the override; FDPROBE_OVS (override scale), FDPROBE_TOFF (render time shift, time units), FDPROBE_DS (downsample)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$name = "ae2probe_$Stage"
$out = Join-Path $root "build\test\$name"
$base = Join-Path $env:LOCALAPPDATA "fd2probe"
$assets = Join-Path $base "assets"; $frames = Join-Path $base "frames"; $img = Join-Path $base "$Stage$Tag\img"
$jsx = if ($Stage -eq "motion") { "tests/ae2probe/setup_motion.jsx" } else { "tests/ae2probe/setup.jsx" }
$py = Join-Path $root "tools\.venv\Scripts\python.exe"
New-Item -ItemType Directory -Force $assets, (Join-Path $frames $Stage), $img | Out-Null
& $py -I (Join-Path $PSScriptRoot "make_assets.py") $assets
if (-not $SkipSetup) {
    $env:FDPROBE_ASSETS = $assets -replace '\\', '/'; $env:FDPROBE_FRAMES = $frames -replace '\\', '/'
    $env:FDPROBE_STAGE = $Stage; $env:FDPROBE_SALT = [string](Get-Random -Minimum 1 -Maximum 999999)
    & (Join-Path $root "tests\ae\run_jsx.ps1") -Jsx $jsx -Name $name -TimeoutSec 400 -Expect "^done"
    $code = $LASTEXITCODE
    Remove-Item env:FDPROBE_ASSETS, env:FDPROBE_FRAMES, env:FDPROBE_STAGE, env:FDPROBE_SALT -ErrorAction SilentlyContinue
    if ($code -ne 0) { Write-Host "PROBE FAIL (setup)"; exit 1 }
}
. (Join-Path $root "tools\ae\ae_guard.ps1")
for ($w = 0; $w -lt 90 -and (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue); $w++) { Start-Sleep -Seconds 1 }
if (Get-Process AfterFX, aerender -ErrorAction SilentlyContinue) { throw "AfterFX/aerender is already running. Close it first." }
$null = Repair-AeCrashState
Get-ChildItem $img, (Join-Path $frames $Stage) -File -ErrorAction SilentlyContinue | Remove-Item -Confirm:$false
$sf = "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files"
$log = Join-Path $out "aerender$Tag.log"
$env:FDPROBE_LOG = Join-Path $out "probe$Tag.log"; $env:FDPROBE_DIR = $img -replace '\\', '/'
foreach ($kv in @(@("FDPROBE_ROI", $Roi), @("FDPROBE_OVS", $Ovs), @("FDPROBE_TOFF", $Toff), @("FDPROBE_DS", $Ds), @("FDPROBE_HOOK", $Hook), @("FDPROBE_FORCE", $Force), @("FDPROBE_PLAIN", $Plain), @("FDPROBE_ALLOW3D", $Allow3D), @("FDPROBE_TEX", $Tex), @("FDPROBE_TEXFULL", $TexFull))) {
    if ($kv[1]) { Set-Item "env:$($kv[0])" $kv[1] } else { Remove-Item "env:$($kv[0])" -ErrorAction SilentlyContinue } }
if (Test-Path $env:FDPROBE_LOG) { Remove-Item $env:FDPROBE_LOG }
$p = Start-Process -FilePath (Join-Path $sf "aerender.exe") -PassThru -NoNewWindow -RedirectStandardOutput $log `
    -ArgumentList @("-project", "`"$(Join-Path $out "probe_$Stage.aep")`"", "-mfr", "OFF", "100", "-v", "ERRORS_AND_PROGRESS")
if (-not $p.WaitForExit($RenderTimeoutSec * 1000)) {
    Write-Host "TIMEOUT: aerender did not finish in $RenderTimeoutSec s: ended"
    foreach ($k in @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" -ErrorAction SilentlyContinue)) { Stop-Process -Id $k.ProcessId -Force -ErrorAction SilentlyContinue }
    Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    $null = Repair-AeCrashState
}
Remove-Item env:FDPROBE_LOG, env:FDPROBE_DIR, env:FDPROBE_ROI, env:FDPROBE_OVS, env:FDPROBE_TOFF, env:FDPROBE_DS, env:FDPROBE_HOOK, env:FDPROBE_FORCE, env:FDPROBE_PLAIN, env:FDPROBE_ALLOW3D, env:FDPROBE_TEX, env:FDPROBE_TEXFULL -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 500
# keep the log beside the images (run_jsx.ps1 clears build/test/<name>/*.log on the next setup)
if (Test-Path (Join-Path $out "probe$Tag.log")) { Copy-Item (Join-Path $out "probe$Tag.log") (Join-Path $base "$Stage$Tag\probe.log") -Force }
$fs = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite'); $t = (New-Object IO.StreamReader($fs, [Text.Encoding]::GetEncoding(932))).ReadToEnd(); $fs.Close()
if ($t -match "aerender ERROR|Unable to receive") { Write-Host "WARNING: aerender reported an error" }
Write-Host ("aerender exit {0}, {1} progress lines, images {2}" -f $p.ExitCode, ([regex]::Matches($t, "\((\d+)\): ")).Count, @(Get-ChildItem $img -Filter *.f32).Count)
