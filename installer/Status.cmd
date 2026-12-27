@echo off
REM Shows what of Flight Vector (for EDUP:Next) is installed. Changes nothing.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\Install-FlightVector.ps1" -Action Status %*
echo.
pause
