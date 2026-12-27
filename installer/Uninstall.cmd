@echo off
REM Removes Flight Vector (for EDUP:Next) and puts back any d3d11.dll it replaced.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\Install-FlightVector.ps1" -Action Uninstall %*
echo.
pause
