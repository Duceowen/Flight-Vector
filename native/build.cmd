@echo off
REM Flight Vector build: runs core tests, builds flightvector.dll + version.dll stub, and runs version.dll proxy tests.
setlocal
set "HERE=%~dp0"
set "LOG=%~dp0build_standalone.log"
set "VSCMD_SKIP_SENDTELEMETRY=1"
echo [run] start %date% %time% > "%LOG%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo [run] STOP: vswhere.exe not found >> "%LOG%" & echo vswhere.exe not found; is Visual Studio 2022 installed? & exit /b 1)
set "VS="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -version [17.0^,18.0^) -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo [run] STOP: no Visual Studio 2022 with C++ tools >> "%LOG%" & echo No Visual Studio 2022 with the C++ tools found. & exit /b 1)
echo [run] Visual Studio: %VS% >> "%LOG%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
where cl >nul 2>&1 || (echo [run] STOP: vcvars64 did not put cl on the PATH >> "%LOG%" & echo vcvars64 failed. & exit /b 1)
if not exist "%HERE%build" mkdir "%HERE%build"
cd /d "%HERE%build"
del /q fv_core_test.exe fv_version_proxy_test.exe fv_winmm_proxy_test.exe flightvector.dll version.dll winmm.dll *.obj >nul 2>&1

echo Step 1 of 6: core tests...
cl /nologo /std:c++17 /EHsc /O2 /W4 "%HERE%fv_core_test.cpp" /Fe:fv_core_test.exe > cl_test.txt 2>&1
if not exist fv_core_test.exe (echo [run] STOP: core test did not compile, see build\cl_test.txt >> "%LOG%" & type cl_test.txt & goto fail)
fv_core_test.exe > test_run.txt 2>&1
set "RC=%errorlevel%"
type test_run.txt
type test_run.txt >> "%LOG%"
if not "%RC%"=="0" (echo [run] STOP: core tests failed >> "%LOG%" & goto fail)

echo Step 2 of 6: flightvector.dll...
set "MH=%HERE%third_party\minhook\src"
cl /nologo /std:c++17 /EHsc /O2 /W3 /LD /DFV_STANDALONE_PAYLOAD /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE "%HERE%fv_dll.cpp" "%MH%\buffer.c" "%MH%\hook.c" "%MH%\trampoline.c" "%MH%\hde\hde64.c" /Fe:flightvector.dll /link user32.lib > cl_payload.txt 2>&1
type cl_payload.txt >> "%LOG%"
if not exist flightvector.dll (echo [run] STOP: flightvector.dll did not build, see build\cl_payload.txt >> "%LOG%" & type cl_payload.txt & goto fail)

echo Step 3 of 6: version.dll stub...
ml64 /nologo /c /Fo fv_version_stubs.obj "%HERE%fv_version_stubs.asm" > ml_proxy.txt 2>&1
type ml_proxy.txt >> "%LOG%"
if not exist fv_version_stubs.obj (echo [run] STOP: fv_version_stubs.asm did not assemble >> "%LOG%" & type ml_proxy.txt & goto fail)
cl /nologo /std:c++17 /O2 /W4 /LD /DUNICODE /D_UNICODE "%HERE%fv_version_proxy.cpp" fv_version_stubs.obj /Fe:version.dll /link /DEF:"%HERE%fv_version_proxy.def" kernel32.lib > cl_proxy.txt 2>&1
type cl_proxy.txt >> "%LOG%"
if not exist version.dll (echo [run] STOP: version.dll did not build, see build\cl_proxy.txt >> "%LOG%" & type cl_proxy.txt & goto fail)

echo Step 4 of 6: version.dll proxy tests...
cl /nologo /std:c++17 /EHsc /O2 /W4 /DUNICODE /D_UNICODE "%HERE%fv_version_proxy_test.cpp" /Fe:fv_version_proxy_test.exe > cl_proxy_test.txt 2>&1
if not exist fv_version_proxy_test.exe (echo [run] STOP: proxy test did not compile >> "%LOG%" & type cl_proxy_test.txt & goto fail)
fv_version_proxy_test.exe > proxy_test_run.txt 2>&1
set "RC=%errorlevel%"
type proxy_test_run.txt
type proxy_test_run.txt >> "%LOG%"
if not "%RC%"=="0" (echo [run] STOP: version.dll proxy tests failed >> "%LOG%" & goto fail)

echo Step 5: winmm.dll stub (loader used instead of version.dll)...
ml64 /nologo /c /Fo fv_winmm_stubs.obj "%HERE%fv_winmm_stubs.asm" > ml_winmm.txt 2>&1
type ml_winmm.txt >> "%LOG%"
if not exist fv_winmm_stubs.obj (echo [run] STOP: fv_winmm_stubs.asm did not assemble >> "%LOG%" & type ml_winmm.txt & goto fail)
cl /nologo /std:c++17 /O2 /W4 /LD /DUNICODE /D_UNICODE "%HERE%fv_winmm_proxy.cpp" fv_winmm_stubs.obj /Fe:winmm.dll /link /DEF:"%HERE%fv_winmm_proxy.def" kernel32.lib > cl_winmm.txt 2>&1
type cl_winmm.txt >> "%LOG%"
if not exist winmm.dll (echo [run] STOP: winmm.dll did not build, see build\cl_winmm.txt >> "%LOG%" & type cl_winmm.txt & goto fail)

echo Step 6: winmm.dll proxy tests...
cl /nologo /std:c++17 /EHsc /O2 /W4 /DUNICODE /D_UNICODE /I"%HERE%." "%HERE%fv_winmm_proxy_test.cpp" /Fe:fv_winmm_proxy_test.exe /link winmm.lib > cl_winmm_test.txt 2>&1
if not exist fv_winmm_proxy_test.exe (echo [run] STOP: winmm proxy test did not compile >> "%LOG%" & type cl_winmm_test.txt & goto fail)
mkdir "%TEMP%\fv_winmm_run" 2>nul
copy /y fv_winmm_proxy_test.exe "%TEMP%\fv_winmm_run\" >nul
copy /y winmm.dll "%TEMP%\fv_winmm_run\" >nul
copy /y flightvector.dll "%TEMP%\fv_winmm_run\" >nul
pushd "%TEMP%\fv_winmm_run"
fv_winmm_proxy_test.exe > "%HERE%build\winmm_test_run.txt" 2>&1
set "RC=%errorlevel%"
popd
type winmm_test_run.txt
type winmm_test_run.txt >> "%LOG%"
if not "%RC%"=="0" (echo [run] STOP: winmm.dll proxy tests failed >> "%LOG%" & goto fail)
echo [run] done: built flightvector.dll + version.dll %date% %time% >> "%LOG%"
echo.
echo Built: %HERE%build\version.dll and %HERE%build\flightvector.dll
if not defined FV_NOPAUSE pause
exit /b 0

:fail
echo [run] STOPPED %date% %time% >> "%LOG%"
echo.
echo A step failed; see build_standalone.log and the build folder.
if not defined FV_NOPAUSE pause
exit /b 1
