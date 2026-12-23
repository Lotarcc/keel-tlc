<#
.SYNOPSIS
Packs a finished build into the files of a release, and refuses if something about them is wrong.

.DESCRIPTION
Run ./build.ps1 and build Keel Manager into build/out/keel first. Makes, in build/release:
    Keel-<v>.zip           for players, laid out from the game folder
    KeelManager-<v>.zip    the desktop manager and the command line
    keel-sdk-<v>.zip       for mod authors
    Keel-symbols-<v>.zip   to read crash reports
    SHA256SUMS             what the files must be
    release-notes.md       this version's part of CHANGELOG.md
Files with these names from an earlier run, of any version, are deleted first. Nothing else in the folder is touched.

.PARAMETER Dist
Another folder for these files.

.EXAMPLE
./tools/release.ps1                   a dry run with the version the sources have
./tools/release.ps1 -Version 1.2.3    a release: the sources must say 1.2.3 and the changelog must have its date
#>
param(
    [string]$Version,
    [string]$Out = "$PSScriptRoot/../build",
    [string]$Dist
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath("$PSScriptRoot/..")
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
$Dist = $Dist ? [IO.Path]::GetFullPath($Dist, (Get-Location).Path) : (Join-Path $Out 'release')
$bin = Join-Path $Out 'out'

# ---------------------------------------------------------------- versions
$header = Get-Content "$root/include/keel/version.h" -Raw
if ($header -notmatch '#define KEEL_VERSION "([^"]+)"') { throw 'include/keel/version.h has no version.' }
$v = $Matches[1]
if ($Version -and $Version -ne $v) { throw "This is the release of $Version, but include/keel/version.h says $v." }
$numbers = foreach ($part in 'MAJOR', 'MINOR', 'PATCH') { [regex]::Match($header, "#define KEEL_VERSION_$part (\d+)").Groups[1].Value }
if (($numbers -join '.') -ne ($v -replace '[-+].*')) { throw "include/keel/version.h says $v and $($numbers -join '.')." }

$log = (Get-Content "$root/CHANGELOG.md" -Raw) -replace "`r`n", "`n"
$section = [regex]::Match($log, "(?ms)^## \[$([regex]::Escape($v))\] - (?<date>[^\n]+)\n(?<text>.*?)(?=^## \[|^\[[^\]\n]+\]: |\z)")
if (-not $section.Success) { throw "CHANGELOG.md has no section '## [$v] - <date>'." }
if ($Version -and $section.Groups['date'].Value.Trim() -notmatch '^\d{4}-\d\d-\d\d$') { throw "The section of $v in CHANGELOG.md needs a date like 2027-01-31." }
$notes = $section.Groups['text'].Value.Trim()
if (-not $notes) { throw "The section of $v in CHANGELOG.md is empty." }

$binaries = @{
    'dsound.dll'      = "$bin/dsound.dll"
    'keel.dll'        = "$bin/keel/keel.dll"
    'keelctl.exe'     = "$bin/keel/keelctl.exe"
    'KeelManager.exe' = "$bin/keel/KeelManager.exe"
}
foreach ($b in $binaries.GetEnumerator()) {
    if (-not (Test-Path $b.Value -PathType Leaf)) { throw "$($b.Value) is missing. Build first." }
    $says = (Get-Item $b.Value).VersionInfo.ProductVersion
    if ($says -ne $v) { throw "$($b.Key) says it is version '$says', not $v. Build again." }
}

# ---------------------------------------------------------------- nothing about the PC it was built on
# As text of one byte and of two bytes per letter, whichever slash. Latin-1 keeps every byte, so it can be searched as a string.
function Find-Text([string]$file, [string[]]$texts) {
    $bytes = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes($file))
    foreach ($t in $texts) {
        foreach ($s in ($t -replace '/', '\'), ($t -replace '\\', '/')) {
            foreach ($p in $s, ($s.ToCharArray() -join "`0")) {
                if ($bytes.Contains($p, [StringComparison]::OrdinalIgnoreCase)) { return $s }
            }
        }
    }
}
$private = @($root, $Out) + @($env:USERPROFILE | Where-Object { $_ }) | Select-Object -Unique
foreach ($b in $binaries.GetEnumerator()) {
    if ($found = Find-Text $b.Value (@('\Users\') + $private)) { throw "$($b.Key) contains the local path '$found'. It must not be published." }
}

# ---------------------------------------------------------------- archives
New-Item -ItemType Directory -Force $Dist | Out-Null
Get-ChildItem -LiteralPath $Dist -File | Where-Object Name -match '^((Keel|KeelManager|keel-sdk|Keel-symbols)-\d+\.\d+\.\d+.*\.zip|SHA256SUMS|release-notes\.md)$' | Remove-Item -Force
$made = [Collections.Generic.List[string]]::new()
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

# $content: place in the archive -> a file, a folder, or @{ text = '...' }
function New-Archive([string]$name, [Collections.IDictionary]$content, [string[]]$only) {
    $files = [Collections.Generic.SortedDictionary[string, object]]::new([StringComparer]::Ordinal)
    foreach ($c in $content.GetEnumerator()) {
        if ($c.Value -is [Collections.IDictionary]) { $files[$c.Key] = $c.Value; continue }
        if (Test-Path $c.Value -PathType Leaf) { $files[$c.Key] = $c.Value; continue }
        if (-not (Test-Path $c.Value -PathType Container)) { throw "$name needs $($c.Value), which is missing." }
        $dir = (Resolve-Path $c.Value).Path
        $in = @(Get-ChildItem $dir -File -Recurse -Force)
        if (-not $in) { throw "$name needs files in $($c.Value), which is empty." }
        foreach ($f in $in) { $files["$($c.Key)/$([IO.Path]::GetRelativePath($dir, $f.FullName) -replace '\\', '/')"] = $f.FullName }
    }
    foreach ($f in $files.GetEnumerator()) {
        if ($only -and [IO.Path]::GetExtension($f.Key) -notin $only) { throw "$($f.Key) must not be in ${name}: only $($only -join ', ') are allowed." }
        if ($f.Value -is [string] -and $f.Key -notlike '*.pdb' -and ($found = Find-Text $f.Value $private)) { throw "$($f.Key) contains the local path '$found'." }
    }
    $zip = [IO.Compression.ZipFile]::Open("$Dist/$name", 'Create')
    try {
        foreach ($f in $files.GetEnumerator()) {
            if ($f.Value -is [string]) { $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.Value, $f.Key, 'SmallestSize'); continue }
            $text = $f.Value.text -replace "`r?`n", "`r`n"
            $w = [IO.StreamWriter]::new($zip.CreateEntry($f.Key).Open())
            try { $w.Write($text) } finally { $w.Dispose() }
        }
    } finally { $zip.Dispose() }
    $made.Add($name)
    "$name  $($files.Count) files, $([math]::Ceiling((Get-Item "$Dist/$name").Length / 1KB)) KB"
}

$hint = @'
Mods go here, one folder for each mod:

    keel\mods\DockCrane\mod.ini
    keel\mods\DockCrane\DockCrane.dll
    ...

Close the game before you add or remove one. Then start it and open MODS in the main menu.

A mod with a .dll is an ordinary program with full access to your PC. Install only mods from people you trust.

Help: https://github.com/Lotarcc/keel-tlc
'@
$game = 'Voyage/Binaries/Win64'
# Mod sites hold back downloads with programs or scripts in them, so this one has neither.
New-Archive "Keel-$v.zip" ([ordered]@{
        "$game/dsound.dll"                    = $binaries['dsound.dll']
        "$game/keel/keel.dll"                 = $binaries['keel.dll']
        "$game/keel/LICENSE.txt"              = "$root/LICENSE"
        "$game/keel/THIRD_PARTY_NOTICES.txt"  = "$root/THIRD_PARTY_NOTICES.txt"
        "$game/keel/mods/README.txt"          = @{ text = $hint }
    }) -only '.dll', '.txt'
New-Archive "KeelManager-$v.zip" ([ordered]@{
        'KeelManager.exe'         = $binaries['KeelManager.exe']
        'keelctl.exe'             = $binaries['keelctl.exe']
        'LICENSE.txt'             = "$root/LICENSE"
        'THIRD_PARTY_NOTICES.txt' = "$root/THIRD_PARTY_NOTICES.txt"
        'sdk/templates'           = "$root/sdk/templates"
    })
# The same places as in the repository, so that everything in it finds the rest.
New-Archive "keel-sdk-$v.zip" ([ordered]@{
        'LICENSE'         = "$root/LICENSE"
        'README.md'       = "$root/sdk/README.md"
        'CHANGELOG.md'    = "$root/CHANGELOG.md"
        'CONTRIBUTING.md' = "$root/CONTRIBUTING.md"
        'SECURITY.md'     = "$root/SECURITY.md"
        'include'         = "$root/include"
        'examples'        = "$root/examples"
        'sdk/cmake'       = "$root/sdk/cmake"
        'sdk/templates'   = "$root/sdk/templates"
        'docs'            = "$root/docs"
    })

$symbols = [ordered]@{ 'dsound.pdb' = "$bin/dsound.pdb"; 'keel.pdb' = "$bin/keel/keel.pdb"; 'keelctl.pdb' = "$bin/keel/keelctl.pdb" }
foreach ($s in $symbols.Values) { if (-not (Test-Path $s)) { throw "$s is missing. Build first." } }
# Symbols name every source file with its folder. On GitHub that is nobody's folder; on a PC it is somebody's.
if (-not $env:GITHUB_ACTIONS -and ($symbols.Values | Where-Object { Find-Text $_ @($env:USERPROFILE) })) {
    Write-Warning "Keel-symbols-$v.zip was left out: symbols built here contain your user name. GitHub makes the ones that are published."
} else {
    New-Archive "Keel-symbols-$v.zip" $symbols
}

$utf8 = [Text.UTF8Encoding]::new($false)
$sums = $made | Sort-Object | ForEach-Object { "$((Get-FileHash -LiteralPath "$Dist/$_" -Algorithm SHA256).Hash.ToLowerInvariant())  $_`n" }
[IO.File]::WriteAllText("$Dist/SHA256SUMS", -join $sums, $utf8)
[IO.File]::WriteAllText("$Dist/release-notes.md", "$notes`n", $utf8)
"Everything is in $Dist"
