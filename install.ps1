<# Puts the Keel you built into the game, or takes Keel out again.
   .\install.ps1               install or update
   .\install.ps1 -Uninstall    remove Keel. Your mods, their settings and the save backups stay.
   -Game <folder>              the game's folder, if it is not found by itself
   -From <folder>              the build to install, normally build\out #>
param([switch]$Uninstall, [string]$Game, [string]$From = "$PSScriptRoot\build\out")
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\tools\common.ps1"
$bin = Get-GameBin $Game
$keel = "$bin\keel"
if (Get-Process '*-Win64-Shipping' -ErrorAction Ignore | Where-Object { $_.Path -like "$bin\*" }) { throw 'Close the game first.' }

function Test-Ours($dll) { # our starter names the file it loads; the text can begin at an even or an odd place
    $b = [IO.File]::ReadAllBytes($dll)
    @(0, 1 | Where-Object { [Text.Encoding]::Unicode.GetString($b, $_, $b.Length - $_).Contains('keel\keel.dll') }).Count -gt 0
}
$starter = "$bin\dsound.dll"
$old = "$bin\version.dll" # the starter of versions before 0.9
if ((Test-Path $starter) -and -not (Test-Ours $starter)) { throw "$starter belongs to something else. Nothing was changed." }
if ((Test-Path $old) -and (Test-Ours $old)) { Remove-Item $old }

if ($Uninstall) {
    # the links go first: they only point at the paks of mods, which stay where they are
    $links = Join-Path (Split-Path (Split-Path $bin)) 'Content\Paks\~keel'
    if (Test-Path $links) {
        Get-ChildItem $links -Directory | Where-Object LinkType -eq 'Junction' | ForEach-Object { [IO.Directory]::Delete($_.FullName) }
        if (-not (Get-ChildItem $links)) { Remove-Item $links }
    }
    if (Test-Path $starter) { Remove-Item $starter }
    Get-ChildItem $keel -File -ErrorAction Ignore | Where-Object Name -match '^(keel\.(dll|pdb|log|log\.prev)|keelctl\.(exe|pdb)|KeelManager\.exe(\.config)?)$' | Remove-Item
    foreach ($d in 'state\shadow', 'state\ledger.bin', 'state\status.ini', 'state\told.txt', 'dump') {
        if (Test-Path "$keel\$d") { Remove-Item "$keel\$d" -Recurse }
    }
    "Keel was removed from $bin."
    if (Test-Path $keel) { "Your mods, settings and save backups are still in $keel." }
    return
}
if (-not (Test-Path "$From\keel\keel.dll")) { throw 'Build it first: .\build.ps1' }
New-Item -ItemType Directory -Force "$keel\mods" | Out-Null
Copy-Item "$From\keel\*" $keel -Force -Recurse
Copy-Item "$From\dsound.dll" $starter -Force
"Keel is installed in $bin. Add a mod with .\build.ps1 -Mod HelloKeel, then start the game."
