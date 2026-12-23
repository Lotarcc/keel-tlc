<#
.SYNOPSIS
Compiles every public header on its own, as strictly as a careful mod author would: /W4 /WX, with and without windows.h
in front (and its min and max macros), and keel_api.h as C as well. Then links all of them into one DLL from two files.

.EXAMPLE
./tests/headers.ps1 -Out C:/somewhere/headers
#>
param(
    [string]$Include = "$PSScriptRoot/../include",
    [string]$Out = "$PSScriptRoot/../build/headers"
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../tools/common.ps1"
Import-Msvc

$Include = (Resolve-Path $Include).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$cpp = @('/nologo', '/c', '/std:c++20', '/utf-8', '/permissive-', '/Zc:preprocessor', '/Zc:__cplusplus', '/EHsc', '/W4', '/WX', "/I$Include")
$before = [ordered]@{
    'alone'                      = ''
    'after windows.h'            = "#include <windows.h>`n"
    'after windows.h, no minmax' = "#define NOMINMAX`n#define WIN32_LEAN_AND_MEAN`n#include <windows.h>`n"
}
$bad = 0; $ran = 0
function Try-Compile($what, $name, $text, $flags) {
    $script:ran++
    $src = "$Out/$name"
    Set-Content $src $text -Encoding utf8
    $log = & cl.exe @flags "/Fo$src.obj" $src 2>&1
    if ($LASTEXITCODE) { $script:bad++; "FAIL  $what"; $log | Select-Object -Skip 1 | Out-Host }
}
$headers = Get-ChildItem "$Include/keel" -File | Where-Object Extension -In '.h', '.hpp' | Sort-Object Name
foreach ($h in $headers) {
    $i = 0
    foreach ($b in $before.GetEnumerator()) {
        # twice: a header must also bear being included again
        Try-Compile "$($h.Name) $($b.Key)" "$($h.BaseName)_$(($i++)).cpp" "$($b.Value)#include <keel/$($h.Name)>`n#include <keel/$($h.Name)>`n" $cpp
    }
}
foreach ($h in $headers | Where-Object Extension -EQ '.h') {
    Try-Compile "$($h.Name) as C" "$($h.BaseName).c" "#include <keel/$($h.Name)>`nint keel_unused;`n" @('/nologo', '/c', '/TC', '/std:c11', '/utf-8', '/W4', '/WX', "/I$Include")
}
# In two files of one mod: nothing in the headers may be defined twice
$all = ($headers | ForEach-Object { "#include <keel/$($_.Name)>" }) -join "`n"
Try-Compile 'all headers, first file' 'both_a.cpp' "$all`nvoid other();`nKEEL_MOD { other(); }`n" $cpp
# and every kind of value goes through the templates, whose bodies are only checked once they are used
$use = @'
template <class T> static void use(const keel::Object& o, T v) {
    o.set("A", v);
    o.call("B", v);
    o.set("A", o.template get<T>("A"));
}
void other() {
    keel::Object o = keel::player().pawn;
    use(o, 1), use(o, 1u), use(o, 1.5), use(o, 1.5f), use(o, true), use(o, (uint8_t)1), use(o, (int64_t)1);
    use(o, std::string("x")), use(o, o), use(o, keel::Vector{}), use(o, std::vector<int>{1}), use(o, std::vector{o});
    static keel::Setting<double> number{"a", 1};
    static keel::Setting<keel::Color> tint{"b", {}};
    number.set(number + 1), tint.set(tint);
    keel::log(keel::Key("k", "E").name());
}
'@
Try-Compile 'all headers, second file' 'both_b.cpp' "$all`n$use" $cpp
if (-not $bad) {
    $ran++
    $log = & link.exe /nologo /dll "/out:$Out/both.dll" "/implib:$Out/both.lib" "$Out/both_a.cpp.obj" "$Out/both_b.cpp.obj" 2>&1
    if ($LASTEXITCODE) { $bad++; 'FAIL  all headers in one DLL'; $log | Out-Host }
}
"$ran checks, $bad failed"
if ($bad) { exit 1 }
