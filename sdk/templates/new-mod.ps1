<#
.SYNOPSIS
Starts a new mod from one of these templates. "keelctl new" does the same.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File new-mod.ps1 MyMod        a C++ mod in ./MyMod
./new-mod.ps1 MyMod                                               the same, where scripts may run
./new-mod.ps1 MyMod -Kind lua -In C:/mods
./new-mod.ps1 MyMod -Kind content
#>
param(
    [Parameter(Mandatory = $true)][string]$Name,
    [ValidateSet('cpp', 'lua', 'content')][string]$Kind = 'cpp',
    [string]$In = '.'
)
$ErrorActionPreference = 'Stop' # works with the PowerShell of Windows, 5.1, and with newer ones
if ($Name -notmatch '^[A-Za-z][A-Za-z0-9_]{0,59}$') { throw "'$Name' does not work as a name. Use up to 60 English letters, digits and _, starting with a letter." }
$from = (Resolve-Path "$PSScriptRoot/$Kind").Path
if (-not (Test-Path $In -PathType Container)) { throw "There is no folder $In." }
$to = Join-Path (Resolve-Path $In).Path $Name
if (Test-Path $to) { throw "$to is there already." }
$keel = '0.9'
if ((Get-Content "$PSScriptRoot/../../include/keel/version.h" -Raw -ErrorAction Ignore) -match '#define KEEL_VERSION "(\d+\.\d+)') { $keel = $Matches[1] }
$utf8 = [Text.UTF8Encoding]::new($false)
foreach ($f in Get-ChildItem $from -File -Recurse -Force) {
    $file = Join-Path $to $f.FullName.Substring($from.Length + 1).Replace('@NAME@', $Name)
    New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
    if ($f.Extension -eq '.png') { Copy-Item -LiteralPath $f.FullName $file; continue }
    $text = [IO.File]::ReadAllText($f.FullName).Replace('@NAME@', $Name).Replace('@KEEL@', $keel)
    [IO.File]::WriteAllText($file, $text, $utf8)
}
"Made $to"
if ($Kind -eq 'cpp') {
    $sdk = (Resolve-Path "$PSScriptRoot/../..").Path
    "Build it and put it into the game:"
    "  cmake -S `"$to`" -B `"$to/build`" -A x64 `"-DKEEL_SDK=$sdk`""
    "  cmake --build `"$to/build`" --config Release --target $Name-install"
} else {
    "Try it: put the folder into keel\mods, or run: keelctl install `"$to`""
}
