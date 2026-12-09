# Builds tools/aefonts/aefonts.cpp -> build/aefonts/aefonts.dll (tests: AE started with few fonts; tools/ae/ae_bg.ps1
# loads it into the test AE only). Same compiler options as DupliX (tools/build.ps1 -Target aefonts).
#   pwsh tools/aefonts/build.ps1
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$vsPath = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
& (Join-Path $vsPath "Common7\Tools\Launch-VsDevShell.ps1") -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$o = Join-Path $root "build\aefonts"
New-Item -ItemType Directory -Force $o | Out-Null
cl /nologo /LD /O2 /EHsc /std:c++17 /utf-8 /W3 /MT /DUNICODE /D_UNICODE (Join-Path $PSScriptRoot "aefonts.cpp") `
    /Fo"$o\\" /Fe"$o\aefonts.dll" /link advapi32.lib
if ($LASTEXITCODE -ne 0) { throw "cl failed: aefonts ($LASTEXITCODE)" }
Get-Item (Join-Path $o "aefonts.dll") | Select-Object FullName, Length, LastWriteTime
