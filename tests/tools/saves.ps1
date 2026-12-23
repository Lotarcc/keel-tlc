# Run this from a normal terminal: apps installed as packages see a private copy of %LOCALAPPDATA%.
#   saves.ps1 backup <new folder>    copy the game's saves there with checksums     saves.ps1 compare <folder>    has anything changed since?
#   saves.ps1 profile <backup folder>    make a fresh test profile from a backup, for game.ps1 -TestProfile
param([Parameter(Mandatory)][ValidateSet('backup', 'compare', 'profile')]$Do, [Parameter(Mandatory)][string]$Folder)
$ErrorActionPreference = 'Stop'; $src = Join-Path $env:LOCALAPPDATA 'Voyage\Saved\SaveGames'
function Sums($root) { Get-ChildItem -LiteralPath $root -Recurse -File | Where-Object Name -ne 'steam_autocloud.vdf' | Sort-Object FullName | ForEach-Object { '{0}  {1}  {2:yyyy-MM-dd HH:mm}  {3}' -f (Get-FileHash -LiteralPath $_.FullName).Hash.Substring(0, 16), $_.Length, $_.LastWriteTime, $_.FullName.Substring($root.Length + 1) } }
if ($Do -eq 'profile') {
    $t = Join-Path $env:LOCALAPPDATA 'Voyage\Saved_KeelTest'; New-Item -ItemType Directory -Force "$t\SaveGames" | Out-Null; Copy-Item "$Folder\SaveGames\*" "$t\SaveGames" -Recurse -Force; Get-ChildItem $t -Recurse -File | ForEach-Object FullName; return
}
if ($Do -eq 'backup') {
    if (Test-Path $Folder) { throw "$Folder already exists" }
    New-Item -ItemType Directory $Folder | Out-Null; Copy-Item $src "$Folder\SaveGames" -Recurse; $a = @(Sums $src); $b = @(Sums (Resolve-Path "$Folder\SaveGames").Path)
    if (Compare-Object $a $b) { throw 'The copy does not match the original.' }; $a | Set-Content "$Folder\sums.txt"; $a; "$($a.Count) files backed up and verified"
} else { $d = Compare-Object @(Get-Content "$Folder\sums.txt") @(Sums $src); if ($d) { $d | Format-Table -AutoSize | Out-String; 'CHANGED' } else { 'saves identical to the backup' } }
