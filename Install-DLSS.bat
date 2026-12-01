@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
set "PS_SCRIPT=%SCRIPT_DIR%tools\install_dlss.ps1"
if not exist "%PS_SCRIPT%" set "PS_SCRIPT=%SCRIPT_DIR%install_dlss.ps1"

if "%~1"=="" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%PS_SCRIPT%"
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%PS_SCRIPT%" -SourcePath "%~1"
)
set EXIT_CODE=%ERRORLEVEL%
echo.
if not "%~2"=="--nopause" pause
exit /b %EXIT_CODE%
