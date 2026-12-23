# record.ps1 <folder> [-Fps 10] [-Keep 30]: films the game window (nothing else on the screen) until <folder>\stop appears, keeping the last -Keep seconds.
# Every picture is named after the time it was taken, in milliseconds, like the lines of the Probe command "track".
param([Parameter(Mandatory)]$Folder, [int]$Fps = 10, [int]$Keep = 30, [int]$Width = 960, [int]$Seconds = 0)
Add-Type -AssemblyName System.Drawing
Add-Type -Name R -Namespace Film -ReferencedAssemblies System.Drawing.Primitives, System.Drawing.Common -MemberDefinition '[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr w, IntPtr dc, uint f); [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr w, out System.Drawing.Rectangle r); [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();'
[void][Film.R]::SetProcessDPIAware(); $game = Get-Process VoyageSteam-Win64-Shipping -ErrorAction Stop; $w = $game.MainWindowHandle; $r = New-Object System.Drawing.Rectangle
New-Item -ItemType Directory -Force $Folder | Out-Null; Remove-Item "$Folder\*.jpg", "$Folder\stop" -ErrorAction SilentlyContinue
$jpg = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object MimeType -eq 'image/jpeg'; $how = New-Object System.Drawing.Imaging.EncoderParameters 1; $how.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter ([System.Drawing.Imaging.Encoder]::Quality), 80L
$taken = New-Object System.Collections.Queue; $begin = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
while (-not $game.HasExited -and -not (Test-Path "$Folder\stop")) {
    $now = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds(); if ($Seconds -and $now - $begin -gt $Seconds * 1000) { break }
    [void][Film.R]::GetClientRect($w, [ref]$r)
    if ($r.Width -gt 0) {
        $b = New-Object System.Drawing.Bitmap $r.Width, $r.Height; $g = [System.Drawing.Graphics]::FromImage($b); $h = $g.GetHdc(); [void][Film.R]::PrintWindow($w, $h, 3); $g.ReleaseHdc($h); $g.Dispose()
        $s = New-Object System.Drawing.Bitmap $Width, ([int]($Width * $r.Height / $r.Width)); $g = [System.Drawing.Graphics]::FromImage($s); $g.InterpolationMode = 'Low'; $g.DrawImage($b, 0, 0, $s.Width, $s.Height); $g.Dispose(); $b.Dispose(); $s.Save("$Folder\$now.jpg", $jpg, $how); $s.Dispose()
        $taken.Enqueue($now); while ($taken.Count -and $now - $taken.Peek() -gt $Keep * 1000) { Remove-Item "$Folder\$($taken.Dequeue()).jpg" -ErrorAction SilentlyContinue }
    }
    $rest = 1000 / $Fps - ([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() - $now); if ($rest -gt 0) { Start-Sleep -Milliseconds $rest }
}
