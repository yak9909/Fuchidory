# Asks the running After Effects' Fuchidory to write its next renders (parameters, input, result) to the capture folder
# (src/host/fd_capture.h). Usage: .\capture.ps1 [-Count 8] [-Clear]
#   -Count N  number of renders to write (every Fuchidory instance on the layer counts)
#   -Clear    delete earlier captures first
# Then make AE draw again (change a value, move the time indicator, or Edit > Purge > All Memory).
param([int]$Count = 8, [switch]$Clear)
$dir = if ($env:FUCHIDORY_CAPTURE_DIR) { $env:FUCHIDORY_CAPTURE_DIR } else { Join-Path $env:LOCALAPPDATA 'Fuchidory\capture' }
New-Item -ItemType Directory -Force $dir | Out-Null
if ($Clear) { Get-ChildItem $dir -File | Remove-Item -Force }
Remove-Item (Join-Path $dir 'request_done.txt') -ErrorAction SilentlyContinue
Set-Content -Path (Join-Path $dir 'request.txt') -Value "count $Count" -Encoding ascii
"capture requested ($Count renders): $dir"
