<#
.SYNOPSIS
    Installs, uninstalls or checks Flight Vector for EDUP:Next: the game part (a d3d11.dll) and the EDMC plugin.

.DESCRIPTION
    Install:
      1. Finds your Elite Dangerous game folder (Steam, Epic or Frontier launcher), or uses -GameDir.
      2. Checks EDUP:Next is installed there (XINPUT9_1_0.dll and the edup-next-dxil folder).
      3. Copies Flight Vector's d3d11.dll and flight_vector.ini into the game folder. A d3d11.dll that is not Flight Vector's is
         only replaced if you agree; it is renamed, not deleted, and Uninstall puts it back.
      4. Copies the "Flight Vector" plugin folder into EDMC's plugins folder (your saved plugin settings are kept).
    What it did is recorded in flight_vector_next_install.json in the game folder, which Uninstall uses. No EDUP:Next or ED-UP
    file or setting is changed.

    For ED-UP (the DirectX 11 version), use the normal Flight Vector release instead.

.EXAMPLE
    .\Install-FlightVector.ps1 -Action Install
.EXAMPLE
    .\Install-FlightVector.ps1 -Action Install -GameDir "D:\Games\Steam\steamapps\common\Elite Dangerous\Products\elite-dangerous-odyssey-64"
.EXAMPLE
    .\Install-FlightVector.ps1 -Action Uninstall
