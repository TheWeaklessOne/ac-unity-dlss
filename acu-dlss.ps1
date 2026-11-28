#Requires -Version 5.1
<#
.SYNOPSIS
  Install or remove DLAA (and optional DLSS 5 Neural Rendering) for Assassin's Creed Unity.

.DESCRIPTION
  acu-dlss.ps1 install   [-NrDll <nvngx_dlssnr.dll>] [-GamePath <dir>] [-Force]
  acu-dlss.ps1 nr-on     -NrDll <nvngx_dlssnr.dll> [-GamePath <dir>]
  acu-dlss.ps1 nr-off    [-GamePath <dir>]
  acu-dlss.ps1 uninstall [-GamePath <dir>]
  acu-dlss.ps1 status    [-GamePath <dir>]

  install copies the files in payload\ into the game folder, downloads NVIDIA's nvngx_dlss.dll (checked against the
  SHA-256 in manifest.json) and sets anti-aliasing to FXAA and the window to borderless in ACU.ini. That is DLAA.
  With -NrDll it also downloads the RenoDX DLSS 5 add-on (SHA-256 checked) and copies your nvngx_dlssnr.dll for
  Neural Rendering; nr-on / nr-off add or remove those two files later. Nothing already in the game folder is
  overwritten. uninstall removes exactly the files install wrote and restores the two ACU.ini values.
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)][ValidateSet('install', 'uninstall', 'status', 'nr-on', 'nr-off')][string]$Command = 'status',
    [string]$GamePath,
    [string]$NrDll,
    [switch]$Force,
    [string]$IniPath   # override for testing; default is Documents\Assassin's Creed Unity\ACU.ini
)
Set-StrictMode -Version 2
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Root = $PSScriptRoot
$Manifest = Get-Content -LiteralPath (Join-Path $Root 'manifest.json') -Raw | ConvertFrom-Json
$StateName = 'acu-dlss.install.json'
$Payload = Join-Path $Root 'payload'
if (-not $IniPath) { $IniPath = Join-Path ([Environment]::GetFolderPath('MyDocuments')) "Assassin's Creed Unity\ACU.ini" }

function Get-Sha([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash }

function Find-Game {
    if ($GamePath) { return (Resolve-Path -LiteralPath $GamePath).Path.TrimEnd('\') }
    $steam = (Get-ItemProperty -Path 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steam) {
        $libs = @($steam)
        $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($m in [regex]::Matches((Get-Content -LiteralPath $vdf -Raw), '"path"\s+"([^"]+)"')) { $libs += $m.Groups[1].Value -replace '\\\\', '\' }
        }
        foreach ($lib in $libs | Select-Object -Unique) {
            $acf = Join-Path $lib "steamapps\appmanifest_$($Manifest.game.steamAppId).acf"
            if (Test-Path -LiteralPath $acf) {
                $dir = [regex]::Match((Get-Content -LiteralPath $acf -Raw), '"installdir"\s+"([^"]+)"').Groups[1].Value
                $c = Join-Path $lib "steamapps\common\$dir"
                if ($dir -and (Test-Path -LiteralPath (Join-Path $c $Manifest.game.exe))) { return $c }
            }
        }
    }
    throw "Assassin's Creed Unity not found through Steam. Pass the folder that contains ACU.exe with -GamePath."
}

function Assert-GameClosed { if (Get-Process -Name 'ACU' -ErrorAction SilentlyContinue) { throw 'Close the game first.' } }

function Read-State([string]$Game) {
    $p = Join-Path $Game $StateName
    if (Test-Path -LiteralPath $p) { return Get-Content -LiteralPath $p -Raw | ConvertFrom-Json }
    $null
}

function Get-Download([string]$Name) {
    $item = $Manifest.downloads.$Name
    $cache = Join-Path $env:LOCALAPPDATA 'acu-dlss\cache'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    $file = Join-Path $cache ([IO.Path]::GetFileName(([Uri]$item.url).AbsolutePath))
    if (-not (Test-Path -LiteralPath $file) -or (Get-Sha $file) -ne $item.sha256) {
        Write-Host "Downloading $($item.url)"
        Invoke-WebRequest -Uri $item.url -OutFile $file -UseBasicParsing
        if ((Get-Sha $file) -ne $item.sha256) { Remove-Item -LiteralPath $file; throw "Checksum mismatch: $($item.url)" }
    }
    $file
}

function Expand-Member([string]$Zip, [string]$Name, [string]$Destination) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $z = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        $e = $z.Entries | Where-Object { ($_.FullName -replace '\\', '/') -eq $Name } | Select-Object -First 1
        if (-not $e) { throw "$Name not found in $Zip" }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $Destination, $false)
    }
    finally { $z.Dispose() }
}

function Set-IniKeys([string]$Path, $Values) {
    # Returns the previous values of the keys it changed.
    $text = [IO.File]::ReadAllText($Path); $old = [ordered]@{}
    foreach ($p in $Values.PSObject.Properties) {
        $rx = '(?m)^' + [regex]::Escape($p.Name) + '=([^\r\n]*)'
        $m = [regex]::Match($text, $rx)
        if ($m.Success -and $m.Groups[1].Value -ne $p.Value) { $old[$p.Name] = $m.Groups[1].Value; $text = [regex]::Replace($text, $rx, "$($p.Name)=$($p.Value)") }
    }
    if ($old.Count) { [IO.File]::WriteAllText($Path, $text) }
    $old
}

