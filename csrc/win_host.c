#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <commctrl.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define BS_MODE_FULLSCREEN 0
#define BS_MODE_PREVIEW    1
#define BS_MODE_WINDOWED   2

// Minimum simulated height for the preview pane.
#define BS_PREVIEW_RENDER_H 480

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
    // On-screen client size. Differs from width/height only in the preview pane,
    // which renders larger and scales down so drips keep their proportions.
    int view_w;
    int view_h;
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

// The preview is a child of another process's window. Match that window's DPI
// awareness so GetClientRect and our child window agree on the pane size.
static void bs_adopt_parent_dpi(HWND parent) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == NULL) return;
    typedef HANDLE (WINAPI *GetWndCtxFn)(HWND);
    typedef HANDLE (WINAPI *SetThreadCtxFn)(HANDLE);
    GetWndCtxFn get_ctx = (GetWndCtxFn)GetProcAddress(user32, "GetWindowDpiAwarenessContext");
    SetThreadCtxFn set_ctx = (SetThreadCtxFn)GetProcAddress(user32, "SetThreadDpiAwarenessContext");
    if (get_ctx == NULL || set_ctx == NULL) return;
    HANDLE ctx = get_ctx(parent);
    if (ctx != NULL) set_ctx(ctx);
}

static void bs_blit(HDC hdc) {
    int w = (int)g_host.width;
    int h = (int)g_host.height;
    if (g_host.view_w == w && g_host.view_h == h) {
        BitBlt(hdc, 0, 0, w, h, g_host.mem_dc, 0, 0, SRCCOPY);
        return;
    }
    SetStretchBltMode(hdc, HALFTONE);
    SetBrushOrgEx(hdc, 0, 0, NULL);
    StretchBlt(hdc, 0, 0, g_host.view_w, g_host.view_h, g_host.mem_dc, 0, 0, w, h, SRCCOPY);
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
                bs_blit(hdc);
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

// Draws the primary monitor's wallpaper, scaled, into mem_dc.
static int bs_draw_wallpaper(HDC screen_dc, int w, int h) {
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int ok = 0;
    HDC dc = CreateCompatibleDC(screen_dc);
    HBITMAP bmp = CreateCompatibleBitmap(screen_dc, sw, sh);
    if (dc != NULL && bmp != NULL) {
        HGDIOBJ old = SelectObject(dc, bmp);
        if (PaintDesktop(dc)) {
            SetStretchBltMode(g_host.mem_dc, HALFTONE);
            SetBrushOrgEx(g_host.mem_dc, 0, 0, NULL);
            ok = StretchBlt(g_host.mem_dc, 0, 0, w, h, dc, 0, 0, sw, sh, SRCCOPY);
        }
        SelectObject(dc, old);
    }
    if (bmp != NULL) DeleteObject(bmp);
    if (dc != NULL) DeleteDC(dc);
    return ok;
}

// Fills bg_pixels, or leaves it NULL (dark backdrop) if nothing could be captured.
static void bs_capture_background(int src_x, int src_y, uint32_t w, uint32_t h) {
    HDC screen_dc = GetDC(NULL);
    if (screen_dc == NULL) return;

    // Draw directly into our top-down DIB, then snapshot into bg_pixels.
    int ok;
    if (g_host.mode == BS_MODE_PREVIEW) {
        // A screen grab here would show the settings window that hosts the pane.
        ok = bs_draw_wallpaper(screen_dc, (int)w, (int)h);
    } else {
        ok = BitBlt(g_host.mem_dc, 0, 0, (int)w, (int)h, screen_dc, src_x, src_y, SRCCOPY | CAPTUREBLT);
    }
    ReleaseDC(NULL, screen_dc);
    if (!ok) return;
    GdiFlush();

    size_t count = (size_t)w * (size_t)h;
    g_host.bg_pixels = (uint32_t *)HeapAlloc(GetProcessHeap(), 0, count * sizeof(uint32_t));
    if (g_host.bg_pixels == NULL) return;
    memcpy(g_host.bg_pixels, g_host.dib_pixels, count * sizeof(uint32_t));
}

int32_t bs_host_init(int32_t mode, uint64_t parent_hwnd, int32_t capture_desktop) {
    ZeroMemory(&g_host, sizeof(g_host));
    HWND preview_parent = (HWND)(uintptr_t)parent_hwnd;
    // A preview without a live pane has nowhere to draw; never fall back to a real window.
    if (mode == BS_MODE_PREVIEW && !IsWindow(preview_parent)) return 0;
    bs_enable_dpi_awareness();
    if (mode == BS_MODE_PREVIEW) bs_adopt_parent_dpi(preview_parent);
    timeBeginPeriod(1);

    QueryPerformanceFrequency(&g_host.qpc_freq);
    QueryPerformanceCounter(&g_host.qpc_start);
    g_host.start_tick = GetTickCount64();
    g_host.mode = mode;
    g_host.parent = preview_parent;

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
    } else if (mode == BS_MODE_PREVIEW) {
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

    g_host.view_w = (int)w;
    g_host.view_h = (int)h;
    if (g_host.mode == BS_MODE_PREVIEW && h < BS_PREVIEW_RENDER_H) {
        uint32_t scale = (BS_PREVIEW_RENDER_H + h - 1) / h;
        w *= scale;
        h *= scale;
    }
    g_host.width = w;
    g_host.height = h;

    if (!bs_create_dib(w, h)) {
        return 0;
    }

    // Capture the live screen BEFORE creating our window so we capture what is underneath.
    if (capture_desktop != 0) {
        bs_capture_background(x, y, w, h);
    }

    int win_w = g_host.view_w;
    int win_h = g_host.view_h;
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
    bs_blit(hdc);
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

// ---- Settings ----
// Value order matches Settings.to_values in settings.blood.
#define BS_SLIDER_COUNT 4
#define BS_SETTING_DARK 4
#define BS_SETTING_COUNT 5

static const wchar_t *BS_REG_KEY = L"Software\\BloodDrip";
static const wchar_t *BS_REG_NAMES[BS_SETTING_COUNT] = {
    L"Amount", L"Speed", L"Thickness", L"Pool", L"DarkBackdrop"
};

// Overwrites only the values that are saved; the caller supplies defaults.
void bs_host_load_settings(int32_t *values, size_t len) {
    for (size_t i = 0; i < BS_SETTING_COUNT && i < len; i++) {
        DWORD v = 0;
        DWORD size = sizeof(v);
        if (RegGetValueW(HKEY_CURRENT_USER, BS_REG_KEY, BS_REG_NAMES[i], RRF_RT_REG_DWORD, NULL, &v, &size) == ERROR_SUCCESS) {
            values[i] = (int32_t)v;
        }
    }
}

int32_t bs_host_save_settings(const int32_t *values, size_t len) {
    LSTATUS err = ERROR_SUCCESS;
    for (size_t i = 0; i < BS_SETTING_COUNT && i < len && err == ERROR_SUCCESS; i++) {
        DWORD v = (DWORD)values[i];
        err = RegSetKeyValueW(HKEY_CURRENT_USER, BS_REG_KEY, BS_REG_NAMES[i], REG_DWORD, &v, sizeof(v));
    }
    if (err != ERROR_SUCCESS) {
        MessageBoxW(NULL, L"Your settings could not be saved.", L"Blood Drip Settings", MB_OK | MB_ICONERROR);
        return 0;
    }
    return 1;
}

#define BS_ID_SLIDER 100
#define BS_ID_VALUE  200
#define BS_ID_DARK   300

typedef struct {
    const int32_t *mins;
    const int32_t *maxs;
    int32_t *values;
} BsConfig;

static void bs_show_slider_value(HWND dlg, int i) {
    wchar_t text[16];
    int pos = (int)SendDlgItemMessageW(dlg, BS_ID_SLIDER + i, TBM_GETPOS, 0, 0);
    wsprintfW(text, L"%d%%", pos);
    SetDlgItemTextW(dlg, BS_ID_VALUE + i, text);
}

static INT_PTR CALLBACK bs_config_proc(HWND dlg, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_INITDIALOG: {
            const BsConfig *cfg = (const BsConfig *)lparam;
            SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)lparam);
            for (int i = 0; i < BS_SLIDER_COUNT; i++) {
                HWND slider = GetDlgItem(dlg, BS_ID_SLIDER + i);
                SendMessageW(slider, TBM_SETRANGE, FALSE, MAKELPARAM(cfg->mins[i], cfg->maxs[i]));
                SendMessageW(slider, TBM_SETTICFREQ, (cfg->maxs[i] - cfg->mins[i]) / 3, 0);
                SendMessageW(slider, TBM_SETLINESIZE, 0, 5);
                SendMessageW(slider, TBM_SETPAGESIZE, 0, 25);
                SendMessageW(slider, TBM_SETPOS, TRUE, cfg->values[i]);
                bs_show_slider_value(dlg, i);
            }
            CheckDlgButton(dlg, BS_ID_DARK, cfg->values[BS_SETTING_DARK] ? BST_CHECKED : BST_UNCHECKED);
            return TRUE;
        }

        case WM_HSCROLL: {
            int i = GetDlgCtrlID((HWND)lparam) - BS_ID_SLIDER;
            if (i >= 0 && i < BS_SLIDER_COUNT) bs_show_slider_value(dlg, i);
            return TRUE;
        }

        case WM_COMMAND:
            if (LOWORD(wparam) == IDOK) {
                BsConfig *cfg = (BsConfig *)GetWindowLongPtrW(dlg, DWLP_USER);
                for (int i = 0; i < BS_SLIDER_COUNT; i++) {
                    cfg->values[i] = (int32_t)SendDlgItemMessageW(dlg, BS_ID_SLIDER + i, TBM_GETPOS, 0, 0);
                }
                cfg->values[BS_SETTING_DARK] = IsDlgButtonChecked(dlg, BS_ID_DARK) == BST_CHECKED;
                EndDialog(dlg, 1);
                return TRUE;
            }
            if (LOWORD(wparam) == IDCANCEL) {
                EndDialog(dlg, 0);
                return TRUE;
            }
            break;

        default:
            break;
    }
    return FALSE;
}

