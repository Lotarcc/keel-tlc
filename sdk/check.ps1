<#
.SYNOPSIS
Tries the SDK the way a mod author gets it: copied to a folder of its own, with spaces in the path. Builds, packs and
installs the C++ template and the examples with CMake, and compiles every C++ sample of docs/authors. The game is not
touched: installing goes to a made-up game folder.

.EXAMPLE
./sdk/check.ps1 -Out C:/somewhere/sdk-check
#>
param(
    [string]$Out, # a folder that does not exist yet; empty: build/sdk-check/<time>
    [string]$CMake = 'cmake',
    [string]$Generator, # empty: CMake's choice, Visual Studio
    [switch]$DocsOnly
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
. "$root/tools/common.ps1"
Import-Msvc
if (-not (Get-Command $CMake -ErrorAction Ignore)) {
    $CMake = Get-ChildItem "$env:VSINSTALLDIR/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" | ForEach-Object FullName
}
# always a new folder, so there is never anything to delete
if (-not $Out) { $Out = "$root/build/sdk-check/$(Get-Date -Format 'yyyy-MM-dd_HH-mm-ss')" }
if (Test-Path $Out) { throw "$Out is there already. Choose a folder that does not exist yet." }
$Out = (New-Item -ItemType Directory -Force $Out).FullName
$sdk = "$Out/Keel SDK"
New-Item -ItemType Directory "$sdk/docs", "$sdk/sdk" -Force | Out-Null
Copy-Item "$root/include" $sdk -Recurse
Copy-Item "$root/examples" $sdk -Recurse
Copy-Item "$root/sdk/cmake", "$root/sdk/templates" "$sdk/sdk" -Recurse

$script:bad = 0; $script:ran = 0
function Check($what, [bool]$good) { $script:ran++; if (-not $good) { $script:bad++; "FAIL  $what" } }
function Run($what, [string[]]$with) {
    $log = & $CMake @with 2>&1
    Check $what ($LASTEXITCODE -eq 0)
    if ($LASTEXITCODE) { $log | Out-Host }
    # a mod author must not meet warnings from the SDK
    # (verify-keel_sdk: CMake minds that a file on this PC, which only this check uses, has no checksum)
    $warnings = $log | Where-Object { $_ -match '\bwarning\b' -and $_ -notmatch ' 0 Warning|verify-keel_sdk' }
    Check "$what, without warnings" (-not $warnings)
    if ($warnings) { $warnings | Out-Host }
}
$how = $Generator ? @('-G', $Generator) : @('-A', 'x64')
# nothing on this PC may be found by accident
$env:KEEL_SDK = $env:KEEL_GAME = ''
$game = "$Out/game/Voyage/Binaries/Win64/keel"
New-Item -ItemType Directory "$game/mods" -Force | Out-Null
$to = @("-DKEEL_GAME=$Out/game", '-DKEELCTL=KEELCTL-NOTFOUND')

if (-not $DocsOnly) {
    # ------------------------------------------------ the template
    foreach ($kind in 'cpp', 'lua', 'content') { $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$sdk/sdk/templates/new-mod.ps1" "My_$kind" -Kind $kind -In $Out }
    $left = Get-ChildItem "$Out/My_*" -File -Recurse -Force | Where-Object { $_.FullName -match '@' -or ($_.Extension -ne '.png' -and (Get-Content $_ -Raw) -match '@(NAME|KEEL|SDK)@') }
    Check 'every placeholder is filled in' (-not $left)
    Check 'files with a dot in front come along' ((Test-Path "$Out/My_cpp/.gitignore") -and (Test-Path "$Out/My_cpp/.github/workflows/build.yml"))
    $says = [regex]::Match((Get-Content "$root/include/keel/version.h" -Raw), 'KEEL_VERSION "([^"]+)"').Groups[1].Value
    Check "the template uses this SDK ($says)" ((Get-Content "$Out/My_cpp/CMakeLists.txt" -Raw).Contains("KEEL_SDK_VERSION $says)"))

    $b = "$Out/build cpp"
    Run 'template: configure' (@('-S', "$Out/My_cpp", '-B', $b, "-DKEEL_SDK=$sdk") + $how + $to)
    Run 'template: build' @('--build', $b, '--config', 'Release')
    $mod = "$b/mods/My_cpp"
    Check 'the folder has what a player needs and nothing else' (((Get-ChildItem $mod -Recurse -File).Name | Sort-Object) -join ' ' | ForEach-Object { $_ -eq 'mod.ini My_cpp.dll settings.ini' })
    Check 'symbols lie elsewhere' (Test-Path "$b/symbols/My_cpp.pdb")
    $dump = (& dumpbin.exe /nologo /headers /dependents /exports "$mod/My_cpp.dll") -join "`n"
    Check 'exports' ($dump -match 'keel_mod_api' -and $dump -match 'keel_mod_load' -and $dump -match 'keel_mod_exit')
    Check 'needs no runtime' ($dump -notmatch '(?i)vcruntime|msvcp|ucrtbase')
    $bytes = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes("$mod/My_cpp.dll"))
    Check 'no folder of this PC in the DLL' (-not ($bytes.Contains($Out) -or $bytes.Contains($Out.Replace('\', '/')) -or $bytes -match '(?i)\\users\\'))
    # a file that goes away or changes, without a change of the code
    Set-Content "$Out/My_cpp/config.ini" "[message]`nseconds = 5"
    Run 'template: configure again' @('-S', "$Out/My_cpp", '-B', $b)
    Run 'template: build with one more file' @('--build', $b, '--config', 'Release')
    Check 'the new file is there' (Test-Path "$mod/config.ini")
    Remove-Item "$Out/My_cpp/config.ini"
    Add-Content "$Out/My_cpp/settings.ini" "`n# changed"
    Run 'template: configure without it' @('-S', "$Out/My_cpp", '-B', $b)
    Run 'template: install' @('--build', $b, '--config', 'Release', '--target', 'My_cpp-install')
    Check 'installed' ((Test-Path "$game/mods/My_cpp/My_cpp.dll") -and -not (Test-Path "$game/mods/My_cpp/config.ini") -and (Get-Content "$game/mods/My_cpp/settings.ini" -Raw).Contains('# changed'))
    Run 'template: zip' @('--build', $b, '--config', 'Release', '--target', 'My_cpp-zip')
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead("$b/My_cpp-0.1.0.zip")
    $names = ($zip.Entries.FullName | Where-Object { $_ -notlike '*/' } | Sort-Object) -join ' '
    $zip.Dispose()
    $in = 'Voyage/Binaries/Win64/keel/mods/My_cpp'
    Check 'what is in the zip' ($names -eq "$in/mod.ini $in/My_cpp.dll $in/settings.ini")
    Run 'template: debug build' @('--build', $b, '--config', 'Debug')

    # the SDK as a download, from a zip like the one of a release
    Push-Location $sdk; & $CMake -E tar cf "$Out/sdk.zip" --format=zip -- include sdk; Pop-Location
    Run 'template: configure with a downloaded SDK' (@('-S', "$Out/My_cpp", '-B', "$Out/build fetch", "-DKEEL_SDK_URL=$($Out.Replace('\', '/'))/sdk.zip") + $how + $to)
    Run 'template: build with a downloaded SDK' @('--build', "$Out/build fetch", '--config', 'Release')

    # ------------------------------------------------ mistakes are explained
    $null = New-Item -ItemType Directory "$Out/wrong"
    foreach ($w in @(
            @('SOURCES a.cpp ASSETS nothing', 'there is no asset'),
            @('a.cpp', 'does not belong here'),
            @('ASSETS a.cpp', 'SOURCES is missing'))) {
        Set-Content "$Out/wrong/CMakeLists.txt" "cmake_minimum_required(VERSION 3.21)`nproject(Wrong LANGUAGES CXX)`nfind_package(Keel CONFIG REQUIRED PATHS `"$($sdk.Replace('\', '/'))/sdk`" NO_DEFAULT_PATH)`nkeel_add_mod(Wrong $($w[0]))"
        Set-Content "$Out/wrong/a.cpp" ''
        $log = (& $CMake -S "$Out/wrong" -B "$Out/build wrong" @how @to 2>&1) -join ' '
        Check "explains: $($w[1])" ($LASTEXITCODE -ne 0 -and ($log -replace '\s+', ' ').Contains($w[1]))
    }

    # ------------------------------------------------ the examples
    $b = "$Out/build examples"
    Run 'examples: configure' (@('-S', "$sdk/examples", '-B', $b) + $how + $to)
    Run 'examples: build' @('--build', $b, '--config', 'Release')
    foreach ($e in Get-ChildItem "$sdk/examples" -Directory | Where-Object { Test-Path "$_/*.cpp" }) {
        Check "example $($e.Name)" ((Test-Path "$b/mods/$($e.Name)/$($e.Name).dll") -and (Test-Path "$b/mods/$($e.Name)/mod.ini"))
    }
    Check 'assets come along' (Test-Path "$b/mods/Lantern/model/lantern.obj")
}

# ---------------------------------------------------------------- the samples in the documentation
# A block marked ```cpp is a whole file if it has #include or KEEL_MOD in it, else the inside of a function of a mod.
$samples = "$Out/samples"; New-Item -ItemType Directory $samples | Out-Null
$n = 0
foreach ($doc in Get-ChildItem "$root/docs/authors" -Filter *.md) {
    $text = (Get-Content $doc -Raw) -replace "`r`n", "`n"
    foreach ($m in [regex]::Matches($text, '(?ms)^```cpp\n(.*?)^```')) {
        $code = $m.Groups[1].Value
        $line = $text.Substring(0, $m.Index).Split("`n").Count + 1
        $n++
        $file = "$samples/$($doc.BaseName)_$line.cpp"
        $where = "#line $line `"$($doc.Name)`"`n"
        if ($code -match '(?m)^\s*#include') { $code = $where + $code }
        else { # KEEL_MOD in it: as it is, behind the headers
            $all = (Get-ChildItem "$root/include/keel" -Filter *.hpp | ForEach-Object { "#include <keel/$($_.Name)>" }) -join "`n"
            $head = "$all`n#include <windows.h>`n"
            $code = $code -match '(?m)^KEEL_(MOD|UNLOAD)\b' ? "$head$where$code" :
                "$head`nusing namespace keel::math;`nvoid sample(keel::Object door, keel::Object lamp, keel::Player player, float dt) {`n(void)door, (void)lamp, (void)player, (void)dt;`n$where$code`n}"
        }
        Set-Content $file $code -Encoding utf8
    }
}
if ($n) {
    # samples declare things only to show them
    $log = & cl.exe /nologo /c /MP /std:c++20 /utf-8 /permissive- /Zc:preprocessor /EHsc /W4 /wd4100 /wd4101 /wd4189 /wd4505 /DNOMINMAX "/I$root/include" "/Fo$samples/" "$samples/*.cpp" 2>&1
    $failed = $log | Where-Object { $_ -match '(error|warning) C' }
    Check "the $n C++ samples of the documentation" ($LASTEXITCODE -eq 0 -and -not $failed)
    $failed | Out-Host
}
"$ran checks, $bad failed, $n samples"
if ($bad) { exit 1 }
