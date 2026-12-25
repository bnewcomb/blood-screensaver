#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define BS_MODE_FULLSCREEN 0
#define BS_MODE_PREVIEW    1
#define BS_MODE_WINDOWED   2

#define BS_POLL_QUIT       0
#define BS_POLL_CONTINUE   1
#define BS_POLL_RESET      2
#define BS_POLL_TOGGLE_BG  3
#define BS_POLL_SURGE      4

typedef struct {
    HWND hwnd;
    HWND parent;
    HDC mem_dc;
    HBITMAP dib;
    uint32_t *dib_pixels;
    uint32_t *bg_pixels;
    uint32_t width;
    uint32_t height;
    int32_t mode;
    int32_t quit;
    int32_t pending_cmd;
    int32_t cursor_hidden;
    int32_t mouse_initialized;
    POINT init_mouse;
    ULONGLONG start_tick;
    LARGE_INTEGER qpc_freq;
    LARGE_INTEGER qpc_start;
} BsHost;

static BsHost g_host;
static const wchar_t *BS_WND_CLASS = L"BloodLangScreensaverWindowClass";

static void bs_enable_dpi_awareness(void) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != NULL) {
        typedef BOOL (WINAPI *SetDpiCtxFn)(HANDLE);
        SetDpiCtxFn fn = (SetDpiCtxFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (fn != NULL) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
            if (fn((HANDLE)(intptr_t)-4)) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

static LRESULT CALLBACK bs_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            if (g_host.mode == BS_MODE_FULLSCREEN) {
                SetCursor(NULL);
                return TRUE;
            }
            break;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (g_host.mem_dc != NULL && g_host.width > 0 && g_host.height > 0) {
                BitBlt(hdc, 0, 0, (int)g_host.width, (int)g_host.height, g_host.mem_dc, 0, 0, SRCCOPY);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (g_host.mode == BS_MODE_FULLSCREEN) {
                g_host.quit = 1;
                return 0;
            }
            if (g_host.mode == BS_MODE_WINDOWED) {
                if (wparam == VK_ESCAPE || wparam == 'Q') {
                    g_host.quit = 1;
                    return 0;
                }
                if (wparam == 'R') {
                    g_host.pending_cmd = BS_POLL_RESET;
                    return 0;
                }
                if (wparam == 'D') {
                    g_host.pending_cmd = BS_POLL_TOGGLE_BG;
                    return 0;
                }
                if (wparam == VK_SPACE) {
                    g_host.pending_cmd = BS_POLL_SURGE;
                    return 0;
                }
            }
            break;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            if (g_host.mode == BS_MODE_FULLSCREEN) {
                g_host.quit = 1;
                return 0;
            }
            break;

        case WM_MOUSEMOVE:
            if (g_host.mode == BS_MODE_FULLSCREEN) {
                ULONGLONG elapsed = GetTickCount64() - g_host.start_tick;
                POINT pt;
                GetCursorPos(&pt);
                if (!g_host.mouse_initialized) {
                    g_host.init_mouse = pt;
                    g_host.mouse_initialized = 1;
                } else if (elapsed > 450) {
                    int dx = pt.x - g_host.init_mouse.x;
                    int dy = pt.y - g_host.init_mouse.y;
                    if (dx < 0) dx = -dx;
                    if (dy < 0) dy = -dy;
                    if (dx > 14 || dy > 14) {
                        g_host.quit = 1;
                    }
                }
                return 0;
            }
            break;

        case WM_CLOSE:
            g_host.quit = 1;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            g_host.quit = 1;
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static int bs_create_dib(uint32_t w, uint32_t h) {
    HDC screen_dc = GetDC(NULL);
    if (screen_dc == NULL) return 0;

    g_host.mem_dc = CreateCompatibleDC(screen_dc);
    if (g_host.mem_dc == NULL) {
        ReleaseDC(NULL, screen_dc);
        return 0;
    }

    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)w;
    bmi.bmiHeader.biHeight = -(LONG)h; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    g_host.dib = CreateDIBSection(g_host.mem_dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, screen_dc);

    if (g_host.dib == NULL || bits == NULL) {
        return 0;
    }

    SelectObject(g_host.mem_dc, g_host.dib);
    g_host.dib_pixels = (uint32_t *)bits;
    return 1;
}

static void bs_capture_region(int src_x, int src_y, uint32_t w, uint32_t h) {
    size_t count = (size_t)w * (size_t)h;
    g_host.bg_pixels = (uint32_t *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * sizeof(uint32_t));
    if (g_host.bg_pixels == NULL) return;

    HDC screen_dc = GetDC(NULL);
    if (screen_dc == NULL) return;

    // Blit directly into our top-down DIB, then snapshot into bg_pixels.
    BitBlt(g_host.mem_dc, 0, 0, (int)w, (int)h, screen_dc, src_x, src_y, SRCCOPY | CAPTUREBLT);
    ReleaseDC(NULL, screen_dc);

    memcpy(g_host.bg_pixels, g_host.dib_pixels, count * sizeof(uint32_t));
}

int32_t bs_host_init(int32_t mode, uint64_t parent_hwnd, int32_t capture_desktop) {
    ZeroMemory(&g_host, sizeof(g_host));
    bs_enable_dpi_awareness();
    timeBeginPeriod(1);

    QueryPerformanceFrequency(&g_host.qpc_freq);
    QueryPerformanceCounter(&g_host.qpc_start);
    g_host.start_tick = GetTickCount64();
    g_host.mode = mode;
    g_host.parent = (HWND)(uintptr_t)parent_hwnd;

    HINSTANCE hinst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = bs_wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = BS_WND_CLASS;
    RegisterClassExW(&wc);

    int x = 0;
    int y = 0;
    uint32_t w = 1280;
    uint32_t h = 720;
    DWORD style = WS_POPUP | WS_VISIBLE;
    DWORD ex_style = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    HWND parent = NULL;

    if (mode == BS_MODE_FULLSCREEN) {
        x = GetSystemMetrics(SM_XVIRTUALSCREEN);
        y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (vw <= 0) vw = GetSystemMetrics(SM_CXSCREEN);
        if (vh <= 0) vh = GetSystemMetrics(SM_CYSCREEN);
        if (vw <= 0) vw = 1280;
        if (vh <= 0) vh = 720;
        w = (uint32_t)vw;
        h = (uint32_t)vh;
    } else if (mode == BS_MODE_PREVIEW && g_host.parent != NULL && IsWindow(g_host.parent)) {
        RECT rc;
        GetClientRect(g_host.parent, &rc);
        int pw = rc.right - rc.left;
        int ph = rc.bottom - rc.top;
        if (pw < 32) pw = 160;
        if (ph < 32) ph = 120;
        x = 0;
        y = 0;
        w = (uint32_t)pw;
        h = (uint32_t)ph;
        style = WS_CHILD | WS_VISIBLE;
        ex_style = 0;
        parent = g_host.parent;
    } else {
        g_host.mode = BS_MODE_WINDOWED;
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        if (sw > 0 && (uint32_t)sw < w + 80) w = (uint32_t)(sw * 4 / 5);
        if (sh > 0 && (uint32_t)sh < h + 80) h = (uint32_t)(sh * 4 / 5);
        if (w < 320) w = 320;
        if (h < 240) h = 240;
        x = (sw > (int)w) ? (sw - (int)w) / 2 : 40;
        y = (sh > (int)h) ? (sh - (int)h) / 2 : 40;
        style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
        ex_style = 0;
    }

    g_host.width = w;
    g_host.height = h;

    if (!bs_create_dib(w, h)) {
        return 0;
    }

    // Capture the live screen BEFORE creating our window so we capture what is underneath.
    if (capture_desktop != 0 && g_host.mode != BS_MODE_PREVIEW) {
        bs_capture_region(x, y, w, h);
    }

    int win_w = (int)w;
    int win_h = (int)h;
    int win_x = x;
    int win_y = y;

    if (g_host.mode == BS_MODE_WINDOWED) {
        RECT adj = { 0, 0, (LONG)w, (LONG)h };
        AdjustWindowRectEx(&adj, style, FALSE, ex_style);
        win_w = adj.right - adj.left;
        win_h = adj.bottom - adj.top;
    }

    g_host.hwnd = CreateWindowExW(
        ex_style,
        BS_WND_CLASS,
        L"Blood Screensaver (Esc/Q quit | R reset | D dark | Space surge)",
        style,
        win_x,
        win_y,
        win_w,
        win_h,
        parent,
        NULL,
        hinst,
        NULL
    );

    if (g_host.hwnd == NULL) {
        return 0;
    }

    ShowWindow(g_host.hwnd, SW_SHOW);
    UpdateWindow(g_host.hwnd);

    if (g_host.mode == BS_MODE_FULLSCREEN) {
        SetForegroundWindow(g_host.hwnd);
        ShowCursor(FALSE);
        g_host.cursor_hidden = 1;
        GetCursorPos(&g_host.init_mouse);
        g_host.mouse_initialized = 1;
    }

    return 1;
}

uint32_t bs_host_width(void) {
    return g_host.width;
}

uint32_t bs_host_height(void) {
    return g_host.height;
}

uint32_t bs_host_has_capture(void) {
    return g_host.bg_pixels != NULL ? 1u : 0u;
}

uint32_t bs_host_copy_bg(uint32_t *dst, size_t len) {
    if (dst == NULL || g_host.bg_pixels == NULL) return 0u;
    size_t total = (size_t)g_host.width * (size_t)g_host.height;
    size_t n = len < total ? len : total;
    memcpy(dst, g_host.bg_pixels, n * sizeof(uint32_t));
    return (uint32_t)n;
}

int32_t bs_host_present(const uint32_t *src, size_t len) {
    if (g_host.hwnd == NULL || g_host.dib_pixels == NULL || src == NULL) return 0;
    size_t total = (size_t)g_host.width * (size_t)g_host.height;
    size_t n = len < total ? len : total;
    memcpy(g_host.dib_pixels, src, n * sizeof(uint32_t));

    HDC hdc = GetDC(g_host.hwnd);
    if (hdc == NULL) return 0;
    BitBlt(hdc, 0, 0, (int)g_host.width, (int)g_host.height, g_host.mem_dc, 0, 0, SRCCOPY);
    ReleaseDC(g_host.hwnd, hdc);
    return 1;
}

int32_t bs_host_poll(void) {
    if (g_host.mode == BS_MODE_PREVIEW && g_host.parent != NULL && !IsWindow(g_host.parent)) {
        g_host.quit = 1;
    }

    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_host.quit = 1;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_host.quit) {
        return BS_POLL_QUIT;
    }
    if (g_host.pending_cmd != 0) {
        int32_t cmd = g_host.pending_cmd;
        g_host.pending_cmd = 0;
        return cmd;
    }
    return BS_POLL_CONTINUE;
}

uint64_t bs_host_ticks_ms(void) {
    if (g_host.qpc_freq.QuadPart == 0) {
        return (uint64_t)GetTickCount64();
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    LONGLONG delta = now.QuadPart - g_host.qpc_start.QuadPart;
    return (uint64_t)((delta * 1000LL) / g_host.qpc_freq.QuadPart);
}

void bs_host_sleep_ms(uint32_t ms) {
    if (ms > 0) {
        Sleep(ms);
    }
}

int32_t bs_host_show_config(uint64_t parent_hwnd) {
    HWND owner = (HWND)(uintptr_t)parent_hwnd;
    MessageBoxW(
        owner,
        L"Blood Screensaver (written in the Blood programming language)\n\n"
        L"Drips glossy, physics-simulated crimson blood down your monitor.\n\n"
        L"Command-line options:\n"
        L"  /s            Fullscreen screensaver over live desktop\n"
        L"  /s /dark      Fullscreen screensaver over dark obsidian glass\n"
        L"  /p <HWND>     Windows Screen Saver Settings preview\n"
        L"  /w            Windowed interactive mode\n"
        L"                (R: reset, D: dark/screen toggle, Space: surge, Esc/Q: quit)",
        L"Blood Screensaver",
        MB_OK | MB_ICONINFORMATION
    );
    return 0;
}

void bs_host_shutdown(void) {
    if (g_host.cursor_hidden) {
        ShowCursor(TRUE);
        g_host.cursor_hidden = 0;
    }
    if (g_host.hwnd != NULL) {
        DestroyWindow(g_host.hwnd);
        g_host.hwnd = NULL;
    }
    if (g_host.dib != NULL) {
        DeleteObject(g_host.dib);
        g_host.dib = NULL;
    }
    if (g_host.mem_dc != NULL) {
        DeleteDC(g_host.mem_dc);
        g_host.mem_dc = NULL;
    }
    if (g_host.bg_pixels != NULL) {
        HeapFree(GetProcessHeap(), 0, g_host.bg_pixels);
        g_host.bg_pixels = NULL;
    }
    timeEndPeriod(1);
}
