@echo off
setlocal EnableExtensions DisableDelayedExpansion
echo Build private Vita area data from your Dragon Age Origins installation.
echo This will create or replace the six files in data next to these tools.
echo.
"%~dp0dao_tree_cache.exe" --build "%~1" "%~2" "%~3" "%~4"
set "status=%ERRORLEVEL%"
if not "%status%"=="0" echo See Windows-Converter.txt for troubleshooting.
if "%~1"=="" pause
exit /b %status%
