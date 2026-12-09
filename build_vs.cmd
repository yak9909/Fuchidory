@echo off
set VSCMD_SKIP_SENDTELEMETRY=1
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set CMAKE="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
%CMAKE% -S . -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
if "%~1"=="" (%CMAKE% --build build --config Release -- /m /v:minimal /nr:false) else (%CMAKE% --build build --config Release --target %1 -- /m /v:minimal /nr:false)
if errorlevel 1 exit /b 1
