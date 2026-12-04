#include "ui_common.h"

#include <mmsystem.h>
#include <stdio.h>
#include <string.h>

static const wchar_t* k_fps_labels[UI_FPS_LIMIT_COUNT] = {
    L"30 FPS",
    L"60 FPS",
    L"120 FPS",
    L"144 FPS",
    L"跟随显示器"
};

static IMAGE g_render_target;
static UiRenderState g_render = {
    1280, 720, 1280, 720, 0, 0, 1280, 720, 0, 0, 1, 0, 0, 1280, 720, 60,
    96, 100, 1.0f, 0, 1280, 720
};
static float g_ui_scale = 1.0f;

static int           g_qpc_inited = 0;
static LARGE_INTEGER g_qpc_freq;
static LARGE_INTEGER g_qpc_start;
static double        g_qpc_inv_freq_ms = 0.0;

static int           g_fps_limit_idx = UI_FPS_60;
static int           g_cached_mon_hz = 60;
static double        g_mon_hz_last_check_ms = 0.0;
static int           g_high_res_timer = 0;
static double        g_frame_start_ms = 0.0;

static void frame_set_high_res_timer(int enable)
{
    int want = enable ? 1 : 0;
    if (want == g_high_res_timer) return;
    if (want) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) {
            g_high_res_timer = 1;
        }
    } else {
        timeEndPeriod(1);
        g_high_res_timer = 0;
    }
}

static void frame_sync_timer_mode(void)
{
    int target_hz = ui_fps_resolve_target_hz(g_fps_limit_idx, g_cached_mon_hz);
    frame_set_high_res_timer((target_hz > 30) ? 1 : 0);
}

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

static void recompute_ui_scale(void)
{
    DisplayUiScaleInfo info;
    display_ui_scale_compute(g_render.render_w, g_render.render_h,
                             g_render.monitor_dpi, g_render.ui_scale_user_pct,
                             &info);
    g_ui_scale = info.effective_scale;
    g_render.monitor_dpi = info.monitor_dpi;
    g_render.ui_scale_user_pct = info.user_pct;
    g_render.ui_scale = info.effective_scale;
    g_render.ui_scale_clamped = info.clamped;
    g_render.logical_w = info.logical_w;
    g_render.logical_h = info.logical_h;
}

void ui_dp_set_scale(float scale)
{
    if (scale < DISPLAY_UI_SCALE_MIN_F) scale = DISPLAY_UI_SCALE_MIN_F;
    if (scale > DISPLAY_UI_SCALE_MAX_F) scale = DISPLAY_UI_SCALE_MAX_F;
    g_ui_scale = scale;
    g_render.ui_scale = scale;
    if (g_render.render_w > 0 && g_render.render_h > 0) {
        g_render.logical_w = (int)((float)g_render.render_w / scale + 0.5f);
        g_render.logical_h = (int)((float)g_render.render_h / scale + 0.5f);
    }
}

float ui_dp_get_scale(void)
{
    return g_ui_scale;
}

int ui_dp(int dp)
{
    return display_dp_to_px(dp, g_ui_scale);
}

int ui_dp_min1(int dp)
{
    return display_dp_to_px_min1(dp, g_ui_scale);
}

float ui_dp_f(float dp)
{
    return dp * g_ui_scale;
}

int ui_px_to_dp(int px)
{
    return display_px_to_dp(px, g_ui_scale);
}

void ui_apply_ui_scale(int user_scale_pct)
{
    g_render.ui_scale_user_pct = display_ui_scale_sanitize_pct(user_scale_pct);
    recompute_ui_scale();
}

int ui_refresh_monitor_dpi(int user_scale_pct)
{
    HWND hwnd = GetHWnd();
    float old_scale = g_ui_scale;
    float diff;
    int dpi;

    if (hwnd) {
        dpi = display_monitor_query_hwnd_dpi(hwnd);
        if (dpi >= 48 && dpi <= 576) {
            g_render.monitor_dpi = dpi;
        }
    }
    g_render.ui_scale_user_pct = display_ui_scale_sanitize_pct(user_scale_pct);
    recompute_ui_scale();
    diff = g_ui_scale - old_scale;
    return (diff < -0.001f || diff > 0.001f) ? 1 : 0;
}

