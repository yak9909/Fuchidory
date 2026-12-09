@echo off
rem Starts After Effects 2025 with Fuchidory's debug log on: one line per command and per render (time, thread, frame,
rem parameters' fingerprint, duration, errors) in logs\fuchidory_log.txt next to this project. Close AE first.
set "FD_LOGDIR=%~dp0..\..\logs"
if not exist "%FD_LOGDIR%" mkdir "%FD_LOGDIR%"
set "FUCHIDORY_LOG=%FD_LOGDIR%\fuchidory_log.txt"
echo Fuchidory log: %FUCHIDORY_LOG%
start "" "C:\Program Files\Adobe\Adobe After Effects 2025\Support Files\AfterFX.exe"
