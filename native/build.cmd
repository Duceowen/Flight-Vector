@echo off
REM Flight Vector DLL: runs the core tests, then builds build\d3d11_flightvector.dll.
REM Needs Visual Studio 2022's C++ tools (the same ones ED-UP's build uses). Writes build_standalone.log beside this script and each
REM step's compiler output to build\*.txt. (The first version sent vcvars64's output to the log too; its telemetry helper kept the
REM log open, so every later write failed and nothing was built.)
setlocal
set "HERE=%~dp0"
set "LOG=%~dp0build_standalone.log"
set "VSCMD_SKIP_SENDTELEMETRY=1"
echo [run] start %date% %time% > "%LOG%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo [run] STOP: vswhere.exe not found >> "%LOG%" & echo vswhere.exe not found; is Visual Studio 2022 installed? & pause & exit /b 1)
set "VS="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -version [17.0^,18.0^) -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo [run] STOP: no Visual Studio 2022 with C++ tools >> "%LOG%" & echo No Visual Studio 2022 with the C++ tools found. & pause & exit /b 1)
echo [run] Visual Studio: %VS% >> "%LOG%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
where cl >nul 2>&1 || (echo [run] STOP: vcvars64 did not put cl on the PATH >> "%LOG%" & echo vcvars64 failed. & pause & exit /b 1)
if not exist "%HERE%build" mkdir "%HERE%build"
cd /d "%HERE%build"
del /q fv_core_test.exe d3d11_flightvector.dll *.obj >nul 2>&1

echo Step 1 of 2: core tests...
cl /nologo /std:c++17 /EHsc /O2 /W4 "%HERE%fv_core_test.cpp" /Fe:fv_core_test.exe > cl_test.txt 2>&1
if not exist fv_core_test.exe (echo [run] STOP: the test did not compile, see build\cl_test.txt >> "%LOG%" & type cl_test.txt & goto fail)
fv_core_test.exe > test_run.txt 2>&1
set "RC=%errorlevel%"
type test_run.txt
type test_run.txt >> "%LOG%"
if not "%RC%"=="0" (echo [run] STOP: core tests failed >> "%LOG%" & goto fail)

echo Step 2 of 2: d3d11_flightvector.dll...
set "MH=%HERE%third_party\minhook\src"
cl /nologo /std:c++17 /EHsc /O2 /W3 /LD /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE "%HERE%fv_dll.cpp" "%MH%\buffer.c" "%MH%\hook.c" "%MH%\trampoline.c" "%MH%\hde\hde64.c" /Fe:d3d11_flightvector.dll /link /DEF:"%HERE%fv_exports.def" d3d11.lib user32.lib > cl_dll.txt 2>&1
type cl_dll.txt >> "%LOG%"
if not exist d3d11_flightvector.dll (echo [run] STOP: the DLL did not build, see build\cl_dll.txt >> "%LOG%" & type cl_dll.txt & goto fail)

echo [run] done: built d3d11_flightvector.dll %date% %time% >> "%LOG%"
echo.
echo Built: %HERE%build\d3d11_flightvector.dll
if not defined FV_NOPAUSE pause
exit /b 0

:fail
echo [run] STOPPED %date% %time% >> "%LOG%"
echo.
echo A step failed; see build_standalone.log and the build folder.
if not defined FV_NOPAUSE pause
exit /b 1