void ui_set_font(int height_dp, int bold)
{
    LOGFONTW lf;
    int height_px = ui_dp(height_dp);
    if (height_px < 10) height_px = 10;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = height_px;
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy(lf.lfFaceName, L"Microsoft YaHei UI", LF_FACESIZE - 1);
    lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
    settextstyle(&lf);
}

void ui_draw_text_rect(const UiRect* r, const wchar_t* text,
                         COLORREF color, int font_h_dp, int bold, UINT align)
{
    RECT wr;
    if (!r || !text) return;
    wr.left = r->x;
    wr.top = r->y;
    wr.right = r->x + r->w;
    wr.bottom = r->y + r->h;
    setbkmode(TRANSPARENT);
    settextcolor(color);
    ui_set_font(font_h_dp, bold);
    drawtext(text, &wr, align);
}

void ui_draw_panel_box(const UiRect* r, COLORREF fill, COLORREF border, int radius_dp)
{
    int radius_px;
    if (!r) return;
    radius_px = (radius_dp > 0) ? ui_dp(radius_dp) : 0;
    setfillcolor(fill);
    setlinecolor(border);
    setlinestyle(PS_SOLID, ui_dp_min1(1));
    if (radius_px > 0) {
        fillroundrect(r->x, r->y, r->x + r->w, r->y + r->h, radius_px, radius_px);
    } else {
        fillrectangle(r->x, r->y, r->x + r->w, r->y + r->h);
    }
}

void ui_draw_dim_overlay(int alpha)
{
    DWORD* buf;
    int w;
    int h;
    int total;
    int inv;
    int i;

    if (alpha <= 0) return;
    if (alpha > 255) alpha = 255;

    buf = GetImageBuffer(GetWorkingImage());
    w = getwidth();
    h = getheight();
    if (!buf || w <= 0 || h <= 0) return;

    GdiFlush();

    inv = 256 - alpha;
    total = w * h;
    for (i = 0; i < total; ++i) {
        DWORD p = buf[i];
        int sr = (int)((p >> 16) & 0xFF);
        int sg = (int)((p >> 8) & 0xFF);
        int sb = (int)(p & 0xFF);
        int rr = (sr * inv + 8 * alpha) >> 8;
        int gg = (sg * inv + 12 * alpha) >> 8;
        int bl = (sb * inv + 20 * alpha) >> 8;
        buf[i] = (p & 0xFF000000UL) |
                 ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
    }
}

int ui_resolution_count(void)
{
    return display_resolution_count();
}

void ui_resolution_get(int idx, int* out_w, int* out_h)
{
    display_resolution_get(idx, out_w, out_h);
}

const wchar_t* ui_resolution_label(int idx)
{
    return display_resolution_label(idx);
}

