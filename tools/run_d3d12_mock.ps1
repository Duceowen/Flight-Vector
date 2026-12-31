param([string]$Dll)
$ErrorActionPreference = 'Stop'
Remove-Item Env:NoDefaultCurrentDirectoryInExePath -ErrorAction SilentlyContinue
$n = "$PSScriptRoot\..\native"; $b = "$n\build"
$env:FV_NOPAUSE = 1
cmd /c "`"$n\build.cmd`"" | Select-Object -Last 14
if (-not (Test-Path "$b\d3d11_flightvector.dll")) { Get-Content "$b\cl_dll.txt","$b\cl_test.txt"; exit 1 }
$vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
cmd /c "call `"$vs`" >nul 2>&1 && cd /d `"$b`" && cl /nologo /std:c++17 /EHsc /O2 /W3 `"$n\fv_d3d12_test.cpp`" /Fe:fv_d3d12_test.exe /link d3d11.lib user32.lib winmm.lib && dumpbin /nologo /exports /imports d3d11_flightvector.dll | findstr /i `"D3D11 .dll`""
if (-not (Test-Path "$b\fv_d3d12_test.exe")) { exit 1 }
if (-not $Dll) { $Dll = "$b\d3d11_flightvector.dll" }   # -Dll: test another build
$procs = foreach ($m in 'root','table','copy','none','stop','rebase','hitch','zoom') {
  $d = "$b\mock_$m"; Remove-Item $d -Recurse -Force -ErrorAction SilentlyContinue
  New-Item -ItemType Directory "$d\edup-next-dxil" -Force | Out-Null
  Copy-Item $Dll "$d\d3d11.dll"; Copy-Item "$b\fv_d3d12_test.exe" $d
  New-Item -ItemType File "$d\XINPUT9_1_0.dll" | Out-Null
  Set-Content "$d\flight_vector.ini" "[publish]`nenabled=1`nmapping=Local\FV_Test_$m`n[probe]`nfov=67"
  Start-Process "$d\fv_d3d12_test.exe" $m -PassThru -NoNewWindow -RedirectStandardOutput "$d\out.txt"
}
$procs | Wait-Process -Timeout 40
foreach ($m in 'root','table','copy','none','stop','rebase','hitch','zoom') { Get-Content "$b\mock_$m\out.txt" }
