"""
cap_wechat.py — Screenshot WeChat window via GDI BitBlt

Usage:
    python cap_wechat.py [output_path]

If output_path is omitted, saves to ./wechat_screenshot.png
Supports window selection by HWND or title.
"""

import sys
import os
import ctypes
import ctypes.wintypes

# Windows GDI constants
SRCCOPY = 0x00CC0020
CAPTUREBLT = 0x40000000

def find_window(title_substr):
    """Find a top-level window whose title contains the given substring."""
    EnumWindows = ctypes.windll.user32.EnumWindows
    EnumWindowsProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_int, ctypes.c_int)
    IsWindowVisible = ctypes.windll.user32.IsWindowVisible
    GetWindowText = ctypes.windll.user32.GetWindowTextW
    GetWindowTextLength = ctypes.windll.user32.GetWindowTextLengthW
    
    found = []
    
    def callback(hwnd, _):
        if IsWindowVisible(hwnd):
            length = GetWindowTextLength(hwnd) + 1
            buf = ctypes.create_unicode_buffer(length)
            GetWindowText(hwnd, buf, length)
            if title_substr.lower() in buf.value.lower():
                found.append(hwnd)
        return True
    
    EnumWindows(EnumWindowsProc(callback), 0)
    return found

def capture_window(hwnd, output_path):
    """Capture a window's client area using GDI BitBlt."""
    user32 = ctypes.windll.user32
    gdi32 = ctypes.windll.gdi32
    
    # Get window rect
    rect = ctypes.wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    width = rect.right - rect.left
    height = rect.bottom - rect.top
    
    if width <= 0 or height <= 0:
        print("Error: Invalid window dimensions", file=sys.stderr)
        return False
    
    # Get window DC
    hwnd_dc = user32.GetDC(hwnd)
    mem_dc = gdi32.CreateCompatibleDC(hwnd_dc)
    hbitmap = gdi32.CreateCompatibleBitmap(hwnd_dc, width, height)
    gdi32.SelectObject(mem_dc, hbitmap)
    
    # BitBlt: capture from (0,0) relative to window
    gdi32.BitBlt(mem_dc, 0, 0, width, height, hwnd_dc, 0, 0, SRCCOPY | CAPTUREBLT)
    
    # Save bitmap
    BITMAPFILEHEADER = ctypes.c_byte * 14
    BITMAPINFOHEADER = ctypes.c_byte * 40
    
    bf = BITMAPFILEHEADER()
    bi = BITMAPINFOHEADER()
    
    # Get bitmap bits
    bmp = ctypes.wintypes.BITMAP()
    gdi32.GetObject(ctypes.c_int(hbitmap), ctypes.sizeof(bmp), ctypes.byref(bmp))
    
    # Write to file
    with open(output_path, 'wb') as f:
        # BMP header
        f.write(b'BM')
        # File size placeholder
        f.write((0).to_bytes(4, 'little'))
        # Reserved
        f.write((0).to_bytes(2, 'little'))
        f.write((0).to_bytes(2, 'little'))
        # Offset to pixel data
        offset = 14 + 40
        f.write(offset.to_bytes(4, 'little'))
        
        # DIB header
        f.write((40).to_bytes(4, 'little'))  # header size
        f.write(bmp.bmWidth.to_bytes(4, 'little', signed=True))
        f.write(bmp.bmHeight.to_bytes(4, 'little', signed=True))
        f.write((1).to_bytes(2, 'little'))  # planes
        f.write(bmp.bmBitsPixel.to_bytes(2, 'little'))  # bpp
        f.write((0).to_bytes(4, 'little'))  # compression
        f.write((0).to_bytes(4, 'little'))  # image size
        f.write((0).to_bytes(4, 'little'))  # x pixels per meter
        f.write((0).to_bytes(4, 'little'))  # y pixels per meter
        f.write((0).to_bytes(4, 'little'))  # colors used
        f.write((0).to_bytes(4, 'little'))  # important colors
        
        # Pixel data with stride alignment
        stride = ((bmp.bmWidth * bmp.bmBitsPixel + 31) // 32) * 4
        data = (ctypes.c_byte * (stride * abs(bmp.bmHeight)))()
        gdi32.GetDIBits(mem_dc, hbitmap, 0, abs(bmp.bmHeight), data,
                        ctypes.byref(ctypes.c_int(0)), 0)
        f.write(bytes(data))
    
    # Cleanup
    gdi32.DeleteObject(hbitmap)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(hwnd, hwnd_dc)
    
    print(f"Screenshot saved to: {output_path} ({width}x{height})")
    return True

def main():
    output = sys.argv[1] if len(sys.argv) > 1 else "wechat_screenshot.png"
    
    # Try to find WeChat window
    windows = find_window("微信")
    if not windows:
        print("Error: No WeChat window found", file=sys.stderr)
        sys.exit(1)
    
    # Use the first matching window
    hwnd = windows[0]
    print(f"Found WeChat window: HWND={hwnd:#x}")
    
    if not capture_window(hwnd, output):
        sys.exit(1)

if __name__ == "__main__":
    main()
