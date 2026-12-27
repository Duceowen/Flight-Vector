# Builds and packages a Flight Vector release (run through make_release.cmd).
$ErrorActionPreference = "Stop"
$Repo = Split-Path -Parent $PSScriptRoot
$Version = (Get-Content -LiteralPath (Join-Path $Repo "VERSION") -Raw).Trim()
$Name = "FlightVector-EDUP-Next-$Version"
$Dist = Join-Path $Repo "dist"
$Stage = Join-Path $Dist $Name

Write-Host "Flight Vector $Version release"
Write-Host ""
Write-Host "1. Building the DLL (native\build.cmd)..."
$env:FV_NOPAUSE = "1"
# Invoke the .cmd directly: a bare `cmd` can resolve to a Unix shim earlier on PATH (e.g. Miniforge's usr\bin\cmd),
# which hangs or fails instead of running the batch file. PowerShell runs .cmd files itself.
& (Join-Path $Repo 'native\build.cmd')
if ($LASTEXITCODE -ne 0) { throw "The DLL build failed; see native\build_standalone.log." }
$dll = Join-Path $Repo "native\build\d3d11_flightvector.dll"
if (-not (Test-Path -LiteralPath $dll)) { throw "No DLL at $dll." }

Write-Host ""
Write-Host "2. The plugin's tests..."
$py = Get-Command python -ErrorAction SilentlyContinue
if ($py) {
    & python (Join-Path $Repo "plugin\tests\run_tests.py")
    if ($LASTEXITCODE -ne 0) { throw "The plugin's tests failed." }
} else { Write-Host "   (python is not on the PATH: tests skipped)" }

Write-Host ""
Write-Host "3. Putting the release together in $Stage ..."
if (Test-Path -LiteralPath $Stage) { Remove-Item -LiteralPath $Stage -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $Stage "installer"), (Join-Path $Stage "files\game"), (Join-Path $Stage "files\edmc\Flight Vector") | Out-Null
foreach ($f in @("README.md", "LICENSE", "CHANGELOG.md", "THIRD_PARTY_NOTICES.md")) { Copy-Item -LiteralPath (Join-Path $Repo $f) -Destination $Stage }
Copy-Item -LiteralPath (Join-Path $Repo "docs") -Destination (Join-Path $Stage "docs") -Recurse
foreach ($f in @("Install.cmd", "Uninstall.cmd", "Status.cmd")) { Copy-Item -LiteralPath (Join-Path $Repo "installer\$f") -Destination $Stage }
Copy-Item -LiteralPath (Join-Path $Repo "installer\Install-FlightVector.ps1") -Destination (Join-Path $Stage "installer")
# EDUP:Next has no setting that names a DLL to load: the game loads this one by the name d3d11.dll.
Copy-Item -LiteralPath $dll -Destination (Join-Path $Stage "files\game\d3d11.dll")
Copy-Item -LiteralPath (Join-Path $Repo "native\flight_vector.ini") -Destination (Join-Path $Stage "files\game")
Get-ChildItem -LiteralPath (Join-Path $Repo "plugin\Flight Vector") -Filter "*.py" -File |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $Stage "files\edmc\Flight Vector") }

$zip = Join-Path $Dist "$Name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
# Windows PowerShell's Compress-Archive writes "\" into entry names, which other unzip tools mishandle: write the zip with "/".
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
try {
    Get-ChildItem -LiteralPath $Stage -Recurse -File | ForEach-Object {
        $entry = $Name + "/" + $_.FullName.Substring($Stage.Length + 1).Replace("\", "/")
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $entry, [System.IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $archive.Dispose() }
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
"$hash  $Name.zip" | Set-Content -LiteralPath "$zip.sha256" -Encoding ASCII
Write-Host ""
Write-Host "Done: $zip"
Write-Host "SHA-256: $hash"
