<#
.SYNOPSIS
    Screenshot a desktop region via CopyFromScreen and save to file.
.DESCRIPTION
    Uses System.Drawing.Graphics.CopyFromScreen to capture a region
    of the desktop. Works for Qt5 WeChat (cannot use standard window capture).
.PARAMETER Output
    Output file path. Default: $env:TEMP\desktop_screenshot.png
.PARAMETER X
    Left coordinate of region (default 0).
.PARAMETER Y
    Top coordinate of region (default 0).
.PARAMETER Width
    Width of region. If 0, uses full screen width.
.PARAMETER Height
    Height of region. If 0, uses full screen height.
.EXAMPLE
    powershell -File screenshot_desktop.ps1 -Output "C:\temp\wechat.png" -X 0 -Y 0 -Width 1560 -Height 1040
#>

param(
    [string]$Output = "$env:TEMP\screenshot.png",
    [int]$X = 0,
    [int]$Y = 0,
    [int]$Width = 0,
    [int]$Height = 0
)

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

# Get screen bounds if width/height not specified
if ($Width -eq 0 -or $Height -eq 0) {
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen
    $bounds = $screen.Bounds
    if ($Width -eq 0) { $Width = $bounds.Width }
    if ($Height -eq 0) { $Height = $bounds.Height }
}

$bounds = [System.Drawing.Rectangle]::FromLTRB($X, $Y, ($X + $Width), ($Y + $Height))
$bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
$graphics = [System.Drawing.Graphics]::FromImage($bmp)
$graphics.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty, $bounds.Size)
$bmp.Save($Output)
$graphics.Dispose()
$bmp.Dispose()

Write-Host "Screenshot saved to: $Output ($($bounds.Width)x$($bounds.Height))"
