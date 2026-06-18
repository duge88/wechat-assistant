/**
 * touch-cli.c — Windows Touch & Mouse Injection CLI Tool
 *
 * Compile (MSVC):   cl touch-cli.c /Fe:touch-cli.exe
 * Compile (MinGW):  gcc touch-cli.c -o touch-cli.exe -luser32
 *
 * Touch commands (content-area only; title bar buttons need --click):
 *   touch-cli.exe tap <x> <y>               # Single touch tap
 *   touch-cli.exe long-press <x> <y> <ms>   # Long press
 *   touch-cli.exe swipe <x1> <y1> <x2> <y2> [ms]
 *   touch-cli.exe double-tap <x> <y>        # Double tap
 *   touch-cli.exe two-finger-tap <x> <y>    # Two-finger tap
 *   touch-cli.exe pinch <cx> <cy> <dx1> <dy1> <dx2> <dy2> [ms]
 *   touch-cli.exe expand <cx> <cy> <dx1> <dy1> <dx2> <dy2> [ms]
 *
 * Mouse commands (works on title bar buttons & non-client area):
 *   touch-cli.exe click <x> <y>             # Single mouse click
 *   touch-cli.exe dblclick <x> <y>           # Double mouse click
 *   touch-cli.exe rclick <x> <y>             # Right mouse click
 *
 * Utility:
 *   touch-cli.exe --focus <title> <cmd> <args...>
 *   touch-cli.exe --locate <title>
 *
 * Requires: Windows 8+ (touch), Windows XP+ (mouse)
 *
 * Based on hecomi/uTouchInjection reference implementation.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#pragma comment(lib, "user32.lib")

// --- Window Focus ---
struct enum_ctx { const char *substr; HWND found; };
static BOOL CALLBACK enum_proc(HWND h, LPARAM lp)
{
    struct enum_ctx *c = (struct enum_ctx *)lp;
    char buf[256];
    if (GetWindowTextA(h, buf, sizeof(buf)) && strstr(buf, c->substr)) {
        c->found = h;
        return FALSE;
    }
    return TRUE;
}

static void bring_window_to_front(const char *title)
{
    HWND hwnd = FindWindowA(NULL, title);
    if (!hwnd) {
        struct enum_ctx ctx = {title, NULL};
        EnumWindows(enum_proc, (LPARAM)&ctx);
        hwnd = ctx.found;
    }
    if (!hwnd) {
        fprintf(stderr, "DEB: window containing '%s' not found\n", title);
        return;
    }
    char buf[256];
    GetWindowTextA(hwnd, buf, sizeof(buf));
    fprintf(stderr, "DEB: found window '%s' (HWND=%p), bringing to front...\n", buf, (void*)hwnd);
    ShowWindow(hwnd, SW_RESTORE);
    if (!SetForegroundWindow(hwnd)) {
        fprintf(stderr, "DEB: SetForegroundWindow failed (err %lu)\n", GetLastError());
        // AttachThreadInput fallback
        DWORD myTid = GetCurrentThreadId();
        DWORD fgTid = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
        if (fgTid && myTid != fgTid) {
            AttachThreadInput(myTid, fgTid, TRUE);
            SetForegroundWindow(hwnd);
            AttachThreadInput(myTid, fgTid, FALSE);
        }
    }
    Sleep(200);
}

// --- Session ID debug ---
static void print_current_session(void)
{
    DWORD sessionId = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &sessionId)) {
        fprintf(stderr, "DEB: ProcessIdToSessionId failed (err %lu)\n", GetLastError());
        return;
    }
    fprintf(stderr, "DEB: Current process session ID: %lu\n", sessionId);
}
// Based on hecomi/uTouchInjection Pointer.cpp
static void init_contact(POINTER_TOUCH_INFO *contact, UINT32 id, INT32 x, INT32 y,
                          POINTER_FLAGS flags, int area, int pressure)
{
    memset(contact, 0, sizeof(POINTER_TOUCH_INFO));

    contact->pointerInfo.pointerType = PT_TOUCH;
    contact->pointerInfo.pointerId   = id;
    contact->pointerInfo.ptPixelLocation.x = x;
    contact->pointerInfo.ptPixelLocation.y = y;
    contact->pointerInfo.pointerFlags = flags;

    contact->touchFlags = TOUCH_FLAG_NONE;
    contact->touchMask  = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
    contact->orientation = 90;
    contact->pressure    = pressure;

    contact->rcContact.left   = x - area;
    contact->rcContact.top    = y - area;
    contact->rcContact.right  = x + area;
    contact->rcContact.bottom = y + area;
}

// --- High-precision sleep ---
static void precise_sleep(DWORD ms) {
    if (ms > 0) {
        HANDLE timer = CreateWaitableTimer(NULL, TRUE, NULL);
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)ms * 10000LL;
            SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
            WaitForSingleObject(timer, INFINITE);
            CloseHandle(timer);
        } else {
            Sleep(ms);
        }
    }
}

// ============================================================
// Gesture implementations
// ============================================================

// Internal: touch-tap at absolute screen coords (no window lookup)
static int cmd_tap_xy(INT32 x, INT32 y)
{
    int area = 2;
    int pressure = 32000;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "tap: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contact;

    // Down
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "tap: InjectTouchInput (down) failed (error %lu)\n", GetLastError());
        return 1;
    }

    precise_sleep(50);

    // Up
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "tap: InjectTouchInput (up) failed (error %lu)\n", GetLastError());
        return 1;
    }

    return 0;
}

static int cmd_tap(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli tap <x> <y>\n");
        return 1;
    }
    return cmd_tap_xy(atoi(argv[1]), atoi(argv[2]));
}

// Internal: touch-swipe at absolute screen coords
static int cmd_swipe_xy(INT32 x1, INT32 y1, INT32 x2, INT32 y2, int duration_ms)
{
    if (duration_ms < 10) duration_ms = 10;
    int steps = duration_ms / 10;
    if (steps < 2) steps = 2;
    if (steps > 200) steps = 200;

    int area = 2;
    int pressure = 32000;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "swipe: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contact;

    // Down at start
    init_contact(&contact, 0, x1, y1,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "swipe: InjectTouchInput (down) failed (error %lu)\n", GetLastError());
        return 1;
    }

    precise_sleep(30);

    // Move in steps
    for (int i = 1; i < steps; i++) {
        INT32 cx = x1 + (INT32)((double)(x2 - x1) * i / (steps - 1));
        INT32 cy = y1 + (INT32)((double)(y2 - y1) * i / (steps - 1));
        init_contact(&contact, 0, cx, cy,
            POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
            area, pressure);
        if (!InjectTouchInput(1, &contact)) {
            fprintf(stderr, "swipe: move step %d failed\n", i);
            return 1;
        }
        precise_sleep(10);
    }

    // Up at end
    init_contact(&contact, 0, x2, y2,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "swipe: InjectTouchInput (up) failed (error %lu)\n", GetLastError());
        return 1;
    }

    return 0;
}

static int cmd_long_press(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: touch-cli long-press <x> <y> <ms>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);
    DWORD hold_ms = atoi(argv[3]);
    if (hold_ms < 100) hold_ms = 100;
    int area = 2;
    int pressure = 32000;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "long-press: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contact;

    init_contact(&contact, 0, x, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "long-press: InjectTouchInput (down) failed (error %lu)\n", GetLastError());
        return 1;
    }

    precise_sleep(hold_ms);

    init_contact(&contact, 0, x, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE,
        area, pressure);
    if (!InjectTouchInput(1, &contact)) {
        fprintf(stderr, "long-press: InjectTouchInput (up) failed (error %lu)\n", GetLastError());
        return 1;
    }

    return 0;
}

static int cmd_double_tap(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli double-tap <x> <y>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);
    int area = 2;
    int pressure = 32000;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "double-tap: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contact;

    // First tap
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    InjectTouchInput(1, &contact);
    precise_sleep(40);
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    InjectTouchInput(1, &contact);

    precise_sleep(80);

    // Second tap
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    InjectTouchInput(1, &contact);
    precise_sleep(40);
    init_contact(&contact, 0, x, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    InjectTouchInput(1, &contact);

    return 0;
}

static int cmd_swipe(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: touch-cli swipe <x1> <y1> <x2> <y2> [duration_ms]\n");
        return 1;
    }
    INT32 x1 = atoi(argv[1]);
    INT32 y1 = atoi(argv[2]);
    INT32 x2 = atoi(argv[3]);
    INT32 y2 = atoi(argv[4]);
    DWORD duration = (argc >= 5) ? atoi(argv[5]) : 200;
    if (duration < 50) duration = 50;
    int area = 2;
    int pressure = 32000;

    double dx = (double)(x2 - x1);
    double dy = (double)(y2 - y1);
    double dist = sqrt(dx * dx + dy * dy);
    int steps = (int)(dist / 3.0);
    if (steps < 5) steps = 5;
    if (steps > 100) steps = 100;

    DWORD step_delay = duration / steps;
    if (step_delay < 5) step_delay = 5;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "swipe: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contact;

    // Down
    init_contact(&contact, 0, x1, y1,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    BOOL down_ok = InjectTouchInput(1, &contact);
    fprintf(stderr, "swipe: down(x=%d,y=%d) -> %d (err %lu)\n", x1, y1, down_ok, GetLastError());
    if (!down_ok) {
        return 1;
    }

    precise_sleep(30);

    // Move
    for (int i = 1; i <= steps; i++) {
        double t = (double)i / (double)steps;
        INT32 cx = (INT32)(x1 + dx * t);
        INT32 cy = (INT32)(y1 + dy * t);
        init_contact(&contact, 0, cx, cy,
            POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
            area, pressure);
        if (!InjectTouchInput(1, &contact)) {
            fprintf(stderr, "swipe: move step %d (x=%d,y=%d) failed (err %lu)\n", i, cx, cy, GetLastError());
            break;
        }
        precise_sleep(step_delay);
    }

    precise_sleep(20);

    // Up
    init_contact(&contact, 0, x2, y2,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    BOOL up_ok = InjectTouchInput(1, &contact);
    fprintf(stderr, "swipe: up(x=%d,y=%d) -> %d (err %lu)\n", x2, y2, up_ok, GetLastError());

    return 0;
}

// ============================================================
// Mouse click implementations (use SendInput, NOT touch injection)
// These work on title bar buttons where InjectTouchInput fails.
// ============================================================

// Convert screen pixel (x,y) to 0..65535 absolute coordinates for SendInput
static void screen_to_absolute(INT32 x, INT32 y, LONG *ax, LONG *ay)
{
    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    if (screen_w <= 0) screen_w = 1920;
    if (screen_h <= 0) screen_h = 1080;
    *ax = (LONG)(((double)x / (double)screen_w) * 65535.0);
    *ay = (LONG)(((double)y / (double)screen_h) * 65535.0);
}

static void send_mouse_move(INT32 x, INT32 y)
{
    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    LONG ax, ay;
    screen_to_absolute(x, y, &ax, &ay);
    input.mi.dx = ax;
    input.mi.dy = ay;
    input.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE;
    SendInput(1, &input, sizeof(input));
}

static void send_mouse_down(void)
{
    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    SendInput(1, &input, sizeof(input));
}

static void send_mouse_up(void)
{
    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(input));
}

static void send_mouse_right_down(void)
{
    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    SendInput(1, &input, sizeof(input));
}

static void send_mouse_right_up(void)
{
    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    SendInput(1, &input, sizeof(input));
}

static int cmd_click(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli click <x> <y>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);

    // Save current cursor position to restore after
    POINT prev;
    GetCursorPos(&prev);

    // Move to target
    send_mouse_move(x, y);
    precise_sleep(10);

    // Click
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();

    precise_sleep(20);

    // Restore cursor
    send_mouse_move(prev.x, prev.y);

    return 0;
}

// minimize — directly PostMessage WM_SYSCOMMAND/SC_MINIMIZE to HWND
// Does NOT need foreground, coordinates, or touch/mouse injection.
static int cmd_minimize(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "Usage: touch-cli minimize <window-title>\n");
        return 1;
    }
    const char *title = argv[1];
    HWND hwnd = FindWindowA(NULL, title);
    if (!hwnd) {
        struct enum_ctx ctx = {title, NULL};
        EnumWindows(enum_proc, (LPARAM)&ctx);
        hwnd = ctx.found;
    }
    if (!hwnd) {
        fprintf(stderr, "minimize: window '%s' not found\n", title);
        return 1;
    }
    // SC_MINIMIZE (0xF020) via WM_SYSCOMMAND — standard way to minimize any window
    if (!PostMessageA(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0)) {
        fprintf(stderr, "minimize: PostMessage WM_SYSCOMMAND failed (err %lu)\n", GetLastError());
        return 1;
    }
    return 0;
}

// ============================================================
// Relative-coordinate commands — percentages of window size
// These auto-locate the window and convert (x%, y%) to screen coords.
// Usage: touch-cli rel-tap <window-title> 0.5 0.3
//        0.5 = 50% across, 0.3 = 30% down from top-left
// ============================================================

struct window_info {
    HWND hwnd;
    RECT rect;  // screen coords
    int width, height;
};

struct wenum_ctx { const WCHAR *substr; HWND found; };
static BOOL CALLBACK wenum_proc(HWND h, LPARAM lp)
{
    struct wenum_ctx *c = (struct wenum_ctx *)lp;
    WCHAR buf[256];
    if (GetWindowTextW(h, buf, 256) > 0 && wcsstr(buf, c->substr)) {
        c->found = h;
        return FALSE;
    }
    return TRUE;
}

// Convert a possibly-mangled argv string to wide char.
// Wine/CreateProcess may not preserve UTF-8; try UTF-8 then fallback to
// treating each byte as an ANSI (GBK) character.
static WCHAR *resolve_arg_to_wide(const char *arg)
{
    if (!arg || !*arg) return NULL;

    // Try UTF-8 first
    int wlen = MultiByteToWideChar(CP_UTF8, 0, arg, -1, NULL, 0);
    if (wlen > 0) {
        WCHAR *wbuf = (WCHAR*)malloc(wlen * sizeof(WCHAR));
        int ret = MultiByteToWideChar(CP_UTF8, 0, arg, -1, wbuf, wlen);
        if (ret > 0) {
            // Quick sanity: if result looks like real CJK chars, use it
            int has_cjk = 0;
            for (int i = 0; i < ret && wbuf[i]; i++) {
                if (wbuf[i] >= 0x4e00 && wbuf[i] <= 0x9fff) has_cjk = 1;
            }
            if (has_cjk) return wbuf;
        }
        free(wbuf);
    }

    // Try CP_ACP (system ANSI — likely GBK on Chinese Windows)
    wlen = MultiByteToWideChar(CP_ACP, 0, arg, -1, NULL, 0);
    if (wlen > 0) {
        WCHAR *wbuf = (WCHAR*)malloc(wlen * sizeof(WCHAR));
        int ret = MultiByteToWideChar(CP_ACP, 0, arg, -1, wbuf, wlen);
        if (ret > 0) return wbuf;
        free(wbuf);
    }

    return NULL;
}

static int find_window_info(const char *title, struct window_info *info)
{
    if (!info) return 1;
    memset(info, 0, sizeof(*info));

    // Convert title to wide-char for Unicode window matching
    WCHAR *wtitle = resolve_arg_to_wide(title);
    if (!wtitle) return 1;

    info->hwnd = FindWindowW(NULL, wtitle);
    if (!info->hwnd) {
        struct wenum_ctx ctx = {wtitle, NULL};
        EnumWindows(wenum_proc, (LPARAM)&ctx);
        info->hwnd = ctx.found;
    }
    free(wtitle);

    if (!info->hwnd) {
        fprintf(stderr, "rel: window containing '%s' not found\n", title);
        return 1;
    }

    if (!GetWindowRect(info->hwnd, &info->rect)) {
        fprintf(stderr, "rel: GetWindowRect failed (err %lu)\n", GetLastError());
        return 1;
    }

    info->width  = info->rect.right - info->rect.left;
    info->height = info->rect.bottom - info->rect.top;
    return 0;
}

// Convert fractional (0.0-1.0) window-relative coords to screen-absolute pixels
static void rel_to_screen(const struct window_info *info, double fx, double fy,
                          INT32 *sx, INT32 *sy)
{
    *sx = (INT32)(info->rect.left + fx * info->width);
    *sy = (INT32)(info->rect.top  + fy * info->height);
}

static int cmd_rel_tap(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: touch-cli rel-tap <window-title> <fx> <fy>\n");
        return 1;
    }
    const char *title = argv[0];
    double fx = atof(argv[1]);
    double fy = atof(argv[2]);

    struct window_info info;
    if (find_window_info(title, &info) != 0) return 1;

    INT32 sx, sy;
    rel_to_screen(&info, fx, fy, &sx, &sy);

    // Restore window (if minimized) without stealing foreground
    ShowWindow(info.hwnd, SW_SHOWNOACTIVATE);

    return cmd_tap_xy(sx, sy);
}

static int cmd_rel_click(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: touch-cli rel-click <window-title> <fx> <fy>\n");
        return 1;
    }
    const char *title = argv[0];
    double fx = atof(argv[1]);
    double fy = atof(argv[2]);

    struct window_info info;
    if (find_window_info(title, &info) != 0) return 1;

    INT32 sx, sy;
    rel_to_screen(&info, fx, fy, &sx, &sy);
    ShowWindow(info.hwnd, SW_SHOWNOACTIVATE);

    // Use SendInput mouse click
    POINT prev;
    GetCursorPos(&prev);
    send_mouse_move(sx, sy);
    precise_sleep(10);
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();
    precise_sleep(20);
    send_mouse_move(prev.x, prev.y);
    return 0;
}

static int cmd_rel_dblclick(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: touch-cli rel-dblclick <window-title> <fx> <fy>\n");
        return 1;
    }
    const char *title = argv[0];
    double fx = atof(argv[1]);
    double fy = atof(argv[2]);

    struct window_info info;
    if (find_window_info(title, &info) != 0) return 1;

    INT32 sx, sy;
    rel_to_screen(&info, fx, fy, &sx, &sy);
    ShowWindow(info.hwnd, SW_SHOWNOACTIVATE);

    POINT prev;
    GetCursorPos(&prev);
    send_mouse_move(sx, sy);
    precise_sleep(10);
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();
    precise_sleep(50);
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();
    precise_sleep(20);
    send_mouse_move(prev.x, prev.y);
    return 0;
}

static int cmd_rel_swipe(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "Usage: touch-cli rel-swipe <window-title> <x1> <y1> <x2> <y2> [ms]\n");
        return 1;
    }
    const char *title = argv[0];
    double fx1 = atof(argv[1]), fy1 = atof(argv[2]);
    double fx2 = atof(argv[3]), fy2 = atof(argv[4]);
    int duration_ms = (argc >= 6) ? atoi(argv[5]) : 200;

    struct window_info info;
    if (find_window_info(title, &info) != 0) return 1;

    INT32 sx1, sy1, sx2, sy2;
    rel_to_screen(&info, fx1, fy1, &sx1, &sy1);
    rel_to_screen(&info, fx2, fy2, &sx2, &sy2);
    ShowWindow(info.hwnd, SW_SHOWNOACTIVATE);

    return cmd_swipe_xy(sx1, sy1, sx2, sy2, duration_ms);
}

// ============================================================
// UIAutomation-based title bar button commands
// These use IUIAutomation to find and Invoke title bar buttons
// (minimize/maximize/close), which works on Electron/Chromium apps
// where SendInput/PostMessage are intercepted.
//
// Uses delay-load of UIAutomationCore.dll (no import lib needed).
// ============================================================

#include <uiautomation.h>

// GUIDs and interface vtbls — MinGW headers may miss these; define explicitly
#ifndef __IUIAutomation_FWD_DEFINED__
// These are from uiautomation.h; MinGW may lack the typelib
#endif

static HMODULE g_hUIA = NULL;
static IUIAutomation *g_pAutomation = NULL;

// Function pointer typedefs for delay-loaded UIAutomationCore
typedef HRESULT (STDAPICALLTYPE *PFN_UiaGetReservedNotSupportedValue)(IUnknown **);
typedef HRESULT (STDAPICALLTYPE *PFN_UiaHostProviderFromHwnd)(HWND, IRawElementProviderSimple **);

static int uia_init(void)
{
    if (g_pAutomation) return 0;

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        fprintf(stderr, "uia: CoInitializeEx failed (hr=0x%lx)\n", hr);
        return 1;
    }

    // Load UIAutomationCore.dll
    if (!g_hUIA) {
        g_hUIA = LoadLibraryA("UIAutomationCore.dll");
        if (!g_hUIA) {
            fprintf(stderr, "uia: LoadLibrary UIAutomationCore.dll failed (err %lu)\n", GetLastError());
            return 1;
        }
    }

    // Get CUIAutomation class factory via registered CLSID
    CLSID clsid;
    hr = CLSIDFromString(L"{ff48dba4-60ef-4201-aa87-54103eef594e}", &clsid);
    if (FAILED(hr)) {
        fprintf(stderr, "uia: CLSIDFromString CUIAutomation failed (hr=0x%lx)\n", hr);
        return 1;
    }

    IID iid;
    hr = IIDFromString(L"{30cbe57d-d9d0-452a-ab13-7ac5ac4825ee}", &iid);
    if (FAILED(hr)) {
        fprintf(stderr, "uia: IIDFromString IUIAutomation failed (hr=0x%lx)\n", hr);
        return 1;
    }

    hr = CoCreateInstance(&clsid, NULL, CLSCTX_INPROC_SERVER,
                          &iid, (void**)&g_pAutomation);
    if (FAILED(hr) || !g_pAutomation) {
        fprintf(stderr, "uia: CoCreateInstance CUIAutomation failed (hr=0x%lx)\n", hr);
        return 1;
    }
    return 0;
}

// Invoke a named button (like "最小化"/"最大化"/"关闭") in a window's UIA tree
// Returns 0 on success, 1 if button not found, 2 on invoke failure
// EnumWindows callback context for wide-char search
static int uia_invoke_title_button(const char *window_title, const char *button_name)
{
    if (uia_init() != 0) return 1;

    // Convert window title to wide string (handle Wine arg encoding)
    WCHAR *wtitle = resolve_arg_to_wide(window_title);
    if (!wtitle) {
        fprintf(stderr, "uia: failed to convert window title to wide char\n");
        return 1;
    }

    // Find window by wide-char title
    HWND hwnd = FindWindowW(NULL, wtitle);
    if (!hwnd) {
        struct wenum_ctx ctx = {wtitle, NULL};
        EnumWindows(wenum_proc, (LPARAM)&ctx);
        hwnd = ctx.found;
    }
    free(wtitle);

    if (!hwnd) {
        fprintf(stderr, "uia: window containing '%s' not found\n", window_title);
        return 1;
    }

    // Get UIA element from HWND
    IUIAutomationElement *pRoot = NULL;
    HRESULT hr = g_pAutomation->lpVtbl->ElementFromHandle(g_pAutomation, hwnd, &pRoot);
    if (FAILED(hr) || !pRoot) {
        fprintf(stderr, "uia: ElementFromHandle failed (hr=0x%lx)\n", hr);
        return 1;
    }

    // Find the button by name
    // Build a property condition: ControlType == Button AND Name == button_name
    VARIANT varName;
    varName.vt = VT_BSTR;
    // Convert UTF-8 button_name to BSTR
    int wlen = MultiByteToWideChar(CP_UTF8, 0, button_name, -1, NULL, 0);
    WCHAR *wbuf = (WCHAR*)malloc(wlen * sizeof(WCHAR));
    if (!wbuf) { pRoot->lpVtbl->Release(pRoot); return 1; }
    MultiByteToWideChar(CP_UTF8, 0, button_name, -1, wbuf, wlen);
    varName.bstrVal = SysAllocString(wbuf);
    free(wbuf);

    IUIAutomationCondition *pCondName = NULL;
    g_pAutomation->lpVtbl->CreatePropertyCondition(g_pAutomation,
        UIA_NamePropertyId, varName, &pCondName);
    SysFreeString(varName.bstrVal);

    VARIANT varCtrlType;
    varCtrlType.vt = VT_I4;
    varCtrlType.lVal = UIA_ButtonControlTypeId;
    IUIAutomationCondition *pCondButton = NULL;
    g_pAutomation->lpVtbl->CreatePropertyCondition(g_pAutomation,
        UIA_ControlTypePropertyId, varCtrlType, &pCondButton);

    IUIAutomationCondition *pCondAnd = NULL;
    g_pAutomation->lpVtbl->CreateAndCondition(g_pAutomation,
        pCondName, pCondButton, &pCondAnd);

    // Search the whole subtree
    IUIAutomationElement *pButton = NULL;
    hr = pRoot->lpVtbl->FindFirst(pRoot, TreeScope_SubTree, pCondAnd, &pButton);

    pCondAnd->lpVtbl->Release(pCondAnd);
    pCondButton->lpVtbl->Release(pCondButton);
    pCondName->lpVtbl->Release(pCondName);
    pRoot->lpVtbl->Release(pRoot);

    if (FAILED(hr) || !pButton) {
        fprintf(stderr, "uia: Button '%s' not found in window '%s'\n", button_name, window_title);
        return 1;
    }

    // Invoke the button
    IUIAutomationInvokePattern *pInvoke = NULL;
    hr = pButton->lpVtbl->GetCurrentPattern(pButton, UIA_InvokePatternId, (IUnknown**)&pInvoke);
    if (FAILED(hr) || !pInvoke) {
        fprintf(stderr, "uia: Button '%s' has no InvokePattern (hr=0x%lx)\n", button_name, hr);
        pButton->lpVtbl->Release(pButton);
        return 2;
    }

    hr = pInvoke->lpVtbl->Invoke(pInvoke);
    pInvoke->lpVtbl->Release(pInvoke);
    pButton->lpVtbl->Release(pButton);

    if (FAILED(hr)) {
        fprintf(stderr, "uia: Invoke '%s' failed (hr=0x%lx)\n", button_name, hr);
        return 2;
    }

    return 0;
}

static int cmd_uia_minimize(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "Usage: touch-cli uia-minimize <window-title>\n");
        return 1;
    }
    return uia_invoke_title_button(argv[0], "最小化");
}

static int cmd_uia_maximize(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "Usage: touch-cli uia-maximize <window-title>\n");
        return 1;
    }
    int ret = uia_invoke_title_button(argv[0], "最大化");
    if (ret != 0) {
        ret = uia_invoke_title_button(argv[0], "还原");
    }
    return ret;
}

static int cmd_uia_restore(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "Usage: touch-cli uia-restore <window-title>\n");
        return 1;
    }
    return uia_invoke_title_button(argv[0], "还原");
}

static int cmd_uia_close(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "Usage: touch-cli uia-close <window-title>\n");
        return 1;
    }
    return uia_invoke_title_button(argv[0], "关闭");
}

static int cmd_dblclick(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli dblclick <x> <y>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);

    POINT prev;
    GetCursorPos(&prev);

    send_mouse_move(x, y);
    precise_sleep(10);

    // First click
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();
    precise_sleep(50);

    // Second click
    send_mouse_down();
    precise_sleep(30);
    send_mouse_up();

    precise_sleep(20);
    send_mouse_move(prev.x, prev.y);

    return 0;
}

static int cmd_rclick(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli rclick <x> <y>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);

    POINT prev;
    GetCursorPos(&prev);

    send_mouse_move(x, y);
    precise_sleep(10);

    send_mouse_right_down();
    precise_sleep(30);
    send_mouse_right_up();

    precise_sleep(20);
    send_mouse_move(prev.x, prev.y);

    return 0;
}

static int cmd_two_finger_tap(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: touch-cli two-finger-tap <x> <y>\n");
        return 1;
    }
    INT32 x = atoi(argv[1]);
    INT32 y = atoi(argv[2]);
    int area = 2;
    int pressure = 32000;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "two-finger-tap: InitializeTouchInjection failed (error %lu)\n", GetLastError());
        return 1;
    }

    POINTER_TOUCH_INFO contacts[2];

    init_contact(&contacts[0], 0, x, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    init_contact(&contacts[1], 1, x + 40, y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);

    if (!InjectTouchInput(2, contacts)) {
        fprintf(stderr, "two-finger-tap: InjectTouchInput (down) failed (error %lu)\n", GetLastError());
        return 1;
    }

    precise_sleep(80);

    init_contact(&contacts[0], 0, x, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    init_contact(&contacts[1], 1, x + 40, y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    InjectTouchInput(2, contacts);

    return 0;
}

static int cmd_pinch_or_expand(int argc, char **argv, int is_expand) {
    if (argc < 6) {
        fprintf(stderr, "Usage: touch-cli %s <cx> <cy> <dx1> <dy1> <dx2> <dy2> [duration_ms]\n",
                is_expand ? "expand" : "pinch");
        return 1;
    }

    INT32 cx  = atoi(argv[1]);
    INT32 cy  = atoi(argv[2]);
    INT32 dx1 = atoi(argv[3]);
    INT32 dy1 = atoi(argv[4]);
    INT32 dx2 = atoi(argv[5]);
    INT32 dy2 = atoi(argv[6]);
    DWORD duration = (argc >= 7) ? atoi(argv[7]) : 300;
    if (duration < 100) duration = 100;
    int area = 2;
    int pressure = 32000;

    int start_mul = 1;
    int end_mul   = is_expand ? 3 : 0;  // expand: spread; pinch: converge to center

    INT32 s1x = cx + dx1 * start_mul, s1y = cy + dy1 * start_mul;
    INT32 s2x = cx + dx2 * start_mul, s2y = cy + dy2 * start_mul;
    INT32 e1x = cx + dx1 * end_mul,   e1y = cy + dy1 * end_mul;
    INT32 e2x = cx + dx2 * end_mul,   e2y = cy + dy2 * end_mul;

    MSG msg;
    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);

    if (!InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT)) {
        fprintf(stderr, "%s: InitializeTouchInjection failed (error %lu)\n",
                is_expand ? "expand" : "pinch", GetLastError());
        return 1;
    }

    int steps = 20;
    DWORD step_delay = duration / steps;

    POINTER_TOUCH_INFO contacts[2];

    init_contact(&contacts[0], 0, s1x, s1y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    init_contact(&contacts[1], 1, s2x, s2y,
        POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT, area, pressure);
    if (!InjectTouchInput(2, contacts)) {
        fprintf(stderr, "%s: InjectTouchInput (down) failed (error %lu)\n",
                is_expand ? "expand" : "pinch", GetLastError());
        return 1;
    }

    precise_sleep(30);

    for (int i = 1; i <= steps; i++) {
        double t = (double)i / (double)steps;
        init_contact(&contacts[0], 0,
            (INT32)(s1x + (e1x - s1x) * t),
            (INT32)(s1y + (e1y - s1y) * t),
            POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
            area, pressure);
        init_contact(&contacts[1], 1,
            (INT32)(s2x + (e2x - s2x) * t),
            (INT32)(s2y + (e2y - s2y) * t),
            POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT,
            area, pressure);
        if (!InjectTouchInput(2, contacts)) break;
        precise_sleep(step_delay);
    }

    precise_sleep(20);

    init_contact(&contacts[0], 0, e1x, e1y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    init_contact(&contacts[1], 1, e2x, e2y,
        POINTER_FLAG_UP | POINTER_FLAG_INRANGE, area, pressure);
    InjectTouchInput(2, contacts);

    return 0;
}

// ============================================================
// Main
// ============================================================
int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Windows Touch Injection CLI Tool\n");
        printf("Usage:\n");
        printf("  %s --focus <window-title> <cmd> <args...>\n", argv[0]);
        printf("  %s tap <x> <y>\n", argv[0]);
        printf("  %s long-press <x> <y> <hold_ms>\n", argv[0]);
        printf("  %s double-tap <x> <y>\n", argv[0]);
        printf("  %s swipe <x1> <y1> <x2> <y2> [duration_ms]\n", argv[0]);
        printf("  %s two-finger-tap <x> <y>\n", argv[0]);
        printf("  %s pinch <cx> <cy> <dx1> <dy1> <dx2> <dy2> [duration_ms]\n", argv[0]);
        printf("  %s expand <cx> <cy> <dx1> <dy1> <dx2> <dy2> [duration_ms]\n", argv[0]);
        printf("  %s click <x> <y>                    # Mouse click (works on title bar)\n", argv[0]);
        printf("  %s dblclick <x> <y>                 # Mouse double-click\n", argv[0]);
        printf("  %s rclick <x> <y>                   # Mouse right-click\n", argv[0]);
        printf("  %s minimize <window-title>           # Minimize window via WM_SYSCOMMAND\n", argv[0]);
        printf("  %s uia-minimize <window-title>        # Minimize via UIAutomation (Electron-safe)\n", argv[0]);
        printf("  %s uia-maximize <window-title>        # Maximize via UIAutomation\n", argv[0]);
        printf("  %s uia-restore <window-title>         # Restore via UIAutomation\n", argv[0]);
        printf("  %s uia-close <window-title>           # Close via UIAutomation\n", argv[0]);
        printf("  %s rel-tap <window-title> <fx> <fy>   # Touch tap at window-relative %% coords\n", argv[0]);
        printf("  %s rel-click <window-title> <fx> <fy> # Mouse click at window-relative %% coords\n", argv[0]);
        printf("  %s rel-dblclick <window-title> <fx> <fy> # Double-click at relative coords\n", argv[0]);
        printf("  %s rel-swipe <window-title> <x1> <y1> <x2> <y2> [ms]\n", argv[0]);
        return 0;
    }

    // Handle --focus <window-title> before the actual command
    int focus_offset = 0;
    if (argc >= 4 && strcmp(argv[1], "--focus") == 0) {
        bring_window_to_front(argv[2]);
        focus_offset = 2; // skip --focus and title
    }

    const char *cmd = argv[1 + focus_offset];
    if (argc < 2 + focus_offset) {
        fprintf(stderr, "No command specified\n");
        return 1;
    }

    // Debug: print current session ID
    print_current_session();

    int cmd_argc = argc - 2 - focus_offset;
    char **cmd_argv = argv + 2 + focus_offset;

    if (strcmp(cmd, "tap") == 0) {
        return cmd_tap(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "click") == 0) {
        return cmd_click(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "dblclick") == 0) {
        return cmd_dblclick(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "rclick") == 0) {
        return cmd_rclick(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "minimize") == 0) {
        return cmd_minimize(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "uia-minimize") == 0) {
        return cmd_uia_minimize(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "uia-maximize") == 0) {
        return cmd_uia_maximize(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "uia-restore") == 0) {
        return cmd_uia_restore(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "uia-close") == 0) {
        return cmd_uia_close(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "rel-tap") == 0) {
        return cmd_rel_tap(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "rel-click") == 0) {
        return cmd_rel_click(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "rel-dblclick") == 0) {
        return cmd_rel_dblclick(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "rel-swipe") == 0) {
        return cmd_rel_swipe(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "long-press") == 0) {
        return cmd_long_press(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "double-tap") == 0) {
        return cmd_double_tap(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "swipe") == 0) {
        return cmd_swipe(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "two-finger-tap") == 0) {
        return cmd_two_finger_tap(cmd_argc, cmd_argv);
    } else if (strcmp(cmd, "pinch") == 0) {
        return cmd_pinch_or_expand(cmd_argc, cmd_argv, 0);
    } else if (strcmp(cmd, "expand") == 0) {
        return cmd_pinch_or_expand(cmd_argc, cmd_argv, 1);
    } else if (strcmp(cmd, "--locate") == 0 && cmd_argc >= 1) {
        // locate a window by title and print its position/size
        HWND hwnd = FindWindowA(NULL, cmd_argv[0]);
        if (!hwnd) {
            struct enum_ctx ctx = {cmd_argv[0], NULL};
            EnumWindows(enum_proc, (LPARAM)&ctx);
            hwnd = ctx.found;
        }
        if (!hwnd) {
            fprintf(stderr, "Window '%s' not found\n", cmd_argv[0]);
            return 1;
        }
        RECT r;
        char title_buf[256];
        GetWindowTextA(hwnd, title_buf, sizeof(title_buf));
        GetWindowRect(hwnd, &r);
        printf("Window: '%s'\n", title_buf);
        printf("  HWND: %p\n", (void*)hwnd);
        printf("  Rect: left=%ld top=%ld right=%ld bottom=%ld\n", r.left, r.top, r.right, r.bottom);
        printf("  Size: %ld x %ld\n", r.right - r.left, r.bottom - r.top);
        printf("  Screen: (%ld,%ld) - (%ld,%ld)\n", r.left, r.top, r.right, r.bottom);
        return 0;
    } else {
        fprintf(stderr, "Unknown command: %s\n", cmd);
        return 1;
    }
}
