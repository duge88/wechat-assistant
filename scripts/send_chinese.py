"""
send_chinese.py — Send Chinese/Unicode text to the focused window via SendInput

Usage:
    python send_chinese.py "要发送的文字"

Uses SendInput with KEYEVENTF_UNICODE to type Unicode characters.
Works on Qt5 WeChat, Electron apps, and most native Win32 text fields.
"""

import sys
import ctypes
import ctypes.wintypes
import time

# Win32 constants
INPUT_KEYBOARD = 1
KEYEVENTF_KEYUP = 0x0002
KEYEVENTF_UNICODE = 0x0004

class KEYBDINPUT(ctypes.Structure):
    _fields_ = [
        ("wVk", ctypes.wintypes.WORD),
        ("wScan", ctypes.wintypes.WORD),
        ("dwFlags", ctypes.c_ulong),
        ("time", ctypes.c_ulong),
        ("dwExtraInfo", ctypes.POINTER(ctypes.c_ulong)),
    ]

class INPUT(ctypes.Structure):
    class _INPUT(ctypes.Union):
        _fields_ = [("ki", KEYBDINPUT)]
    _anonymous_ = ("_input",)
    _fields_ = [
        ("type", ctypes.c_ulong),
        ("_input", _INPUT),
    ]

def send_unicode(text, delay_ms=30):
    """Send Unicode text via SendInput with per-char delay."""
    inputs = []
    for ch in text:
        # Key down
        ki_down = KEYBDINPUT(0, ord(ch), KEYEVENTF_UNICODE, 0, None)
        inp_down = INPUT(INPUT_KEYBOARD)
        inp_down.ki = ki_down
        inputs.append(inp_down)
        
        # Key up
        ki_up = KEYBDINPUT(0, ord(ch), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP, 0, None)
        inp_up = INPUT(INPUT_KEYBOARD)
        inp_up.ki = ki_up
        inputs.append(inp_up)
    
    # Build array
    arr = (INPUT * len(inputs))(*inputs)
    sent = ctypes.windll.user32.SendInput(len(inputs), arr, ctypes.sizeof(INPUT))
    
    if sent != len(inputs):
        print(f"Warning: Sent {sent}/{len(inputs)} keystrokes", file=sys.stderr)
    
    time.sleep(len(text) * delay_ms / 1000.0)

def main():
    if len(sys.argv) < 2:
        print("Usage: python send_chinese.py <text>", file=sys.stderr)
        sys.exit(1)
    
    text = sys.argv[1]
    print(f"Sending {len(text)} characters via SendInput(Unicode)...")
    send_unicode(text)
    print("Done!")

if __name__ == "__main__":
    main()
