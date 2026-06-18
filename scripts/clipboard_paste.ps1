<#
.SYNOPSIS
    Set clipboard text and paste via Ctrl+V (keybd_event).
.DESCRIPTION
    Sets text to clipboard using .NET Clipboard API, then simulates
    Ctrl+V to paste into the focused window.
    Used for pasting into Qt5 WeChat where standard text input is blocked.
.PARAMETER Text
    Text to paste. Supports Unicode/Chinese characters.
.PARAMETER Base64
    Base64-encoded UTF-16LE text (alternative to -Text parameter).
    Use when PowerShell's command-line encoding is unreliable.
.EXAMPLE
    powershell -File clipboard_paste.ps1 -Text "你好世界"
    powershell -File clipboard_paste.ps1 -Base64 "5L2g5aW977yM5LiW55WM"
#>

param(
    [string]$Text = "",
    [string]$Base64 = ""
)

Add-Type -AssemblyName System.Windows.Forms

# Decode text
$pasteText = ""
if ($Base64 -ne "") {
    $bytes = [Convert]::FromBase64String($Base64)
    $pasteText = [System.Text.Encoding]::Unicode.GetString($bytes)
} else {
    $pasteText = $Text
}

if ([string]::IsNullOrEmpty($pasteText)) {
    Write-Error "No text provided. Use -Text or -Base64."
    exit 1
}

# Set clipboard
[System.Windows.Forms.Clipboard]::SetText($pasteText)
Write-Host "Clipboard set: '$pasteText'"
Start-Sleep -Milliseconds 100

# Ctrl+V (keybd_event)
$code = @'
using System;
using System.Runtime.InteropServices;
public class Keyboard {
    [DllImport("user32.dll", SetLastError=true)]
    public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    const uint KEYEVENTF_KEYUP = 0x0002;
    public static void CtrlV() {
        keybd_event(0x11, 0, 0, UIntPtr.Zero);    // Ctrl down
        keybd_event(0x56, 0, 0, UIntPtr.Zero);    // V down
        keybd_event(0x56, 0, KEYEVENTF_KEYUP, UIntPtr.Zero);
        keybd_event(0x11, 0, KEYEVENTF_KEYUP, UIntPtr.Zero);
    }
}
'@
Add-Type -TypeDefinition $code
[Keyboard]::CtrlV()
Write-Host "Ctrl+V sent"
