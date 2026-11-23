#include "ui_common.h"

#include <stdio.h>
#include <string.h>

UiRect ui_rect_make(int x, int y, int w, int h)
{
    UiRect r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

int ui_rect_contains(const UiRect* r, int px, int py)
{
    if (!r) return 0;
    return px >= r->x && px < (r->x + r->w) &&
           py >= r->y && py < (r->y + r->h);
}

void ui_utf8_to_wide(const char* src, wchar_t* dst, int cap)
{
    int n;
    if (!dst || cap <= 0) return;
    dst[0] = L'\0';
    if (!src || !*src) return;

    n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, cap);
    if (n <= 0) {
        /* Fallback to system ANSI code page if non-UTF8 bytes appear */
        n = MultiByteToWideChar(CP_ACP, 0, src, -1, dst, cap);
        if (n <= 0) dst[0] = L'\0';
    }
    dst[cap - 1] = L'\0';
}

void ui_wide_to_utf8(const wchar_t* src, char* dst, int cap)
{
    int n;
    if (!dst || cap <= 0) return;
    dst[0] = '\0';
    if (!src || !*src) return;

    n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, cap, NULL, NULL);
    if (n <= 0) dst[0] = '\0';
    dst[cap - 1] = '\0';
}

void ui_set_font(int height, int bold)
{
    LOGFONTW lf;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = height;
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy(lf.lfFaceName, L"Microsoft YaHei UI", LF_FACESIZE - 1);
    lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
    settextstyle(&lf);
}

void ui_draw_text_rect(const UiRect* r, const wchar_t* text,
                         COLORREF color, int font_h, int bold, UINT align)
{
    RECT wr;
    if (!r || !text) return;
    wr.left = r->x;
    wr.top = r->y;
    wr.right = r->x + r->w;
    wr.bottom = r->y + r->h;
    setbkmode(TRANSPARENT);
    settextcolor(color);
    ui_set_font(font_h, bold);
    drawtext(text, &wr, align);
}

void ui_draw_panel_box(const UiRect* r, COLORREF fill, COLORREF border, int radius)
{
    if (!r) return;
    setfillcolor(fill);
    setlinecolor(border);
    setlinestyle(PS_SOLID, 1);
    if (radius > 0) {
        fillroundrect(r->x, r->y, r->x + r->w, r->y + r->h, radius, radius);
    } else {
        fillrectangle(r->x, r->y, r->x + r->w, r->y + r->h);
    }
}

void ui_apply_screen_mode(int mode, int windowed_w, int windowed_h,
                            int* out_w, int* out_h)
{
    HWND hwnd = GetHWnd();
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    int target_w = windowed_w;
    int target_h = windowed_h;
    LONG_PTR style;

    if (target_w < 960) target_w = 1280;
    if (target_h < 600) target_h = 720;
    if (scr_w < 800) scr_w = 1280;
    if (scr_h < 600) scr_h = 720;

    if (mode == UI_SCREEN_BORDERLESS || mode == UI_SCREEN_FULLSCREEN) {
        target_w = scr_w;
        target_h = scr_h;
    }

    if (hwnd) {
        EndBatchDraw();
        Resize(NULL, target_w, target_h);

        style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (mode == UI_SCREEN_WINDOWED) {
            RECT wr;
            int win_w, win_h, pos_x, pos_y;
            style &= ~(LONG_PTR)WS_POPUP;
            style |= (LONG_PTR)(WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);
            SetWindowLongPtrW(hwnd, GWL_STYLE, style);

            wr.left = 0;
            wr.top = 0;
            wr.right = target_w;
            wr.bottom = target_h;
            AdjustWindowRectEx(&wr, (DWORD)style, FALSE,
                               (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
            win_w = wr.right - wr.left;
            win_h = wr.bottom - wr.top;
            pos_x = (scr_w - win_w) / 2;
            pos_y = (scr_h - win_h) / 2;
            if (pos_x < 0) pos_x = 0;
            if (pos_y < 0) pos_y = 0;
            SetWindowPos(hwnd, HWND_NOTOPMOST, pos_x, pos_y, win_w, win_h,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        } else {
            HWND z_order = (mode == UI_SCREEN_FULLSCREEN) ? HWND_TOPMOST : HWND_NOTOPMOST;
            style &= ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                 WS_MAXIMIZEBOX | WS_SYSMENU);
            style |= (LONG_PTR)WS_POPUP;
            SetWindowLongPtrW(hwnd, GWL_STYLE, style);
            SetWindowPos(hwnd, z_order, 0, 0, target_w, target_h,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }

        BeginBatchDraw();
    }

    if (out_w) *out_w = getwidth();
    if (out_h) *out_h = getheight();
}
