# Export a whole analysed IDA database to text (tools/ida/ida_export.py): the index, then the decompilation in N
# parallel processes, each on its own copy of the database.
#   pwsh tools/ida/export_all.ps1 -Database <db.i64> -Out <dir> [-Shards 4] [-Python <python with idapro>]
param([Parameter(Mandatory)][string]$Database,[Parameter(Mandatory)][string]$Out, [int]$Shards = 4,
      [string]$Python = (Join-Path $env:LOCALAPPDATA "fd2ida\venv\Scripts\python.exe"))
$ErrorActionPreference = "Stop"
$script = Join-Path $PSScriptRoot "ida_export.py"
New-Item -ItemType Directory -Force $Out | Out-Null
$work = Join-Path $Out "_db"
$procs = @()
for ($k = 0; $k -le $Shards; $k++) {
    $d = Join-Path $work "s$k"; New-Item -ItemType Directory -Force $d | Out-Null
    $copy = Join-Path $d (Split-Path $Database -Leaf)
    if (-not (Test-Path $copy)) { Copy-Item $Database $copy }
    if ($k -eq $Shards) { $a = @("`"$script`"", "index", "`"$copy`"", "`"$Out`"") }
    else { $a = @("`"$script`"", "decompile", "`"$copy`"", "`"$Out`"", "$k", "$Shards") }
    $procs += Start-Process -FilePath $Python -ArgumentList $a -PassThru -NoNewWindow `
        -RedirectStandardOutput (Join-Path $Out "stdout_$k.txt") -RedirectStandardError (Join-Path $Out "stderr_$k.txt")
}
$t0 = Get-Date
foreach ($p in $procs) { $p.WaitForExit() }
"all done in {0:N0}s; exit codes {1}" -f ((Get-Date) - $t0).TotalSeconds, (($procs | % ExitCode) -join ",")
Get-ChildItem $Out -Filter "progress_*.log" | % { "$($_.Name): " + (Get-Content $_.FullName -Tail 2 | Select-Object -First 1) }
