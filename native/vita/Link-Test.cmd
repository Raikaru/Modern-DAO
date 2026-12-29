@echo off
setlocal
powershell.exe -NoLogo -NoProfile -STA -File "%~dp0Vita-Benchmark.ps1" -Linked
set "testResult=%errorlevel%"
echo.
if not "%testResult%"=="0" echo See Windows-Quickstart.txt for troubleshooting.
pause
exit /b %testResult%
