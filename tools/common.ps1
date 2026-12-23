# Shared by the scripts of this repository.
function Import-Msvc {
    if (Get-Command cl.exe -ErrorAction Ignore) { return }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw 'Visual Studio Build Tools with C++ are required.' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'The C++ build tools are not installed.' }
    $env:PATH += ";$(Split-Path $vswhere)"
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
    }
    if (-not (Get-Command cl.exe -ErrorAction Ignore)) { throw 'Could not set up the C++ compiler.' }
}
function Get-GameBin($Game) { # the folder with the game's program: -Game, else $env:TLC_GAME, else every Steam library
    $places = @($Game, $env:TLC_GAME) | Where-Object { $_ } | Select-Object -First 1
    if (-not $places) {
        $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction Ignore).SteamPath
        if ($steam) {
            $places = Select-String "$steam\steamapps\libraryfolders.vdf" -Pattern '"path"\s+"([^"]+)"' |
                ForEach-Object { "$($_.Matches[0].Groups[1].Value -replace '\\\\', '\')\steamapps\common\Voyage" }
        }
    }
    foreach ($p in $places) {
        $b = "$p\Voyage\Binaries\Win64"
        if (Test-Path "$b\*-Win64-Shipping.exe") { return $b }
    }
    throw 'The Last Caretaker was not found. Pass -Game "<path to the Voyage folder>".'
}
function Get-KeelDir($Game) {
    $k = Join-Path (Get-GameBin $Game) 'keel'
    if (-not (Test-Path "$k\keel.dll")) { throw 'Keel is not installed. Run .\install.ps1 first.' }
    $k
}