#>
[CmdletBinding()]
param(
    [ValidateSet("Install", "Uninstall", "Status")]
    [string]$Action = "Install",
    # The folder that holds EliteDangerous64.exe (...\Products\elite-dangerous-odyssey-64). Found automatically when left out.
    [string]$GameDir = "",
    # EDMC's plugins folder. Default: %LOCALAPPDATA%\EDMarketConnector\plugins.
    [string]$PluginsDir = "",
    # Only the DLL part, or only the EDMC plugin part.
    [switch]$DllOnly,
    [switch]$PluginOnly,
    # Say what would be done, change nothing.
    [switch]$DryRun,
    # Answer yes to the questions (for scripted use).
    [switch]$Yes
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2

$Version   = "0.2.0-next.1"
$GameExe   = "EliteDangerous64.exe"
$DllName   = "d3d11.dll"
$OurIni    = "flight_vector.ini"
$Record    = "flight_vector_next_install.json"   # not the DirectX 11 version's record: the two are kept apart
$PluginDirName = "Flight Vector"

# Like Join-Path, but never checks that the drive exists (a Steam library on a drive that is gone must not stop the install).
function PathJoin([string]$a, [string]$b) { return [System.IO.Path]::Combine($a, $b) }

$Root      = Split-Path -Parent $PSScriptRoot
$FilesGame = PathJoin $Root "files\game"
$FilesPlug = PathJoin $Root "files\edmc\$PluginDirName"

function Say([string]$text)  { Write-Host $text }
function Good([string]$text) { Write-Host $text -ForegroundColor Green }
function Warn([string]$text) { Write-Host $text -ForegroundColor Yellow }
function Fail([string]$text) { Write-Host ""; Write-Host $text -ForegroundColor Red; exit 1 }

function Ask([string]$question) {
    if ($Yes) { return $true }
    $answer = Read-Host "$question [y/N]"
    return $answer -match '^\s*(y|yes)\s*$'
}

# ---- INI text (keeps the file's encoding, byte-order mark and line endings) --------------------------------------------

function Read-Ini([string]$path) {
    $bytes = [System.IO.File]::ReadAllBytes($path)
    $bom = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
    $start = 0
    if ($bom) { $start = 3 }
    $text = (New-Object System.Text.UTF8Encoding($false)).GetString($bytes, $start, $bytes.Length - $start)
    return @{ Text = $text; Bom = $bom }
}

function Get-IniKey([string]$text, [string]$section, [string]$key) {
    $sec = $null
    foreach ($line in ($text -split "\r?\n")) {
        if ($line -match '^\s*\[([^\]]+)\]\s*$') { $sec = $Matches[1].Trim().ToLower(); continue }
        if ($sec -eq $section -and $line -match ('^\s*' + [regex]::Escape($key) + '\s*=(.*)$')) {
            return ($Matches[1] -split ';')[0].Trim()
        }
    }
    return ""
}

# ---- finding things ---------------------------------------------------------------------------------------------------

function Get-ProductLeaves([string]$root) {
    $out = @()
    $products = PathJoin $root "Products"
    if (Test-Path -LiteralPath $products) {
        foreach ($leaf in Get-ChildItem -LiteralPath $products -Directory -ErrorAction SilentlyContinue) {
            if (Test-Path -LiteralPath (PathJoin $leaf.FullName $GameExe)) { $out += $leaf.FullName }
        }
    }
    return $out
}

function Get-SteamLibraries {
    $libs = @()
    $steam = $null
    foreach ($key in @("HKCU:\Software\Valve\Steam", "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam", "HKLM:\SOFTWARE\Valve\Steam")) {
        try {
            $props = Get-ItemProperty -Path $key -ErrorAction Stop
            foreach ($name in @("SteamPath", "InstallPath")) {
                if ($props.PSObject.Properties.Name -contains $name -and $props.$name) { $steam = ($props.$name -replace '/', '\'); break }
            }
            if ($steam) { break }
        } catch { }
    }
    if (-not $steam) { return $libs }
    $libs += $steam
    $vdf = PathJoin $steam "steamapps\libraryfolders.vdf"
    if (Test-Path -LiteralPath $vdf) {
        foreach ($line in Get-Content -LiteralPath $vdf) {
            if ($line -match '^\s*"path"\s*"(.+)"\s*$') { $libs += ($Matches[1] -replace '\\\\', '\') }
        }
    }
    return $libs | Select-Object -Unique
}

function Find-GameDirs {
    $roots = @()
    foreach ($lib in Get-SteamLibraries) { $roots += (PathJoin $lib "steamapps\common\Elite Dangerous") }
    $roots += "C:\Program Files\Epic Games\EliteDangerous"
    $roots += "C:\Program Files (x86)\Epic Games\EliteDangerous"
    if ($env:LOCALAPPDATA) { $roots += (PathJoin $env:LOCALAPPDATA "Frontier_Developments") }
    $roots += "C:\Program Files (x86)\Frontier"
    $roots += "C:\Program Files (x86)\Frontier\EDLaunch"
    $roots += "C:\Program Files\Frontier"
    $found = @()
    foreach ($r in $roots) { if (Test-Path -LiteralPath $r) { $found += Get-ProductLeaves $r } }
    return $found | Select-Object -Unique
}

function Test-EdupNext([string]$game) {
    return (Test-Path -LiteralPath (PathJoin $game "XINPUT9_1_0.dll")) -and (Test-Path -LiteralPath (PathJoin $game "edup-next-dxil"))
}

function Test-OurDll([string]$path) {
    # Is this d3d11.dll one of Flight Vector's? By the line it writes at the top of its log (every version has it).
    if (-not (Test-Path -LiteralPath $path)) { return $false }
    if ((Get-Item -LiteralPath $path).Length -gt 4MB) { return $false }
    $text = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($path))
    return $text.Contains("Flight Vector %s started in")
}

function Test-GameRunning {
    return [bool](Get-Process -Name "EliteDangerous64" -ErrorAction SilentlyContinue)
}

function Test-EdmcRunning {
    return [bool](Get-Process -Name "EDMarketConnector" -ErrorAction SilentlyContinue)
}

function Resolve-GameDir {
    if ($GameDir) {
        $g = $GameDir.TrimEnd('\')
        if (-not (Test-Path -LiteralPath (PathJoin $g $GameExe))) {
            Fail "$g does not hold $GameExe. Point -GameDir at the folder with the game's exe in it (...\Products\elite-dangerous-odyssey-64)."
        }
        return $g
    }
    $found = @(Find-GameDirs)
    if ($found.Count -eq 0) {
        Say "Could not find Elite Dangerous automatically."
        $typed = Read-Host "Paste the path of the folder that holds $GameExe (...\Products\elite-dangerous-odyssey-64)"
        $typed = $typed.Trim().Trim('"').TrimEnd('\')
        if (-not $typed -or -not (Test-Path -LiteralPath (PathJoin $typed $GameExe))) { Fail "That folder does not hold $GameExe." }
        return $typed
    }
    # Prefer the folders EDUP:Next is installed in.
    $withEdup = @($found | Where-Object { Test-EdupNext $_ })
    $list = $found
    if ($withEdup.Count -gt 0) { $list = $withEdup }
    if ($list.Count -eq 1) { return $list[0] }
    if ($Yes) { Fail ("More than one game folder found; name one with -GameDir:`n  " + ($list -join "`n  ")) }
    Say "More than one Elite Dangerous game folder was found:"
    for ($i = 0; $i -lt $list.Count; $i++) { Say ("  {0}) {1}" -f ($i + 1), $list[$i]) }
    $pick = Read-Host "Which one? (number)"
    $n = 0
    if (-not [int]::TryParse($pick, [ref]$n) -or $n -lt 1 -or $n -gt $list.Count) { Fail "No folder chosen." }
    return $list[$n - 1]
}

function Resolve-PluginsDir {
    if ($PluginsDir) { return $PluginsDir.TrimEnd('\') }
    return (PathJoin $env:LOCALAPPDATA "EDMarketConnector\plugins")
}

function Save-Record([string]$game, $rec) {
    $path = PathJoin $game $Record
    ($rec | ConvertTo-Json -Depth 5) | Set-Content -LiteralPath $path -Encoding UTF8
}

function ConvertTo-Hash($obj) {
    if ($null -eq $obj) { return $null }
    if ($obj -is [System.Management.Automation.PSCustomObject]) {
        $h = [ordered]@{}
        foreach ($p in $obj.PSObject.Properties) { $h[$p.Name] = ConvertTo-Hash $p.Value }
        return $h
    }
    return $obj
}

function Load-Record([string]$game) {
    # The install record as an ordered hashtable (keys: version, moved_dll, previous_ini, installed), or $null.
    $path = PathJoin $game $Record
    if (-not (Test-Path -LiteralPath $path)) { return $null }
    return (ConvertTo-Hash (Get-Content -LiteralPath $path -Raw | ConvertFrom-Json))
}

function Get-Key($hash, [string]$key) {
    if ($hash -and $hash.Contains($key)) { return $hash[$key] }
    return $null
}

# ---- actions ----------------------------------------------------------------------------------------------------------

function Install-Dll([string]$game) {
    $src = PathJoin $FilesGame $DllName
    $srcIni = PathJoin $FilesGame $OurIni
    foreach ($f in @($src, $srcIni)) { if (-not (Test-Path -LiteralPath $f)) { Fail "The release is missing $f. Download the release zip again." } }
    if (-not (Test-EdupNext $game)) {
        Fail ("EDUP:Next does not look installed in`n  $game`n(XINPUT9_1_0.dll and the edup-next-dxil folder are not both there). Install EDUP:Next " +
              "first, then run this again. If you use ED-UP, the DirectX 11 version, get the normal Flight Vector release instead.")
    }
    Say "EDUP:Next:          found"
    if (Test-Path -LiteralPath (PathJoin $game "edup-next.disable")) {
        Warn "Note: edup-next.disable is in the game folder, so EDUP:Next is switched off. Flight Vector for EDUP:Next needs it on."
    }
    $dst = PathJoin $game $DllName
    $iniPath = PathJoin $game $OurIni
    $rec = Load-Record $game
    $foreign = (Test-Path -LiteralPath $dst) -and -not (Test-OurDll $dst)
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $moved = "$DllName.pre-flightvector-$stamp.bak"

    Say ""
    if ($foreign) {
        Warn "The game folder has a d3d11.dll that is not Flight Vector's (ED-UP, ReShade, EDHM or 3Dmigoto, for example)."
        Warn "Flight Vector for EDUP:Next has to take that name. EDUP:Next's README also asks for ED-UP and other d3d11.dll mods to be uninstalled."
        Say  "Will rename the old one to $moved (Uninstall puts it back)"
    }
    Say "Will copy  $DllName and $OurIni  ->  $game"
    if ($DryRun) { return }
    if ($foreign) {
        if (-not (Ask "Rename the old d3d11.dll and go on?")) { Fail "Stopped. Nothing was changed." }
        Rename-Item -LiteralPath $dst -NewName $moved
    }

    # The first install remembers what was there; an update keeps that memory.
    if (-not $rec) { $rec = [ordered]@{ version = $Version; moved_dll = ""; previous_ini = ""; installed = "" } }
    if ($foreign) { $rec["moved_dll"] = $moved }
    $rec["version"] = $Version
    $rec["installed"] = (Get-Date -Format "yyyy-MM-dd HH:mm:ss")
    if ((Test-Path -LiteralPath $iniPath) -and -not (Test-Path -LiteralPath (PathJoin $game $Record))) {
        $oldIni = "$OurIni.pre-flightvector-$stamp.bak"
        Copy-Item -LiteralPath $iniPath -Destination (PathJoin $game $oldIni)
        $rec["previous_ini"] = $oldIni
    }
    Save-Record $game $rec          # before the files, so Uninstall can always undo what was moved
    Copy-Item -LiteralPath $src -Destination $dst -Force
    Copy-Item -LiteralPath $srcIni -Destination $iniPath -Force
    foreach ($f in @($dst, $iniPath)) { try { Unblock-File -LiteralPath $f } catch { } }
    if ((Get-FileHash -LiteralPath $dst).Hash -ne (Get-FileHash -LiteralPath $src).Hash) { Fail "$dst did not copy correctly. Run this again." }
    Good "Game part installed."
}

function Install-Plugin {
    $plugins = Resolve-PluginsDir
    if (-not (Test-Path -LiteralPath $FilesPlug)) { Fail "The release is missing files\edmc\$PluginDirName. Download the release zip again." }
    if (-not (Test-Path -LiteralPath $plugins)) {
        Warn "EDMC's plugins folder was not found at $plugins."
        Warn "Install EDMC (and run it once), or pass -PluginsDir. The plugin part was skipped."
        return
    }
    $dst = PathJoin $plugins $PluginDirName
    Say ""
    Say "Will copy the plugin  ->  $dst"
    if ($DryRun) { return }
    if (-not (Test-Path -LiteralPath $dst)) { New-Item -ItemType Directory -Path $dst | Out-Null }
    # Copy the plugin's files over (your saved settings, flight_vector.json, are not in the release and so are kept).
    Get-ChildItem -LiteralPath $FilesPlug -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (PathJoin $dst $_.Name) -Force
    }
    $cache = PathJoin $dst "__pycache__"
    if (Test-Path -LiteralPath $cache) { Remove-Item -LiteralPath $cache -Recurse -Force }
    Get-ChildItem -LiteralPath $dst -File | ForEach-Object { try { Unblock-File -LiteralPath $_.FullName } catch { } }
    Good "EDMC plugin installed."
    if (Test-EdmcRunning) { Warn "EDMC is running: restart it to load the plugin." }
}

function Uninstall-Dll([string]$game) {
    $rec = Load-Record $game
    $dll = PathJoin $game $DllName
    $ours = Test-OurDll $dll
    if (-not $rec -and -not $ours) { Say "Flight Vector for EDUP:Next is not installed in $game."; return }
    $moved = [string](Get-Key $rec "moved_dll")
    $oldIni = [string](Get-Key $rec "previous_ini")
    if ($ours) { Say "Will remove $DllName, $OurIni and $Record from $game" }
    else { Warn "$DllName in the game folder is not Flight Vector's: it is left alone. Only $OurIni and $Record will be removed." }
    if ($moved) { Say "Will put back the d3d11.dll that was there before ($moved)" }
    if ($DryRun) { return }
    if ($ours) { Remove-Item -LiteralPath $dll -Force }
    foreach ($name in @($OurIni, $Record)) {
        $p = PathJoin $game $name
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
    }
    if ($moved -and (Test-Path -LiteralPath (PathJoin $game $moved))) {
        if (Test-Path -LiteralPath $dll) { Warn "There is a d3d11.dll in the way, so the old one stays as $moved." }
        else { Rename-Item -LiteralPath (PathJoin $game $moved) -NewName $DllName }
    }
    if ($oldIni -and (Test-Path -LiteralPath (PathJoin $game $oldIni))) { Rename-Item -LiteralPath (PathJoin $game $oldIni) -NewName $OurIni }
    Good "Game part removed. (Logs are left in $game\flight_vector_logs.)"
}

function Uninstall-Plugin {
    $dst = PathJoin (Resolve-PluginsDir) $PluginDirName
    if (-not (Test-Path -LiteralPath $dst)) { Say "The EDMC plugin is not installed."; return }
    Say "Will remove $dst (including its saved settings)"
    if ($DryRun) { return }
    if (Test-EdmcRunning) { Warn "EDMC is running; close it first so its files are not in use." ; if (-not (Ask "Remove the plugin folder anyway?")) { return } }
    Remove-Item -LiteralPath $dst -Recurse -Force
    Good "EDMC plugin removed."
}

function Show-Status {
    $plugins = Resolve-PluginsDir
    $dst = PathJoin $plugins $PluginDirName
    Say ("EDMC plugin:  {0}" -f $(if (Test-Path -LiteralPath (PathJoin $dst "load.py")) { "installed in $dst" } else { "not installed ($dst)" }))
    $dirs = @()
    if ($GameDir) { $dirs = @($GameDir.TrimEnd('\')) } else { $dirs = @(Find-GameDirs) }
    if ($dirs.Count -eq 0) { Say "Game folder:  not found (pass -GameDir)"; return }
    foreach ($g in $dirs) {
        Say ""
        Say "Game folder:  $g"
        Say ("  EDUP:Next:         {0}" -f $(if (Test-EdupNext $g) { "present" } else { "not found" }))
        if (Test-Path -LiteralPath (PathJoin $g "edup-next.disable")) { Say "                     switched off (edup-next.disable is there)" }
        $dll = PathJoin $g $DllName
        Say ("  Flight Vector:     {0}" -f $(if (Test-OurDll $dll) { "installed as d3d11.dll" } elseif (Test-Path -LiteralPath $dll) { "not installed (d3d11.dll is another mod's)" } else { "not installed" }))
        $logs = PathJoin $g "flight_vector_logs"
        if (Test-Path -LiteralPath $logs) {
            $last = Get-ChildItem -LiteralPath $logs -Filter "fv_2*.log" | Sort-Object Name | Select-Object -Last 1
            if ($last) { Say "  Newest log:        $($last.FullName)" }
        }
    }
}

# ---- main -------------------------------------------------------------------------------------------------------------

Say "Flight Vector for EDUP:Next $Version  ($Action$(if ($DryRun) { ', dry run: nothing will be changed' }))"
Say ""
if ($Action -eq "Status") { Show-Status; exit 0 }

if ((Test-GameRunning) -and -not $DryRun) { Fail "Elite Dangerous is running. Close the game first, then run this again." }

$game = $null
if (-not $PluginOnly) { $game = Resolve-GameDir; Say "Game folder:        $game" }

if ($Action -eq "Install") {
    if (-not $PluginOnly) { Install-Dll $game }
    if (-not $DllOnly) { Install-Plugin }
    Say ""
    if (-not $DryRun) {
        Good "Done. Start EDMC (or restart it), then the game. Click 'Flight Vector' in EDMC's window for its options."
        Say  "Elite must be in Borderless or Windowed mode for the arrow to show over it."
    }
} else {
    if (-not $PluginOnly) { Uninstall-Dll $game }
    if (-not $DllOnly) { Uninstall-Plugin }
    Say ""
    if (-not $DryRun) { Good "Flight Vector is uninstalled." }
}
exit 0