const wchar_t* ui_resolution_aspect(int idx)
{
    return display_resolution_aspect(idx);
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
                          int monitor_idx, const char* monitor_device,
                          int* out_w, int* out_h)
{
    HWND hwnd = GetHWnd();
    DisplayMonitorList mon_list;
    const DisplayMonitorInfo* target_mon;
    DisplayWindowPlacement place;
    int cur_mon_idx = -1;
    int target_idx = 0;
    int actual_disp_w, actual_disp_h;
    LONG_PTR cur_style = 0;
    LONG_PTR win_style;
    LONG_PTR pop_style;
    DWORD ex_style = 0;
    RECT frame_r;
    int frame_w = 0;
    int frame_h = 0;

    if (render_w < 640) render_w = 1280;
    if (render_h < 400) render_h = 720;

    display_monitor_enumerate(&mon_list);
    cur_mon_idx = display_monitor_find_by_hwnd(&mon_list, hwnd);
    target_idx = display_monitor_resolve_index(&mon_list, monitor_idx,
                                               monitor_device, cur_mon_idx);
    if (target_idx < 0 || target_idx >= mon_list.count) target_idx = 0;
    target_mon = &mon_list.items[target_idx];

    if (hwnd) {
        cur_style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        ex_style = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    }

    win_style = cur_style;
    win_style &= ~(LONG_PTR)(WS_POPUP | WS_THICKFRAME | WS_MAXIMIZEBOX);
    win_style |= (LONG_PTR)(WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);

    pop_style = cur_style;
    pop_style &= ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                             WS_MAXIMIZEBOX | WS_SYSMENU);
    pop_style |= (LONG_PTR)WS_POPUP;

    if (mode == UI_SCREEN_WINDOWED) {
        typedef BOOL (WINAPI *PfnAdjustWindowRectExForDpi)(LPRECT, DWORD, BOOL, DWORD, UINT);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        PfnAdjustWindowRectExForDpi pAdjDpi = user32
            ? (PfnAdjustWindowRectExForDpi)(void*)GetProcAddress(
                user32, "AdjustWindowRectExForDpi")
            : NULL;
        frame_r.left = 0;
        frame_r.top = 0;
        frame_r.right = 0;
        frame_r.bottom = 0;
        if (pAdjDpi) {
            UINT dpi_arg = (target_mon->dpi >= 48 && target_mon->dpi <= 576)
                         ? (UINT)target_mon->dpi : 96u;
            pAdjDpi(&frame_r, (DWORD)win_style, FALSE, ex_style, dpi_arg);
        } else {
            AdjustWindowRectEx(&frame_r, (DWORD)win_style, FALSE, ex_style);
        }
        frame_w = frame_r.right - frame_r.left;
        frame_h = frame_r.bottom - frame_r.top;
    }

    display_monitor_calc_placement(target_mon,
                                   (mode == UI_SCREEN_WINDOWED) ? 1 : 0,
                                   render_w, render_h,
                                   frame_w, frame_h,
                                   &place);

    if (hwnd) {
        LONG_PTR target_style = (mode == UI_SCREEN_WINDOWED) ? win_style : pop_style;
        HWND z_order = (mode == UI_SCREEN_FULLSCREEN) ? HWND_TOPMOST : HWND_NOTOPMOST;

        SetWorkingImage(NULL);
        EndBatchDraw();

        if (IsZoomed(hwnd)) {
            ShowWindow(hwnd, SW_RESTORE);
        }

        SetWindowLongPtrW(hwnd, GWL_STYLE, target_style);
        SetWindowPos(hwnd, z_order,
                     place.win_x, place.win_y, place.win_w, place.win_h,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE);

        Resize(NULL, place.client_w, place.client_h);

        SetWindowPos(hwnd, z_order,
                     place.win_x, place.win_y, place.win_w, place.win_h,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);

        actual_disp_w = getwidth();
        actual_disp_h = getheight();
        if (actual_disp_w <= 0) actual_disp_w = place.client_w;
        if (actual_disp_h <= 0) actual_disp_h = place.client_h;

        BeginBatchDraw();
        flushmessage(EX_MOUSE);
    } else {
        actual_disp_w = place.client_w;
        actual_disp_h = place.client_h;
    }

    g_render.render_w = render_w;
    g_render.render_h = render_h;
    g_render.display_w = actual_disp_w;
    g_render.display_h = actual_disp_h;
    g_render.monitor_index = target_idx;
    g_render.monitor_count = mon_list.count;
    g_render.monitor_x = target_mon->monitor_rect.left;
    g_render.monitor_y = target_mon->monitor_rect.top;
    g_render.monitor_w = target_mon->width;
    g_render.monitor_h = target_mon->height;
    g_render.monitor_refresh_hz = target_mon->refresh_hz;
    g_render.monitor_dpi = target_mon->dpi;
    if (hwnd) {
        int hd = display_monitor_query_hwnd_dpi(hwnd);
        if (hd >= 48 && hd <= 576) {
            g_render.monitor_dpi = hd;
        }
    }
    recompute_ui_scale();
    g_cached_mon_hz = target_mon->refresh_hz;
    g_mon_hz_last_check_ms = ui_time_now_ms();
    frame_sync_timer_mode();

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

