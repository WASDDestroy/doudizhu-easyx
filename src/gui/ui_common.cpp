#include "ui_common.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    int            w;
    int            h;
    const wchar_t* label;
} UiResolutionPreset;

static const UiResolutionPreset k_res_presets[UI_RESOLUTION_COUNT] = {
    { 1280, 720,  L"1280 x 720 (默认)" },
    { 1600, 900,  L"1600 x 900" },
    { 1920, 1080, L"1920 x 1080" },
    { 1024, 640,  L"1024 x 640" }
};

static IMAGE g_render_target;
static UiRenderState g_render = { 1280, 720, 1280, 720, 0, 0, 1280, 720, 0 };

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

int ui_resolution_count(void)
{
    return UI_RESOLUTION_COUNT;
}

void ui_resolution_get(int idx, int* out_w, int* out_h)
{
    if (idx < 0 || idx >= UI_RESOLUTION_COUNT) idx = 0;
    if (out_w) *out_w = k_res_presets[idx].w;
    if (out_h) *out_h = k_res_presets[idx].h;
}

const wchar_t* ui_resolution_label(int idx)
{
    if (idx < 0 || idx >= UI_RESOLUTION_COUNT) idx = 0;
    return k_res_presets[idx].label;
}

static void fit_aspect_rect(int src_w, int src_h, int dst_w, int dst_h,
                            int* out_w, int* out_h)
{
    int w, h;
    if ((int64_t)src_w * dst_h >= (int64_t)dst_w * src_h) {
        w = dst_w;
        h = (int)((int64_t)dst_w * src_h / src_w);
    } else {
        h = dst_h;
        w = (int)((int64_t)dst_h * src_w / src_h);
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    *out_w = w;
    *out_h = h;
}

void ui_apply_screen_mode(int mode, int render_w, int render_h,
                          int* out_w, int* out_h)
{
    HWND hwnd = GetHWnd();
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    RECT wa;
    int wa_w, wa_h;
    int disp_w, disp_h;
    int actual_disp_w, actual_disp_h;
    LONG_PTR cur_style = 0;
    LONG_PTR win_style;
    DWORD ex_style = 0;

    if (render_w < 640) render_w = 1280;
    if (render_h < 400) render_h = 720;
    if (scr_w < 800) scr_w = 1280;
    if (scr_h < 600) scr_h = 720;

    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
        wa.left = 0;
        wa.top = 0;
        wa.right = scr_w;
        wa.bottom = scr_h;
    }
    wa_w = wa.right - wa.left;
    wa_h = wa.bottom - wa.top;
    if (wa_w < 640) wa_w = scr_w;
    if (wa_h < 400) wa_h = scr_h;

    if (hwnd) {
        cur_style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        ex_style = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    }
    win_style = cur_style;
    win_style &= ~(LONG_PTR)(WS_POPUP | WS_THICKFRAME | WS_MAXIMIZEBOX);
    win_style |= (LONG_PTR)(WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);

    if (mode == UI_SCREEN_WINDOWED) {
        RECT frame_r;
        int frame_w, frame_h;
        int max_cw, max_ch;

        frame_r.left = 0;
        frame_r.top = 0;
        frame_r.right = 0;
        frame_r.bottom = 0;
        AdjustWindowRectEx(&frame_r, (DWORD)win_style, FALSE, ex_style);
        frame_w = frame_r.right - frame_r.left;
        frame_h = frame_r.bottom - frame_r.top;

        max_cw = wa_w - frame_w;
        max_ch = wa_h - frame_h;
        if (max_cw < 640) max_cw = 640;
        if (max_ch < 400) max_ch = 400;

        if (render_w <= max_cw && render_h <= max_ch) {
            disp_w = render_w;
            disp_h = render_h;
        } else {
            fit_aspect_rect(render_w, render_h, max_cw, max_ch, &disp_w, &disp_h);
        }
    } else {
        disp_w = scr_w;
        disp_h = scr_h;
    }

    if (hwnd) {
        SetWorkingImage(NULL);
        EndBatchDraw();
        Resize(NULL, disp_w, disp_h);

        if (mode == UI_SCREEN_WINDOWED) {
            RECT wr;
            int win_w, win_h, pos_x, pos_y;
            SetWindowLongPtrW(hwnd, GWL_STYLE, win_style);

            wr.left = 0;
            wr.top = 0;
            wr.right = disp_w;
            wr.bottom = disp_h;
            AdjustWindowRectEx(&wr, (DWORD)win_style, FALSE, ex_style);
            win_w = wr.right - wr.left;
            win_h = wr.bottom - wr.top;
            pos_x = wa.left + (wa_w - win_w) / 2;
            pos_y = wa.top + (wa_h - win_h) / 2;
            if (pos_x < wa.left) pos_x = wa.left;
            if (pos_y < wa.top) pos_y = wa.top;
            SetWindowPos(hwnd, HWND_NOTOPMOST, pos_x, pos_y, win_w, win_h,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        } else {
            HWND z_order = (mode == UI_SCREEN_FULLSCREEN) ? HWND_TOPMOST : HWND_NOTOPMOST;
            LONG_PTR pop_style = cur_style;
            pop_style &= ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                                     WS_MAXIMIZEBOX | WS_SYSMENU);
            pop_style |= (LONG_PTR)WS_POPUP;
            SetWindowLongPtrW(hwnd, GWL_STYLE, pop_style);
            SetWindowPos(hwnd, z_order, 0, 0, disp_w, disp_h,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }

        actual_disp_w = getwidth();
        actual_disp_h = getheight();
        if (actual_disp_w <= 0) actual_disp_w = disp_w;
        if (actual_disp_h <= 0) actual_disp_h = disp_h;

        BeginBatchDraw();
        flushmessage(EX_MOUSE);
    } else {
        actual_disp_w = disp_w;
        actual_disp_h = disp_h;
    }

    g_render.render_w = render_w;
    g_render.render_h = render_h;
    g_render.display_w = actual_disp_w;
    g_render.display_h = actual_disp_h;

    if (actual_disp_w == render_w && actual_disp_h == render_h) {
        g_render.scaled = 0;
        g_render.viewport_x = 0;
        g_render.viewport_y = 0;
        g_render.viewport_w = actual_disp_w;
        g_render.viewport_h = actual_disp_h;
    } else {
        int vp_w, vp_h;
        fit_aspect_rect(render_w, render_h, actual_disp_w, actual_disp_h, &vp_w, &vp_h);
        g_render.scaled = 1;
        g_render.viewport_w = vp_w;
        g_render.viewport_h = vp_h;
        g_render.viewport_x = (actual_disp_w - vp_w) / 2;
        g_render.viewport_y = (actual_disp_h - vp_h) / 2;
        Resize(&g_render_target, render_w, render_h);
    }

    if (out_w) *out_w = g_render.render_w;
    if (out_h) *out_h = g_render.render_h;
}

void ui_render_get_state(UiRenderState* out)
{
    if (!out) return;
    *out = g_render;
}

void ui_render_begin_frame(void)
{
    if (g_render.scaled) {
        SetWorkingImage(&g_render_target);
    } else {
        SetWorkingImage(NULL);
    }
}

void ui_render_end_frame(void)
{
    HDC dst_dc;
    HDC src_dc;

    if (!g_render.scaled) return;

    SetWorkingImage(NULL);

    if (g_render.viewport_x > 0 || g_render.viewport_y > 0 ||
        g_render.viewport_w < g_render.display_w ||
        g_render.viewport_h < g_render.display_h) {
        setbkcolor(RGB(0, 0, 0));
        cleardevice();
    }

    dst_dc = GetImageHDC(NULL);
    src_dc = GetImageHDC(&g_render_target);
    if (dst_dc && src_dc) {
        SetStretchBltMode(dst_dc, HALFTONE);
        SetBrushOrgEx(dst_dc, 0, 0, NULL);
        StretchBlt(dst_dc,
                   g_render.viewport_x, g_render.viewport_y,
                   g_render.viewport_w, g_render.viewport_h,
                   src_dc,
                   0, 0,
                   g_render.render_w, g_render.render_h,
                   SRCCOPY);
    }
}

void ui_render_map_message(ExMessage* msg)
{
    if (!msg || !g_render.scaled) return;
    if (msg->message >= WM_MOUSEFIRST && msg->message <= WM_MOUSELAST) {
        int dx, dy, lx, ly;
        if (g_render.viewport_w <= 0 || g_render.viewport_h <= 0) return;

        dx = (int)msg->x - g_render.viewport_x;
        dy = (int)msg->y - g_render.viewport_y;

        if (dx < 0) {
            lx = -1;
        } else if (dx >= g_render.viewport_w) {
            lx = g_render.render_w;
        } else {
            lx = (int)((int64_t)dx * g_render.render_w / g_render.viewport_w);
        }

        if (dy < 0) {
            ly = -1;
        } else if (dy >= g_render.viewport_h) {
            ly = g_render.render_h;
        } else {
            ly = (int)((int64_t)dy * g_render.render_h / g_render.viewport_h);
        }

        msg->x = (short)lx;
        msg->y = (short)ly;
    }
}

void ui_render_shutdown(void)
{
    SetWorkingImage(NULL);
    g_render.scaled = 0;
    Resize(&g_render_target, 0, 0);
}