// The Blood build has no resource step, so the dialog template is assembled in memory.
static WORD *bs_put_text(WORD *p, const wchar_t *text) {
    do {
        *p++ = (WORD)*text;
    } while (*text++ != 0);
    return p;
}

static WORD *bs_put_control(WORD *p, DLGTEMPLATE *dlg, const wchar_t *cls, const wchar_t *text,
                            DWORD style, WORD id, short x, short y, short cx, short cy) {
    p = (WORD *)(((uintptr_t)p + 3) & ~(uintptr_t)3);
    DLGITEMTEMPLATE *item = (DLGITEMTEMPLATE *)p;
    item->style = style | WS_CHILD | WS_VISIBLE;
    item->dwExtendedStyle = 0;
    item->x = x;
    item->y = y;
    item->cx = cx;
    item->cy = cy;
    item->id = id;
    p = bs_put_text((WORD *)(item + 1), cls);
    p = bs_put_text(p, text);
    *p++ = 0; // no creation data
    dlg->cdit++;
    return p;
}

// Returns 1 with `values` updated when the user confirms, 0 when cancelled.
int32_t bs_host_show_config(uint64_t parent_hwnd, const int32_t *mins, size_t mins_len,
                            const int32_t *maxs, size_t maxs_len, int32_t *values, size_t len) {
    if (mins_len < BS_SLIDER_COUNT || maxs_len < BS_SLIDER_COUNT || len < BS_SETTING_COUNT) return 0;
    bs_enable_dpi_awareness();
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    static DWORD storage[512];
    ZeroMemory(storage, sizeof(storage));
    DLGTEMPLATE *dlg = (DLGTEMPLATE *)storage;
    dlg->style = DS_SETFONT | DS_FIXEDSYS | DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dlg->cx = 230;
    dlg->cy = 138;
    WORD *p = (WORD *)(dlg + 1);
    *p++ = 0; // no menu
    *p++ = 0; // default dialog class
    p = bs_put_text(p, L"Blood Drip Settings");
    *p++ = 8;
    p = bs_put_text(p, L"MS Shell Dlg");

    // '&' mnemonics on a label move focus to the control that follows it.
    static const wchar_t *labels[BS_SLIDER_COUNT] = { L"&Amount", L"&Speed", L"&Thickness", L"&Pool" };
    for (int i = 0; i < BS_SLIDER_COUNT; i++) {
        short y = (short)(8 + i * 22);
        p = bs_put_control(p, dlg, L"Static", labels[i], SS_LEFT, (WORD)-1, 8, y + 3, 42, 9);
        p = bs_put_control(p, dlg, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP,
                           (WORD)(BS_ID_SLIDER + i), 50, y, 144, 18);
        p = bs_put_control(p, dlg, L"Static", L"", SS_RIGHT, (WORD)(BS_ID_VALUE + i), 196, y + 3, 26, 9);
    }
    p = bs_put_control(p, dlg, L"Button", L"&Dark background instead of the desktop",
                       BS_AUTOCHECKBOX | WS_TABSTOP, BS_ID_DARK, 8, 98, 214, 10);
    p = bs_put_control(p, dlg, L"Button", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 118, 117, 50, 14);
    bs_put_control(p, dlg, L"Button", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 172, 117, 50, 14);

    HWND owner = (HWND)(uintptr_t)parent_hwnd;
    if (!IsWindow(owner)) owner = NULL;
    BsConfig cfg = { mins, maxs, values };
    return DialogBoxIndirectParamW(GetModuleHandleW(NULL), dlg, owner, bs_config_proc, (LPARAM)&cfg) == 1;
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