double ui_time_now_ms(void)
{
    LARGE_INTEGER now;
    if (!g_qpc_inited) {
        if (QueryPerformanceFrequency(&g_qpc_freq) && g_qpc_freq.QuadPart > 0) {
            QueryPerformanceCounter(&g_qpc_start);
            g_qpc_inv_freq_ms = 1000.0 / (double)g_qpc_freq.QuadPart;
        } else {
            g_qpc_freq.QuadPart = 0;
            g_qpc_start.QuadPart = 0;
            g_qpc_inv_freq_ms = 0.0;
        }
        g_qpc_inited = 1;
    }
    if (g_qpc_freq.QuadPart > 0 && QueryPerformanceCounter(&now)) {
        return 1.0 + (double)(now.QuadPart - g_qpc_start.QuadPart) * g_qpc_inv_freq_ms;
    }
    return 1.0 + (double)GetTickCount();
}

int ui_fps_limit_count(void)
{
    return UI_FPS_LIMIT_COUNT;
}

const wchar_t* ui_fps_limit_label(int idx)
{
    if (idx < 0 || idx >= UI_FPS_LIMIT_COUNT) idx = UI_FPS_60;
    return k_fps_labels[idx];
}

int ui_fps_resolve_target_hz(int fps_limit_idx, int monitor_refresh_hz)
{
    switch (fps_limit_idx) {
    case UI_FPS_30:      return 30;
    case UI_FPS_60:      return 60;
    case UI_FPS_120:     return 120;
    case UI_FPS_144:     return 144;
    case UI_FPS_MONITOR:
        return (monitor_refresh_hz >= 24 && monitor_refresh_hz <= 1000)
               ? monitor_refresh_hz : 60;
    default:             return 60;
    }
}

void ui_frame_set_fps_limit(int fps_limit_idx)
{
    if (fps_limit_idx < 0 || fps_limit_idx >= UI_FPS_LIMIT_COUNT) {
        fps_limit_idx = UI_FPS_60;
    }
    g_fps_limit_idx = fps_limit_idx;
    if (g_fps_limit_idx == UI_FPS_MONITOR) {
        int hz = display_monitor_query_hwnd_refresh_hz(GetHWnd());
        g_cached_mon_hz = hz;
        g_render.monitor_refresh_hz = hz;
        g_mon_hz_last_check_ms = ui_time_now_ms();
    }
    frame_sync_timer_mode();
}

int ui_frame_get_target_hz(void)
{
    return ui_fps_resolve_target_hz(g_fps_limit_idx, g_cached_mon_hz);
}

void ui_frame_begin(void)
{
    g_frame_start_ms = ui_time_now_ms();
}

void ui_frame_wait_next(void)
{
    HWND hwnd = GetHWnd();
    int target_hz;
    double deadline;
    double now;

    if (hwnd && IsIconic(hwnd)) {
        Sleep(30);
        return;
    }

    if (g_fps_limit_idx == UI_FPS_MONITOR) {
        now = ui_time_now_ms();
        if (g_mon_hz_last_check_ms <= 0.0 || (now - g_mon_hz_last_check_ms) >= 500.0) {
            int hz = display_monitor_query_hwnd_refresh_hz(hwnd);
            g_mon_hz_last_check_ms = now;
            if (hz != g_cached_mon_hz) {
                g_cached_mon_hz = hz;
                g_render.monitor_refresh_hz = hz;
                frame_sync_timer_mode();
            }
        }
    }

    target_hz = ui_fps_resolve_target_hz(g_fps_limit_idx, g_cached_mon_hz);
    deadline = g_frame_start_ms + 1000.0 / (double)target_hz;

    while ((now = ui_time_now_ms()) < deadline) {
        double rem = deadline - now;
        if (g_high_res_timer) {
            if (rem > 2.0) {
                DWORD ms = (DWORD)(rem - 1.5);
                if (ms < 1) ms = 1;
                Sleep(ms);
            } else {
                Sleep(0);
            }
        } else {
            if (rem > 16.0) {
                Sleep(10);
            } else if (rem > 1.0) {
                Sleep(1);
            } else {
                break;
            }
        }
    }
}

void ui_frame_shutdown(void)
{
    frame_set_high_res_timer(0);
}
