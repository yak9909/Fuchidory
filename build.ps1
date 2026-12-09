# Builds Fuchidory (Release, x64) with the VS 2022 Build Tools. Usage: .\build.ps1 [-Configure]
param([switch]$Configure, [string]$Target = '')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$cmd = Join-Path $root 'build_vs.cmd'
$args2 = @('/c', "`"$cmd`""); if ($Target) { $args2 += $Target }
$p = Start-Process -FilePath cmd.exe -ArgumentList $args2 -WorkingDirectory $root -NoNewWindow -PassThru `
  -RedirectStandardOutput (Join-Path $root 'build\out.txt') -RedirectStandardError (Join-Path $root 'build\err.txt')
$p.WaitForExit()   # not Start-Process -Wait: that also waits for leftover helpers (vctip.exe)
Get-Content (Join-Path $root 'build\out.txt') | Select-String -Pattern ': error|: warning|error MSB|-> ' | ForEach-Object { $_.Line.Trim() }
Get-Content (Join-Path $root 'build\err.txt') | Select-Object -Last 5
"exit $($p.ExitCode)"
exit $p.ExitCode
