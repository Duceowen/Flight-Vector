<#
.SYNOPSIS
    Installs, uninstalls or checks Flight Vector: the d3d11_flightvector.dll that ED-UP chains to, and the EDMC plugin.

.DESCRIPTION
    Install:
      1. Finds your Elite Dangerous game folder (Steam, Epic or Frontier launcher), or uses -GameDir.
      2. Checks ED-UP is installed there and finds its settings file (edup.ini: first the per-user copy under
         %LOCALAPPDATA%\EDUP\<game folder>-<store>\, then the one in the game folder: the order ED-UP reads them in).
      3. Copies d3d11_flightvector.dll and flight_vector.ini into the game folder. flight_vector.ini's next_dll is set to
         whatever ED-UP chained to before (EDHM's d3d11_edhm.dll, for example), so that keeps working.
      4. Sets ED-UP's [advanced] real_dll = d3d11_flightvector.dll, in the file the current value comes from.
      5. Copies the "Flight Vector" plugin folder into EDMC's plugins folder (your saved plugin settings are kept).
    Every file it changes is backed up first (name.pre-flightvector-<what>-<time>.bak), and what it changed is recorded in
    flight_vector_install.json in the game folder, which Uninstall uses to put everything back.

    Uninstall puts ED-UP's real_dll back to its old value, removes the DLL, flight_vector.ini and the record from the game
    folder, and removes the plugin folder from EDMC. Logs in <game folder>\flight_vector_logs are left for you to delete.

    Status reports what is installed and where ED-UP's chain points. It changes nothing.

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

$Version   = "0.1.5"
$GameExe   = "EliteDangerous64.exe"
$DllName   = "d3d11_flightvector.dll"
$OurIni    = "flight_vector.ini"
$Record    = "flight_vector_install.json"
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

function Write-Ini([string]$path, [string]$text, [bool]$bom, [string]$tag) {
    $backup = "{0}.pre-flightvector-{1}-{2}.bak" -f $path, $tag, (Get-Date -Format "yyyyMMdd-HHmmss")
    Copy-Item -LiteralPath $path -Destination $backup -Force
    $enc = New-Object System.Text.UTF8Encoding($false)
    [byte[]]$body = $enc.GetBytes($text)
    if ($bom) { [byte[]]$body = [byte[]](0xEF, 0xBB, 0xBF) + $body }
    [System.IO.File]::WriteAllBytes($path, $body)
    $back = [System.IO.File]::ReadAllBytes($path)
    if ($back.Length -ne $body.Length) { Fail "$path did not read back as written; the original is in $backup" }
    return $backup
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

function Set-IniKey([string]$text, [string]$section, [string]$key, [string]$value) {
    # key = value in [section]; an empty value is written as "key =" (ED-UP reads that as unset). Returns the new text.
    $nl = "`n"
    if ($text.Contains("`r`n")) { $nl = "`r`n" }
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.AddRange([string[]]($text -split [regex]::Escape($nl)))
    $newLine = ("{0} = {1}" -f $key, $value).TrimEnd()
    $sec = $null
    $header = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $line = $lines[$i]
        if ($line -match '^\s*\[([^\]]+)\]\s*$') {
            $sec = $Matches[1].Trim().ToLower()
            if ($sec -eq $section -and $header -lt 0) { $header = $i }
            continue
        }
        if ($sec -eq $section -and $line -match ('^\s*' + [regex]::Escape($key) + '\s*=')) {
            $lines[$i] = $newLine
            return ($lines -join $nl)
        }
    }
    if ($header -ge 0) {
        $lines.Insert($header + 1, $newLine)
        return ($lines -join $nl)
    }
    $tail = ""
    if ($text.Length -gt 0 -and -not $text.EndsWith($nl)) { $tail = $nl }
    return $text + $tail + $nl + "[$section]" + $nl + $newLine + $nl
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

function Get-StoreSlug([string]$game) {
    # ED-UP's per-user settings folder is <game folder name>-<store>, the store as ED-UP's installer names it.
    $parts = ($game.ToLower() -split '[\\/]') | Where-Object { $_ }
    if ($parts -contains "steamapps") { return "steam" }
    foreach ($p in $parts) { if ($p.StartsWith("epic")) { return "epic" } }
    foreach ($p in $parts) { if (@("frontier_developments", "frontier", "edlaunch") -contains $p) { return "frontier-launcher" } }
    return "folder-you-chose"
}

function Find-EdupSettings([string]$game, [string]$name) {
    # The file ED-UP reads first: the per-user copy, then the game folder's. Each must exist and not be empty.
    $candidates = @()
    if ($env:LOCALAPPDATA) {
        $leaf = Split-Path -Leaf $game
        $edupRoot = PathJoin $env:LOCALAPPDATA "EDUP"
        $candidates += (PathJoin $edupRoot ("{0}-{1}\{2}" -f $leaf, (Get-StoreSlug $game), $name))
        # If the store guess is wrong, a single per-user folder for this game folder name is still this game's.
        if (Test-Path -LiteralPath $edupRoot) {
            $others = @(Get-ChildItem -LiteralPath $edupRoot -Directory -Filter "$leaf-*" -ErrorAction SilentlyContinue)
            if ($others.Count -eq 1) { $candidates += (PathJoin $others[0].FullName $name) }
        }
    }
    $candidates += (PathJoin $game $name)
    foreach ($c in $candidates) {
        if ((Test-Path -LiteralPath $c) -and (Get-Item -LiteralPath $c).Length -gt 0) { return $c }
    }
    return $null
}

function Get-ChainState([string]$game) {
    $flat = Find-EdupSettings $game "edup-flat.ini"
    $shared = Find-EdupSettings $game "edup.ini"
    $flatValue = ""
    $sharedValue = ""
    if ($flat) { $flatValue = Get-IniKey (Read-Ini $flat).Text "advanced" "real_dll" }
    if ($shared) { $sharedValue = Get-IniKey (Read-Ini $shared).Text "advanced" "real_dll" }
    # ED-UP's flat profile uses edup-flat.ini's real_dll when it names one, else edup.ini's.
    if ($flatValue) { return @{ Flat = $flat; Shared = $shared; Value = $flatValue; Source = $flat } }
    return @{ Flat = $flat; Shared = $shared; Value = $sharedValue; Source = $shared }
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
    # Prefer the folders ED-UP is installed in.
    $withEdup = @($found | Where-Object { Test-Path -LiteralPath (PathJoin $_ "d3d11.dll") })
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
    # The install record as an ordered hashtable (keys: version, settings_file, previous_value, settings_backup, installed,
    # and edup_exporter_keys = @{ file; values = @{ key = old value } } when that was changed), or $null.
    $path = PathJoin $game $Record
    if (-not (Test-Path -LiteralPath $path)) { return $null }
    return (ConvertTo-Hash (Get-Content -LiteralPath $path -Raw | ConvertFrom-Json))
}

function Get-Key($hash, [string]$key) {
    if ($hash -and $hash.Contains($key)) { return $hash[$key] }
    return $null
}

function Write-OurIni([string]$path, [string]$nextDll) {
    $text = @"
; Flight Vector settings (written by the installer). The DLL reads this when the game starts.

[chain]
; The d3d11 DLL Flight Vector passes the game's Direct3D calls on to: what ED-UP chained to before
; (EDHM's d3d11_edhm.dll, for example). Empty = Windows' own d3d11.dll.
next_dll = $nextDll

[publish]
; 1: send the flight data to the EDMC plugin. 0: log only.
enabled = 1

[probe]
; How far from your eye (metres) the ship's own parts are looked for.
max_distance = 40
; 1: also write a per-frame trace (flight_vector_logs\fv_trace_*.csv) for troubleshooting. Large; leave 0 normally.
trace = 0
"@
    $text = $text -replace "`r?`n", "`r`n"
    [System.IO.File]::WriteAllText($path, $text, (New-Object System.Text.UTF8Encoding($false)))
}

# ---- actions ----------------------------------------------------------------------------------------------------------

function Install-Dll([string]$game) {
    $src = PathJoin $FilesGame $DllName
    if (-not (Test-Path -LiteralPath $src)) { Fail "The release is missing files\game\$DllName. Download the release zip again." }
    if (-not (Test-Path -LiteralPath (PathJoin $game "d3d11.dll"))) {
        Fail ("ED-UP does not look installed in`n  $game`n(no d3d11.dll there). Install ED-UP first, start the game once with it, " +
              "then run this again. See the README's Requirements.")
    }
    $state = Get-ChainState $game
    if (-not $state.Shared -and -not $state.Flat) {
        Fail ("ED-UP's settings file (edup.ini) was not found, neither under %LOCALAPPDATA%\EDUP nor in the game folder. " +
              "Start the game once with ED-UP so it writes its settings, then run this again.")
    }
    Say ("ED-UP settings:     {0}" -f $state.Shared)
    if ($state.Flat) { Say ("ED-UP flat settings: {0}" -f $state.Flat) }
    $shown = $state.Value
    if (-not $shown) { $shown = "(empty: Windows' own d3d11.dll)" }
    Say ("ED-UP chains to:    {0}" -f $shown)

    $already = $state.Value -and ($state.Value.ToLower() -eq $DllName)
    $rec = Load-Record $game
    $nextDll = ""
    if ($already) {
        if (Get-Key $rec "previous_value") { $nextDll = [string](Get-Key $rec "previous_value") }
        elseif (Test-Path -LiteralPath (PathJoin $game $OurIni)) {
            $nextDll = Get-IniKey (Read-Ini (PathJoin $game $OurIni)).Text "chain" "next_dll"
        }
    } elseif ($state.Value -and $state.Value.ToLower() -ne "none") {
        $nextDll = $state.Value
    }
    $target = $state.Source
    if (-not $target) { $target = $state.Shared }
    if (-not $target) { $target = $state.Flat }
    if ($state.Value -and $state.Value.ToLower() -eq "none") {
        Warn "Note: real_dll is 'none' (ED-UP's chain switched off). Flight Vector will replace that and pass calls straight to Windows' d3d11.dll."
    }

    $nextShown = $nextDll
    if (-not $nextShown) { $nextShown = "(empty: Windows' own d3d11.dll)" }
    Say ""
    Say "Will copy  $DllName  ->  $game"
    Say "Will write $OurIni with next_dll = $nextShown"
    if (-not $already) { Say "Will set   [advanced] real_dll = $DllName  in  $target" }
    else { Say "ED-UP already chains to Flight Vector: the DLL is refreshed, ED-UP's settings are left as they are." }
    if ($DryRun) { return }

    $dst = PathJoin $game $DllName
    if (Test-Path -LiteralPath $dst) { Copy-Item -LiteralPath $dst -Destination ("{0}.pre-{1}.bak" -f $dst, (Get-Date -Format "yyyyMMdd-HHmmss")) -Force }
    Copy-Item -LiteralPath $src -Destination $dst -Force
    try { Unblock-File -LiteralPath $dst } catch { }
    $iniPath = PathJoin $game $OurIni
    if (Test-Path -LiteralPath $iniPath) { Copy-Item -LiteralPath $iniPath -Destination ("{0}.pre-{1}.bak" -f $iniPath, (Get-Date -Format "yyyyMMdd-HHmmss")) -Force }
    Write-OurIni $iniPath $nextDll

    if (-not $already) {
        $ini = Read-Ini $target
        $backup = Write-Ini $target (Set-IniKey $ini.Text "advanced" "real_dll" $DllName) $ini.Bom "install"
        $rec = [ordered]@{
            version         = $Version
            settings_file   = $target
            previous_value  = $state.Value
            settings_backup = $backup
            installed       = (Get-Date -Format "yyyy-MM-dd HH:mm:ss")
        }
    } elseif (-not $rec) {
        $rec = [ordered]@{ version = $Version; settings_file = $target; previous_value = $nextDll; settings_backup = "";
                           installed = (Get-Date -Format "yyyy-MM-dd HH:mm:ss") }
    }

    # Builds of ED-UP with their own Flight Vector exporter (diag.inertial_vector_telemetry): two writers would fight, so that one
    # is switched off while this DLL is installed, and put back by Uninstall.
    if ($state.Flat) {
        $f = Read-Ini $state.Flat
        $before = [ordered]@{}
        $anyOn = $false
        foreach ($k in @("inertial_vector_telemetry", "inertial_vector_probe")) {
            $v = Get-IniKey $f.Text "diag" $k
            $before[$k] = $v
            if ($v.ToLower() -eq "on") { $anyOn = $true }
        }
        if ($anyOn) {
            $newText = $f.Text
            foreach ($k in @($before.Keys)) { if ($before[$k]) { $newText = Set-IniKey $newText "diag" $k "off" } }
            [void](Write-Ini $state.Flat $newText $f.Bom "edup-exporter-off")
            $rec["edup_exporter_keys"] = [ordered]@{ file = $state.Flat; values = $before }
            Say "Switched off this ED-UP build's own Flight Vector exporter (Uninstall turns it back on)."
        }
    }
    if ($rec) { Save-Record $game $rec }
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
    if (-not $rec) {
        if (Test-Path -LiteralPath $dll) {
            Warn "No install record in $game. If ED-UP's real_dll names $DllName, set it back by hand (see the README) before removing the DLL."
        } else { Say "Flight Vector's DLL is not installed in $game." }
        return
    }
    $target = [string](Get-Key $rec "settings_file")
    $previous = [string](Get-Key $rec "previous_value")
    $shown = $previous
    if (-not $shown) { $shown = "(empty)" }
    Say "Will set [advanced] real_dll back to $shown in $target"
    Say "Will remove $DllName, $OurIni and $Record from $game"
    if ($DryRun) { return }
    if (Test-Path -LiteralPath $target) {
        $ini = Read-Ini $target
        $current = Get-IniKey $ini.Text "advanced" "real_dll"
        if ($current.ToLower() -eq $DllName) {
            [void](Write-Ini $target (Set-IniKey $ini.Text "advanced" "real_dll" $previous) $ini.Bom "uninstall")
        } else {
            Warn "real_dll in $target is now '$current', not Flight Vector: left as it is."
        }
    } else { Warn "$target is gone; nothing to put back there." }
    $keys = Get-Key $rec "edup_exporter_keys"
    if ($keys) {
        $file = [string](Get-Key $keys "file")
        $values = Get-Key $keys "values"
        if ($file -and $values -and (Test-Path -LiteralPath $file)) {
            $f = Read-Ini $file
            $text = $f.Text
            foreach ($k in @($values.Keys)) { if ($values[$k]) { $text = Set-IniKey $text "diag" $k ([string]$values[$k]) } }
            [void](Write-Ini $file $text $f.Bom "uninstall")
            Say "Turned this ED-UP build's own exporter keys back to what they were."
        }
    }
    foreach ($name in @($DllName, $OurIni, $Record)) {
        $p = PathJoin $game $name
        if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
    }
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
        Say ("  ED-UP (d3d11.dll): {0}" -f $(if (Test-Path -LiteralPath (PathJoin $g "d3d11.dll")) { "present" } else { "not found" }))
        Say ("  Flight Vector DLL: {0}" -f $(if (Test-Path -LiteralPath (PathJoin $g $DllName)) { "present" } else { "not installed" }))
        $state = Get-ChainState $g
        if ($state.Shared -or $state.Flat) {
            $v = $state.Value; if (-not $v) { $v = "(empty)" }
            Say "  ED-UP real_dll:    $v  (from $($state.Source))"
        } else { Say "  ED-UP settings:    not found" }
        $ourIni = PathJoin $g $OurIni
        if (Test-Path -LiteralPath $ourIni) {
            $n = Get-IniKey (Read-Ini $ourIni).Text "chain" "next_dll"; if (-not $n) { $n = "(empty: Windows' d3d11.dll)" }
            Say "  Flight Vector passes on to: $n"
        }
        $logs = PathJoin $g "flight_vector_logs"
        if (Test-Path -LiteralPath $logs) {
            $last = Get-ChildItem -LiteralPath $logs -Filter "fv_2*.log" | Sort-Object Name | Select-Object -Last 1
            if ($last) { Say "  Newest log:        $($last.FullName)" }
        }
    }
}

# ---- main -------------------------------------------------------------------------------------------------------------

Say "Flight Vector $Version  ($Action$(if ($DryRun) { ', dry run: nothing will be changed' }))"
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
