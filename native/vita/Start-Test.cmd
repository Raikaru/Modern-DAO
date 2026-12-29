@echo off
setlocal
powershell.exe -NoLogo -NoProfile -File "%~dp0Vita-Benchmark.ps1"
set "testResult=%errorlevel%"
echo.
if not "%testResult%"=="0" echo See Windows-Quickstart.txt for troubleshooting and manual transfer.
pause
exit /b %testResult%
