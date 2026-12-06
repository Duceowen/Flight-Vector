@echo off
REM Installs Flight Vector: the DLL into your Elite Dangerous folder (chained through ED-UP) and the plugin into EDMC.
REM Close Elite Dangerous first. Runs installer\Install-FlightVector.ps1; see the README for what it changes.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\Install-FlightVector.ps1" -Action Install %*
echo.
pause
