@echo off
setlocal
cd /d "%~dp0"
python "%~dp0tools\update_slipstream.py" %*
set EXIT_CODE=%ERRORLEVEL%
echo.
if %EXIT_CODE% EQU 0 (
    echo Slipstream - Dog Edition is up to date and verified.
) else (
    echo Update exited with code %EXIT_CODE%. Check the output above.
)
pause
exit /b %EXIT_CODE%
