# Development helper: .\tests\tools\game.ps1 stop | start | enter     enter = start, choose Continue, wait for the world
# -TestProfile: saves live in %LOCALAPPDATA%\Voyage\Saved_KeelTest, which saves.ps1 profile makes.
param([Parameter(Mandatory)][ValidateSet('stop', 'start', 'enter')]$Do, [switch]$TestProfile, [string]$Game)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\..\tools\common.ps1"
$bin = Get-GameBin $Game
$ctl = "$bin\keel\keelctl.exe"
function Get-Game { Get-Process '*-Win64-Shipping' -ErrorAction Ignore | Where-Object { $_.Path -like "$bin\*" } }
function Start-Game {
    if ($TestProfile) { Start-Process (Get-ItemProperty 'HKCU:\Software\Valve\Steam').SteamExe '-applaunch 1783560 -saveddirsuffix=KeelTest' }
    else { Start-Process 'steam://rungameid/1783560' }
}
if ($Do -eq 'stop') {
    $p = Get-Game
    if ($p) {
        [void]$p.CloseMainWindow()
        if (-not $p.WaitForExit(40000)) { throw 'the game did not close by itself' }
    }
    'stopped'
    return
}
if (-not (Get-Game)) { Start-Game }
Add-Type -Name Msg -Namespace Keel -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr w, uint m, IntPtr a, IntPtr b); [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);'
$ready = $pressed = $false
foreach ($i in 1..100) {
    Start-Sleep 1
    if (-not ($i % 20) -and -not (Get-Game)) { Start-Game } # Steam drops a start while the last game is still closing
    $process = Get-Game; $window = $process.MainWindowHandle
    if ($process.MainWindowTitle -eq 'Mods detected') { [void][Keel.Msg]::PostMessageW([Keel.Msg]::FindWindowExW($window, 0, 'Button', 'OK'), 0xF5, 0, 0); continue } # the game's own question about other mods: OK
    if (-not $pressed -and $window -and (& $ctl find BP_VoyageWelcome_C 2>$null) -match 'Transient') { # "press any key": space, down and up
        [void][Keel.Msg]::PostMessageW($window, 0x100, 0x20, 0x390001)
        [void][Keel.Msg]::PostMessageW($window, 0x101, 0x20, [IntPtr]0xC0390001L)
        $pressed = $true
    }
    if ((& $ctl find BP_VoyageMainMenu_C 2>$null) -match 'Transient') { $ready = $true; break }
}
if (-not $ready) { throw 'no main menu within 100 s' }
"main menu after $i s"
if ($Do -eq 'start') { return }
Start-Sleep 2
& $ctl call (& $ctl get BP_VoyageMainMenu_C ContinueBtn) Click | Out-Null
foreach ($i in 1..100) {
    Start-Sleep 1
    if ((& $ctl status 2>$null) -match 'world /Game/Maps/VoyageWorld') { "in the world after $i s"; Start-Sleep 3; return }
}
throw 'the world did not load'
