/* PC-only LVGL display and input adapter. All UI state lives in Workbench. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0a00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
/* winuser.h reserves these names for edit-control word breaks. */
#undef WB_LEFT
#undef WB_RIGHT
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "wb.h"
#include "controller.h"

#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP || LV_TICK_CUSTOM
#error The simulator must use the handheld RGB565 and timer configuration
#endif

extern bool pc_prepare(void);
extern int pc_self_test(void);

enum { WIDTH = 1080, HEIGHT = 1240, TIMER = 1, TAP_SLOP = 36 };
static lv_color_t framebuffer[HEIGHT][WIDTH], strip[32 * WIDTH];
static HWND window;
static RECT viewport;
static bool tapping;
static POINT origin;
static DWORD last_tick;
static lv_obj_t *handoff;

/* The DIB is top-down with the same 16-bit channel masks and row order as fb0. */
static const struct {
    BITMAPINFOHEADER header;
    DWORD masks[3];
} bitmap = {
    { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = WIDTH, .biHeight = -HEIGHT,
      .biPlanes = 1, .biBitCount = 16, .biCompression = BI_BITFIELDS },
    { 0xf800, 0x07e0, 0x001f }
};

static RECT fit(int width, int height)
{
    int w = width, h = height;
    if (w * HEIGHT > h * WIDTH) w = h * WIDTH / HEIGHT;
    else h = w * HEIGHT / WIDTH;
    int x = (width - w) / 2, y = (height - h) / 2;
    return (RECT){ x, y, x + w, y + h };
}

static bool panel_point(RECT r, int x, int y, POINT *p)
{
    if (x < r.left || y < r.top || x >= r.right || y >= r.bottom)
        return false;
    p->x = (x - r.left) * WIDTH / (r.right - r.left);
    p->y = (y - r.top) * HEIGHT / (r.bottom - r.top);
    return true;
}

/* Original frontend handoffs leave the embedded process. Simulate this
 * transition locally, without trying to start Linux programs on the PC. */
static void show_handoff(void)
{
    handoff = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(handoff);
    lv_obj_set_size(handoff, 950, 374);
    lv_obj_center(handoff);
    lv_obj_set_style_radius(handoff, 34, 0);
    lv_obj_set_style_border_width(handoff, 5, 0);
    lv_obj_set_style_border_color(handoff, lv_color_hex(0x60f4c2), 0);
    lv_obj_set_style_bg_color(handoff, lv_color_hex(0x080f2b), 0);
    lv_obj_set_style_bg_opa(handoff, LV_OPA_COVER, 0);
    lv_obj_t *label = lv_label_create(handoff);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xf6f8ff), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_static(label, "PC demo\n\nThe handheld would open Instant Play\n"
                             "or the original launcher here.\n\nTap or press Esc to return.");
    lv_obj_center(label);
}

static void return_home(void)
{
    if (handoff) lv_obj_del(handoff);
    handoff = NULL;
    wb_reopen();
}

static void flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *pixels)
{
    static RECT dirty;
    if (area->x1 >= 0 && area->y1 >= 0 && area->x1 <= area->x2 && area->y1 <= area->y2 &&
        area->x2 < WIDTH && area->y2 < HEIGHT) {
        int n = area->x2 - area->x1 + 1;
        for (int y = area->y1; y <= area->y2; y++, pixels += n)
            memcpy(&framebuffer[y][area->x1], pixels, (size_t)n * sizeof(*pixels));
        RECT part = { area->x1, area->y1, area->x2 + 1, area->y2 + 1 };
        UnionRect(&dirty, &dirty, &part);
    }
    if (lv_disp_flush_is_last(drv) && !IsRectEmpty(&dirty)) {
        int w = viewport.right - viewport.left, h = viewport.bottom - viewport.top;
        /* Include the interpolation boundary on both sides of each partial redraw. */
        RECT scaled = {
            viewport.left + dirty.left * w / WIDTH - 2,
            viewport.top + dirty.top * h / HEIGHT - 2,
            viewport.left + dirty.right * w / WIDTH + 2,
            viewport.top + dirty.bottom * h / HEIGHT + 2
        };
        InvalidateRect(window, &scaled, FALSE);
        SetRectEmpty(&dirty);
    }
    lv_disp_flush_ready(drv);
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (!IsRectEmpty(&viewport)) {
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, NULL);
        StretchDIBits(dc, viewport.left, viewport.top,
                      viewport.right - viewport.left, viewport.bottom - viewport.top,
                      0, 0, WIDTH, HEIGHT, framebuffer, (const BITMAPINFO *)&bitmap,
                      DIB_RGB_COLORS, SRCCOPY);
        ExcludeClipRect(dc, viewport.left, viewport.top, viewport.right, viewport.bottom);
    }
    FillRect(dc, &ps.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
    EndPaint(hwnd, &ps);
}

