@echo off
REM Removes Flight Vector and puts ED-UP's settings back as they were before the install.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\Install-FlightVector.ps1" -Action Uninstall %*
echo.
pause