# Neural Rendering is optional: DLAA runs in dlss5-feed.addon64 with nvngx_dlss.dll alone. These two files add NR.
$NrFiles = @('renodx-dlss5.addon64', 'nvngx_dlssnr.dll')

function Get-Gpus { @(Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name }) }

function Resolve-NrDll([string]$Path, $Gpus) {
    $Path = (Resolve-Path -LiteralPath $Path).Path
    $ver = (Get-Item -LiteralPath $Path).VersionInfo
    if ($ver.ProductName -notmatch 'DLSSNR' -or $ver.FileVersion -notmatch '^310') { throw "$Path is not an nvngx_dlssnr.dll 310.x ($($ver.ProductName) $($ver.FileVersion))." }
    $known = $Manifest.knownNrDlls.(Get-Sha $Path)
    if ($known) { Write-Host "nvngx_dlssnr.dll: $known" } else { Write-Warning 'nvngx_dlssnr.dll is not a build this release was checked against; NR may not start.' }
    if ((Get-AuthenticodeSignature -LiteralPath $Path).Status -eq 'Valid' -and -not ($Gpus -match 'RTX 50')) {
        Write-Warning "This is NVIDIA's signed NR runtime, which only runs on RTX 50. On RTX 20/30/40 build the compatibility DLL with openNR (see README)."
    }
    $Path
}

function Save-State($State, [string]$Game) { $State | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $Game $StateName) -Encoding UTF8 }
function Add-Owned($State, [string]$Game, [string]$Path) { $State.files = @($State.files) + [pscustomobject]@{ path = $Path; sha256 = (Get-Sha $Path) }; Save-State $State $Game }
function Test-NrInstalled($State) { @($State.files | Where-Object { (Split-Path $_.path -Leaf) -eq 'nvngx_dlssnr.dll' }).Count -gt 0 }

function Add-Nr($State, [string]$Game, [string]$Nr) {
    $foreign = @($NrFiles | Where-Object { Test-Path -LiteralPath (Join-Path $Game $_) })
    if ($foreign) { throw "Already in the game folder: $($foreign -join ', '). Remove them first." }
    $renodx = Get-Download 'renodxDlss5'
    $dst = Join-Path $Game 'renodx-dlss5.addon64'
    Expand-Member $renodx $Manifest.downloads.renodxDlss5.member $dst
    if ((Get-Sha $dst) -ne $Manifest.downloads.renodxDlss5.memberSha256) { Remove-Item -LiteralPath $dst; throw 'Unexpected renodx-dlss5 build.' }
    Add-Owned $State $Game $dst
    Copy-Item -LiteralPath $Nr -Destination (Join-Path $Game 'nvngx_dlssnr.dll'); Add-Owned $State $Game (Join-Path $Game 'nvngx_dlssnr.dll')
}

function Remove-Nr($State, [string]$Game) {
    $keep = @()
    foreach ($f in @($State.files)) {
        if ($NrFiles -notcontains (Split-Path $f.path -Leaf)) { $keep += $f; continue }
        if (-not (Test-Path -LiteralPath $f.path)) { continue }
        if ((Get-Sha $f.path) -ne $f.sha256) { Write-Warning "$($f.path) changed since install; left in place."; $keep += $f; continue }
        Remove-Item -LiteralPath $f.path -Force
    }
    $State.files = $keep
    Save-State $State $Game
}

