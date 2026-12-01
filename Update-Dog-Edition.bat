@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\update_dog_edition.ps1" %*
set EXIT_CODE=%ERRORLEVEL%
echo.
if %EXIT_CODE% EQU 0 (
    echo Done.
) else if %EXIT_CODE% EQU 10 (
    echo Update available! Run Update-Dog-Edition.bat without --check / -CheckOnly to install it.
) else (
    echo Update exited with code %EXIT_CODE%. Check the output above.
)
pause
exit /b %EXIT_CODE%