static void key_down(WPARAM vk, bool repeat)
{
    if (wb_done()) {
        if (!repeat && (vk == 'A' || vk == 'B' || vk == VK_RETURN || vk == VK_BACK || vk == VK_ESCAPE))
            return_home();
        return;
    }
    switch (vk) {
    case VK_UP:    wb_key(WB_UP); return;
    case VK_DOWN:  wb_key(WB_DOWN); return;
    case VK_LEFT:  wb_key(WB_LEFT); return;
    case VK_RIGHT: wb_key(WB_RIGHT); return;
    }
    if (repeat) return; /* Holding Enter must never confirm another action. */
    switch (vk) {
    case 'A': case 'B': case 'X': case 'Y': case 'L': case 'R': case 'M': case 'S':
        controller_demo_button((char)vk);
        break;
    case VK_RETURN: wb_key(WB_A); break;
    case VK_BACK: case VK_ESCAPE: wb_key(WB_B); break;
    case VK_SPACE: wb_key(WB_START); break;
    }
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        viewport = fit(LOWORD(lp), HIWORD(lp));
        tapping = false;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_TIMER: {
        DWORD now = GetTickCount();
        lv_tick_inc(now - last_tick);
        last_tick = now;
        if (wb_play_pending()) wb_play_selected();
        if (!wb_done()) wb_tick();
        else if (!handoff) show_handoff();
        lv_timer_handler();
        return 0;
    }
    case WM_KEYDOWN:
        key_down(wp, (lp & (1L << 30)) != 0);
        return 0;
    case WM_LBUTTONDOWN:
        tapping = panel_point(viewport, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &origin);
        if (tapping) SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP: {
        POINT p;
        if (tapping && (!panel_point(viewport, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &p) ||
                        labs(p.x - origin.x) > TAP_SLOP || labs(p.y - origin.y) > TAP_SLOP))
            tapping = false;
        if (msg == WM_LBUTTONUP && GetCapture() == hwnd) {
            bool tap = tapping;
            ReleaseCapture();
            if (tap && wb_done()) return_home();
            else if (tap) wb_tap(origin.x, origin.y);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        tapping = false;
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND create_window(HINSTANCE instance)
{
    WNDCLASSW wc = {
        .lpfnWndProc = window_proc, .hInstance = instance,
        .lpszClassName = L"FunKeyWorkbench", .hCursor = LoadCursorW(NULL, IDC_ARROW)
    };
    if (!RegisterClassW(&wc)) return NULL;
    RECT work, border = {0};
    DWORD style = WS_OVERLAPPEDWINDOW;
    UINT dpi = GetDpiForSystem();
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) ||
        !AdjustWindowRectExForDpi(&border, style, FALSE, 0, dpi)) return NULL;
    int max_w = work.right - work.left, max_h = work.bottom - work.top;
    int extra_w = border.right - border.left, extra_h = border.bottom - border.top;
    int preferred = MulDiv(620, (int)dpi, 96);
    int available = max_w - extra_w - 24;
    RECT panel = fit(preferred < available ? preferred : available, max_h - extra_h - 24);
    int w = panel.right - panel.left + extra_w, h = panel.bottom - panel.top + extra_h;
    return CreateWindowExW(0, wc.lpszClassName,
        L"T113Boy   |   PC demo   |   Arrows   Enter   Esc   Space",
        style, work.left + (max_w - w) / 2, work.top + (max_h - h) / 2,
        w, h, NULL, NULL, instance, NULL);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR args, int show)
{
    (void)previous;
    (void)args;
    bool self_test = __argc == 2 && !strcmp(__argv[1], "--self-test");
    if (__argc != 1 && !self_test) return EXIT_FAILURE;
    if (!pc_prepare()) {
        if (!self_test)
            MessageBoxW(NULL, L"Cannot access the mock-sd folder. Place the simulator in a "
                        L"writable folder and try again.", L"T113Boy", MB_OK | MB_ICONERROR);
        return EXIT_FAILURE;
    }
    if (self_test) {
        POINT p;
        RECT wide = fit(1440, 1240), tall = fit(540, 900);
        if (panel_point(wide, 179, 0, &p) || panel_point(tall, 0, 139, &p) ||
            !panel_point(wide, 720, 620, &p) || p.x != WIDTH / 2 || p.y != HEIGHT / 2 ||
            !panel_point(tall, 270, 450, &p) || p.x != WIDTH / 2 || p.y != HEIGHT / 2)
            return EXIT_FAILURE;
        return pc_self_test();
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    window = create_window(instance);
    if (!window) return EXIT_FAILURE;
    lv_init();
    lv_disp_draw_buf_t buffer;
    lv_disp_drv_t driver;
    lv_disp_draw_buf_init(&buffer, strip, NULL, WIDTH * 32);
    lv_disp_drv_init(&driver);
    driver.hor_res = WIDTH;
    driver.ver_res = HEIGHT;
    driver.draw_buf = &buffer;
    driver.flush_cb = flush;
    if (!lv_disp_drv_register(&driver)) return EXIT_FAILURE;
    wb_enable_touch();
    wb_init();
    lv_refr_now(NULL);
    last_tick = GetTickCount();
    if (!SetTimer(window, TIMER, 20, NULL)) return EXIT_FAILURE;
    ShowWindow(window, show);
    UpdateWindow(window);
    MSG msg;
    int result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    wb_shutdown();
    return result < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