function Install-Mod {
    $game = Find-Game
    Assert-GameClosed
    if (Read-State $game) { throw "Already installed in $game. Run uninstall first." }

    $gpus = Get-Gpus
    if (-not ($gpus -match 'NVIDIA.*RTX') -and -not $Force) { throw "DLSS needs an NVIDIA RTX GPU (found: $($gpus -join ', ')). -Force skips this check." }
    $exeSha = Get-Sha (Join-Path $game $Manifest.game.exe)
    if ($exeSha -ne $Manifest.game.testedExeSha256) { Write-Warning "ACU.exe is not the tested Steam 1.5.1 build. The hook may not find the game's shaders." }
    $nr = if ($NrDll) { Resolve-NrDll $NrDll $gpus } else { $null }

    $targets = @($Manifest.payload.PSObject.Properties | ForEach-Object { $_.Name }) + 'nvngx_dlss.dll' + $(if ($nr) { $NrFiles } else { @() })
    $foreign = @($targets | Where-Object { Test-Path -LiteralPath (Join-Path $game $_) })
    if ($foreign) { throw "Already in the game folder (another ReShade/DLSS mod?): $($foreign -join ', '). Remove them first." }
    foreach ($p in $Manifest.payload.PSObject.Properties) {
        $f = Join-Path $Payload $p.Name
        if (-not (Test-Path -LiteralPath $f)) { throw "Missing payload\$($p.Name)." }
        if ((Get-Sha $f) -ne $p.Value) { Write-Warning "payload\$($p.Name) differs from the v$($Manifest.version) release." }
    }

    $dlss = Get-Download 'dlss'
    if ((Get-AuthenticodeSignature -LiteralPath $dlss).Status -ne 'Valid') { throw 'nvngx_dlss.dll signature is not valid.' }

    $state = [ordered]@{ format = 1; version = $Manifest.version; game = $game; files = @(); ini = $null; complete = $false }
    Save-State $state $game

    foreach ($p in $Manifest.payload.PSObject.Properties) {
        $dst = Join-Path $game $p.Name
        New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
        Copy-Item -LiteralPath (Join-Path $Payload $p.Name) -Destination $dst
        Add-Owned $state $game $dst
    }
    Copy-Item -LiteralPath $dlss -Destination (Join-Path $game 'nvngx_dlss.dll'); Add-Owned $state $game (Join-Path $game 'nvngx_dlss.dll')
    if ($nr) { Add-Nr $state $game $nr }

    # "FXAA" in ACU is the console TAA path: the only mode that renders jittered frames with a TAA pass to replace.
    # Borderless: in exclusive fullscreen one Alt-Tab halves the frame rate for the rest of the session, mods or not.
    if (Test-Path -LiteralPath $IniPath) {
        Copy-Item -LiteralPath $IniPath -Destination "$IniPath.before-acu-dlss" -Force
        $old = Set-IniKeys $IniPath $Manifest.gameIni
        if ($old.Count) { $state.ini = [ordered]@{ path = $IniPath; original = $old }; Write-Host 'ACU.ini: anti-aliasing FXAA, borderless window.' }
    }
    else { Write-Warning 'ACU.ini not found. Start the game once without the mod, or set Anti-aliasing to FXAA and the window to borderless in the options.' }
    $state.complete = $true
    Save-State $state $game
    if ($nr) { "Installed in $game with DLAA and DLSS 5 Neural Rendering. F6 in game turns NR on and off." }
    else { "Installed in $game with DLAA. To add DLSS 5 Neural Rendering later: .\acu-dlss.ps1 nr-on -NrDll <path>" }
}

function Set-Nr([bool]$On) {
    $game = Find-Game
    Assert-GameClosed
    $state = Read-State $game
    if (-not $state) { throw "No installation record in $game. Install first." }
    if ($On) {
        if (Test-NrInstalled $state) { return 'Neural Rendering is already installed.' }
        if (-not $NrDll) { throw 'Pass your nvngx_dlssnr.dll with -NrDll (see README: it is not included).' }
        Add-Nr $state $game (Resolve-NrDll $NrDll (Get-Gpus))
        'Neural Rendering added. F6 in game turns it on and off.'
    }
    else {
        if (-not (Test-NrInstalled $state)) { return 'Neural Rendering is not installed.' }
        Remove-Nr $state $game
        'Neural Rendering removed. DLAA stays.'
    }
}

function Uninstall-Mod {
    $game = Find-Game
    Assert-GameClosed
    $state = Read-State $game
    if (-not $state) { throw "No installation record in $game." }
    foreach ($f in @($state.files)) {
        if (-not (Test-Path -LiteralPath $f.path)) { continue }
        $leaf = Split-Path $f.path -Leaf
        if ($leaf -notmatch '\.(ini|cfg)$' -and (Get-Sha $f.path) -ne $f.sha256) { Write-Warning "$($f.path) changed since install; left in place."; continue }
        Remove-Item -LiteralPath $f.path -Force
    }
    $shaders = Join-Path $game 'reshade-shaders'
    if ((Test-Path -LiteralPath $shaders) -and -not (Get-ChildItem -LiteralPath $shaders -Recurse -File)) { Remove-Item -LiteralPath $shaders -Recurse -Force }
    if ($state.ini -and (Test-Path -LiteralPath $state.ini.path)) {
        $values = New-Object PSObject
        foreach ($p in $state.ini.original.PSObject.Properties) { $values | Add-Member -NotePropertyName $p.Name -NotePropertyValue $p.Value }
        [void](Set-IniKeys $state.ini.path $values)
    }
    Remove-Item -LiteralPath (Join-Path $game $StateName)
    "Removed from $game. Logs (acu-hook.log, dlss5-feed.log, ReShade.log) are left for reference."
}

function Show-Status {
    $game = Find-Game
    $state = Read-State $game
    "Game: $game"
    "Installed: $(if ($state) { "yes (v$($state.version))" } else { 'no' })"
    if ($state) { "Neural Rendering: $(if (Test-NrInstalled $state) { 'installed (F6 toggles it)' } else { 'not installed (DLAA only)' })" }
    "ACU.exe tested build: $((Get-Sha (Join-Path $game $Manifest.game.exe)) -eq $Manifest.game.testedExeSha256)"
}

switch ($Command) {
    'install' { Install-Mod }
    'uninstall' { Uninstall-Mod }
    'status' { Show-Status }
    'nr-on' { Set-Nr $true }
    'nr-off' { Set-Nr $false }
}
