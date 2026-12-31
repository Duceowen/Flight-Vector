@echo off
REM Builds the DLL, then puts the release together in dist\FlightVector-EDUP-Next-<version>\ and dist\FlightVector-EDUP-Next-<version>.zip.
REM Needs Visual Studio 2022's C++ tools (for the DLL). Python is used for the plugin's tests when it is on the PATH.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0make_release.ps1" %*
echo.
pause
