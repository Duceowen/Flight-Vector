@echo off
REM Shows what of Flight Vector is installed and where ED-UP's chain points. Changes nothing.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\Install-FlightVector.ps1" -Action Status %*
echo.
pause
