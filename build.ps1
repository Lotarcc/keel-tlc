<#
.SYNOPSIS
Builds Keel, or one mod.

.EXAMPLE
./build.ps1                     builds everything into build/out
./build.ps1 -Test               builds and runs the offline tests; no game needed
./build.ps1 -Mod HelloKeel      builds a mod from examples or tests/mods (or a path) and copies it into the game;
                                a running game with developer = true in keel.ini reloads it
./build.ps1 -Version 1.2.3      checks that the sources say so too (used for releases)
#>
param(
    [string]$Mod,
    [switch]$Test,
    [string]$Game,
    [string]$Out = "$PSScriptRoot/build",
    [string]$Version,
    [switch]$WarningsAsErrors
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$obj = "$Out/obj"
$bin = "$Out/out"
. "$root/tools/common.ps1"

if ($Version) {
    $h = Get-Content "$root/include/keel/version.h" -Raw
    if ($h -notmatch '#define KEEL_VERSION "([^"]+)"' -or $Matches[1] -ne $Version) { throw "include/keel/version.h does not say $Version." }
}
Import-Msvc

$flags = @('/nologo', '/std:c++20', '/utf-8', '/EHsc', '/O2', '/Zi', '/MT', '/W3', '/permissive-', '/Zc:preprocessor',
    '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/D_CRT_SECURE_NO_WARNINGS', "/I$root/include")
$inner = @("/I$root/src/common", "/I$root/src/core", "/I$root/src/manager", "/I$root/third_party/minhook/include", "/I$root/third_party/lua")
if ($WarningsAsErrors) { $flags += '/WX' }

function Compile($name, $target, [string[]]$src, [string[]]$cl, [string[]]$link) {
    $o = "$obj/$name"
    New-Item -ItemType Directory -Force $o, (Split-Path $target) | Out-Null
    $pdb = [IO.Path]::ChangeExtension($target, 'pdb')
    # PDBALTPATH: only the file name goes into the binary, not the folder it was built in
    $log = & cl.exe @flags @cl /MP "/Fo$o/" "/Fd$o/$name.pdb" "/Fe$target" @src /link /INCREMENTAL:NO /OPT:REF /OPT:ICF /DEBUG `
        "/PDB:$pdb" '/PDBALTPATH:%_PDB%' "/IMPLIB:$o/$name.lib" @link 2>&1
    if ($LASTEXITCODE) { $log | Out-Host; throw "$name failed to build." }
    $log | Where-Object { $_ -match 'warning' } | Out-Host
}
function Sources([string[]]$dirs, [string[]]$except = @()) {
    $dirs | Where-Object { Test-Path "$root/$_" } | ForEach-Object { Get-ChildItem "$root/$_" -Filter *.cpp } |
        Where-Object { $except -notcontains $_.Name } | ForEach-Object FullName
}
function Resource($name, $what, $file) { # version information, as Explorer shows it
    $v = [regex]::Match((Get-Content "$root/include/keel/version.h" -Raw), '#define KEEL_VERSION "(\d+)\.(\d+)\.(\d+)([^"]*)"').Groups
    $n = "$($v[1]),$($v[2]),$($v[3]),0"; $t = "$($v[1]).$($v[2]).$($v[3])$($v[4])"
    New-Item -ItemType Directory -Force "$obj/$name" | Out-Null
    @"
1 VERSIONINFO FILEVERSION $n PRODUCTVERSION $n FILEOS 0x40004 FILETYPE 0x2
BEGIN BLOCK "StringFileInfo" BEGIN BLOCK "040904b0" BEGIN
VALUE "CompanyName", "Keel contributors" VALUE "FileDescription", "$what" VALUE "FileVersion", "$t" VALUE "ProductName", "Keel"
VALUE "ProductVersion", "$t" VALUE "OriginalFilename", "$file" VALUE "LegalCopyright", "MIT license"
END END BLOCK "VarFileInfo" BEGIN VALUE "Translation", 0x409, 1200 END END
"@ | Set-Content "$obj/$name/$name.rc" -Encoding utf8
    & rc.exe /nologo "/fo$obj/$name/$name.res" "$obj/$name/$name.rc" | Out-Host
    if ($LASTEXITCODE) { throw "the version resource of $name failed" }
    "$obj/$name/$name.res"
}
function Build-Mod($dir) { # C++ from the top or src, everything a player needs copied as it is
    $dir = (Resolve-Path $dir).Path; $n = Split-Path $dir -Leaf; $to = "$bin/mods/$n"
    if (Test-Path $to) { Remove-Item -Recurse -Force $to } # what a mod no longer has must not be shipped
    New-Item -ItemType Directory -Force $to | Out-Null
    Get-ChildItem $dir -Exclude *.cpp, *.h, *.hpp, CMakeLists.txt, src, tests, tools, docs, build, sdk, .* | Copy-Item -Destination $to -Recurse -Force
    $cpp = @(Get-ChildItem $dir -Filter *.cpp) + @(Get-ChildItem "$dir/src" -Filter *.cpp -Recurse -ErrorAction Ignore) | ForEach-Object FullName
    if ($cpp) { Compile $n "$to/$n.dll" $cpp @('/LD') @('user32.lib') }
    $n
}

function Lua { # as C++, so that an error in a script unwinds like any other exception
    $o = "$obj/lua"; New-Item -ItemType Directory -Force $o | Out-Null
    $log = & cl.exe /nologo /c /TP /std:c++20 /utf-8 /EHsc /O2 /Zi /MT /W0 /D_CRT_SECURE_NO_WARNINGS /MP "/Fo$o/" "/Fd$o/lua.pdb" "$root/third_party/lua/*.c" 2>&1
    if ($LASTEXITCODE) { $log | Out-Host; throw 'Lua failed to build.' }
    $log = & lib.exe /nologo "/out:$o/lua.lib" "$o/*.obj" 2>&1
    if ($LASTEXITCODE) { $log | Out-Host; throw 'Lua failed to link.' }
    "$o/lua.lib"
}
$minhook = @(Get-ChildItem "$root/third_party/minhook/src/*.c") + (Get-Item "$root/third_party/minhook/src/hde/hde64.c") | ForEach-Object FullName
$sys = @('user32.lib', 'advapi32.lib', 'shell32.lib', 'ole32.lib', 'version.lib')

if ($Mod) {
    $dir = @($Mod, "$root/examples/$Mod", "$root/tests/mods/$Mod") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $dir) { throw "There is no mod called $Mod. Make one with: keelctl new $Mod" }
    $n = Build-Mod $dir
    $to = Join-Path (Get-KeelDir $Game) "mods/$n"
    New-Item -ItemType Directory -Force $to | Out-Null
    Get-ChildItem "$bin/mods/$n" -Exclude *.pdb | Copy-Item -Destination $to -Recurse -Force
    "$n is built and installed."
    return
}
if ($Test) {
    $parts = Get-ChildItem "$root/tests" -Filter 'test_*.cpp' | ForEach-Object { '/DHAVE_' + $_.BaseName.ToUpper() }
    Compile 'tests' "$bin/tests.exe" (@(Sources 'tests') + @(Sources 'src/common', 'src/core', 'src/manager' 'main.cpp') + $minhook) ($inner + $parts) ($sys + (Lua))
    $null = Build-Mod "$root/tests/mods/CrashTest"
    & "$bin/tests.exe" "$bin/mods/CrashTest/CrashTest.dll"
    if ($LASTEXITCODE) { throw 'Tests failed.' }
    return
}
Compile 'keel' "$bin/keel/keel.dll" (@(Sources 'src/common', 'src/core') + $minhook) ($inner + '/LD') ($sys + (Lua) + (Resource 'keel' 'Keel mod loader' 'keel.dll'))
Compile 'dsound' "$bin/dsound.dll" @(Sources 'src/proxy') @('/LD') @("/DEF:$root/src/proxy/dsound.def", '/IGNORE:4222', (Resource 'dsound' 'Starts the Keel mod loader' 'dsound.dll'))
Compile 'keelctl' "$bin/keel/keelctl.exe" @(Sources 'src/common', 'src/manager', 'src/ctl') $inner ($sys + (Resource 'keelctl' 'Keel command line' 'keelctl.exe'))
Get-ChildItem "$root/examples" -Directory | ForEach-Object { $null = Build-Mod $_.FullName }
if (Get-Command dotnet -ErrorAction Ignore) {
    $log = & dotnet build "$root/src/gui/KeelManager.csproj" -c Release -o "$obj/gui" --nologo 2>&1
    if ($LASTEXITCODE) { $log | Out-Host; throw 'Keel Manager failed to build.' }
    Copy-Item "$obj/gui/KeelManager.exe" "$bin/keel/KeelManager.exe" -Force
} else { Write-Warning 'Keel Manager was left out: it needs the .NET SDK.' }
"Built into $bin"
