#include "display_monitor.h"

#include <stdio.h>
#include <string.h>

static const DisplayResolutionPreset k_display_res_presets[DISPLAY_RESOLUTION_COUNT] = {
    { 1280,  720, L"16:9",  L"1280 x 720 (16:9 默认)" },
    { 1366,  768, L"16:9",  L"1366 x 768 (16:9)" },
    { 1600,  900, L"16:9",  L"1600 x 900 (16:9)" },
    { 1920, 1080, L"16:9",  L"1920 x 1080 (16:9)" },
    { 2560, 1440, L"16:9",  L"2560 x 1440 (16:9)" },
    { 1024,  640, L"16:10", L"1024 x 640 (16:10)" },
    { 1280,  800, L"16:10", L"1280 x 800 (16:10)" },
    { 1440,  900, L"16:10", L"1440 x 900 (16:10)" },
    { 1680, 1050, L"16:10", L"1680 x 1050 (16:10)" },
    { 1920, 1200, L"16:10", L"1920 x 1200 (16:10)" },
    { 2560, 1600, L"16:10", L"2560 x 1600 (16:10)" },
    { 1080,  720, L"3:2",   L"1080 x 720 (3:2)" },
    { 1440,  960, L"3:2",   L"1440 x 960 (3:2)" },
    { 1920, 1280, L"3:2",   L"1920 x 1280 (3:2)" },
    { 2160, 1440, L"3:2",   L"2160 x 1440 (3:2)" },
    { 1024,  768, L"4:3",   L"1024 x 768 (4:3)" },
    { 1280,  960, L"4:3",   L"1280 x 960 (4:3)" },
    { 1440, 1080, L"4:3",   L"1440 x 1080 (4:3)" },
    { 1280, 1024, L"5:4",   L"1280 x 1024 (5:4)" },
    { 1720,  720, L"21:9",  L"1720 x 720 (21:9)" },
    { 2560, 1080, L"21:9",  L"2560 x 1080 (21:9)" },
    { 3440, 1440, L"21:9",  L"3440 x 1440 (21:9)" },
    { 2560,  720, L"32:9",  L"2560 x 720 (32:9)" },
    { 3840, 1080, L"32:9",  L"3840 x 1080 (32:9)" }
};

static void wide_to_utf8_buf(const wchar_t* src, char* dst, int cap)
{
    int n;
    if (!dst || cap <= 0) return;
    dst[0] = '\0';
    if (!src || !*src) return;
    n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, cap, NULL, NULL);
    if (n <= 0) dst[0] = '\0';
    dst[cap - 1] = '\0';
}

static void fit_aspect_rect_i64(int src_w, int src_h, int dst_w, int dst_h,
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

static int query_device_refresh_hz(const wchar_t* device_name)
{
    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(device_name, ENUM_CURRENT_SETTINGS, &dm)) {
        if (dm.dmDisplayFrequency >= 24 && dm.dmDisplayFrequency <= 1000) {
            return (int)dm.dmDisplayFrequency;
        }
    }
    return 60;
}

static int monitor_compare(const DisplayMonitorInfo* a, const DisplayMonitorInfo* b)
{
    if (a->is_primary != b->is_primary) {
        return a->is_primary ? -1 : 1;
    }
    if (a->monitor_rect.left != b->monitor_rect.left) {
        return (a->monitor_rect.left < b->monitor_rect.left) ? -1 : 1;
    }
    if (a->monitor_rect.top != b->monitor_rect.top) {
        return (a->monitor_rect.top < b->monitor_rect.top) ? -1 : 1;
    }
    return _stricmp(a->device_name, b->device_name);
}

static BOOL CALLBACK monitor_enum_proc(HMONITOR hmon, HDC hdc, LPRECT lprc, LPARAM lparam)
{
    DisplayMonitorList* list = (DisplayMonitorList*)lparam;
    MONITORINFOEXW mi;
    DisplayMonitorInfo* item;
    (void)hdc;
    (void)lprc;

    if (!list) return FALSE;
    if (list->count >= DISPLAY_MAX_MONITORS) return TRUE;

    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi)) {
        return TRUE;
    }

    item = &list->items[list->count++];
    memset(item, 0, sizeof(*item));
    item->hmonitor = hmon;
    item->is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) ? 1 : 0;
    item->monitor_rect.left   = mi.rcMonitor.left;
    item->monitor_rect.top    = mi.rcMonitor.top;
    item->monitor_rect.right  = mi.rcMonitor.right;
    item->monitor_rect.bottom = mi.rcMonitor.bottom;
    item->work_rect.left      = mi.rcWork.left;
    item->work_rect.top       = mi.rcWork.top;
    item->work_rect.right     = mi.rcWork.right;
    item->work_rect.bottom    = mi.rcWork.bottom;
    item->refresh_hz          = query_device_refresh_hz(mi.szDevice);
    item->dpi                 = display_monitor_query_dpi(hmon);
    wide_to_utf8_buf(mi.szDevice, item->device_name, DISPLAY_DEVICE_NAME_CAP);

    return TRUE;
}

void display_monitor_finalize_list(DisplayMonitorList* list)
{
    int i, j;
    if (!list) return;
    if (list->count < 0) list->count = 0;
    if (list->count > DISPLAY_MAX_MONITORS) list->count = DISPLAY_MAX_MONITORS;

    for (i = 0; i < list->count; ++i) {
        DisplayMonitorInfo* m = &list->items[i];
        int w = m->monitor_rect.right - m->monitor_rect.left;
        int h = m->monitor_rect.bottom - m->monitor_rect.top;
        if (w <= 0 || h <= 0) {
            w = 1280;
            h = 720;
            m->monitor_rect.right = m->monitor_rect.left + w;
            m->monitor_rect.bottom = m->monitor_rect.top + h;
        }
        m->width = w;
        m->height = h;
        if (m->refresh_hz < 24 || m->refresh_hz > 1000) {
            m->refresh_hz = 60;
        }
        if (m->dpi < 48 || m->dpi > 576) {
            m->dpi = 96;
        }
        m->device_name[DISPLAY_DEVICE_NAME_CAP - 1] = '\0';
    }

    for (i = 1; i < list->count; ++i) {
        DisplayMonitorInfo key = list->items[i];
        j = i - 1;
        while (j >= 0 && monitor_compare(&list->items[j], &key) > 0) {
            list->items[j + 1] = list->items[j];
            --j;
        }
        list->items[j + 1] = key;
    }

    for (i = 0; i < list->count; ++i) {
        DisplayMonitorInfo* m = &list->items[i];
        m->index = i;
        if (m->is_primary) {
            swprintf(m->label, DISPLAY_LABEL_CAP, L"显示器 %d (主) %dx%d",
                     i + 1, m->width, m->height);
        } else {
            swprintf(m->label, DISPLAY_LABEL_CAP, L"显示器 %d %dx%d",
                     i + 1, m->width, m->height);
        }
        m->label[DISPLAY_LABEL_CAP - 1] = L'\0';
    }
}

void display_monitor_enumerate(DisplayMonitorList* out_list)
{
    if (!out_list) return;
    memset(out_list, 0, sizeof(*out_list));

    EnumDisplayMonitors(NULL, NULL, monitor_enum_proc, (LPARAM)out_list);

    if (out_list->count == 0) {
        int scr_w = GetSystemMetrics(SM_CXSCREEN);
        int scr_h = GetSystemMetrics(SM_CYSCREEN);
        RECT wa;
        DisplayMonitorInfo* m = &out_list->items[0];
        if (scr_w < 800) scr_w = 1280;
        if (scr_h < 600) scr_h = 720;
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
            wa.left = 0;
            wa.top = 0;
            wa.right = scr_w;
            wa.bottom = scr_h;
        }
        m->hmonitor = NULL;
        m->is_primary = 1;
        m->monitor_rect.left = 0;
        m->monitor_rect.top = 0;
        m->monitor_rect.right = scr_w;
        m->monitor_rect.bottom = scr_h;
        m->work_rect.left = wa.left;
        m->work_rect.top = wa.top;
        m->work_rect.right = wa.right;
        m->work_rect.bottom = wa.bottom;
        m->refresh_hz = query_device_refresh_hz(NULL);
        m->dpi = display_monitor_query_dpi(NULL);
        strncpy(m->device_name, "DISPLAY1", DISPLAY_DEVICE_NAME_CAP - 1);
        m->device_name[DISPLAY_DEVICE_NAME_CAP - 1] = '\0';
        out_list->count = 1;
    }

    display_monitor_finalize_list(out_list);
}

int display_monitor_find_by_device(const DisplayMonitorList* list, const char* device_name)
{
    int i;
    if (!list || !device_name || device_name[0] == '\0') return -1;
    for (i = 0; i < list->count; ++i) {
        if (list->items[i].device_name[0] != '\0' &&
            _stricmp(list->items[i].device_name, device_name) == 0) {
            return i;
        }
    }
    return -1;
}

int display_monitor_find_by_hmonitor(const DisplayMonitorList* list, HMONITOR hmon)
{
    int i;
    if (!list || !hmon) return -1;
    for (i = 0; i < list->count; ++i) {
        if (list->items[i].hmonitor == hmon) {
            return i;
        }
    }
    return -1;
}

int display_monitor_find_by_hwnd(const DisplayMonitorList* list, HWND hwnd)
{
    HMONITOR hmon;
    int idx;
    RECT wr;
    int cx, cy, i;

    if (!list || list->count <= 0 || !hwnd) return -1;

    hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    idx = display_monitor_find_by_hmonitor(list, hmon);
    if (idx >= 0) return idx;

    if (GetWindowRect(hwnd, &wr)) {
        cx = wr.left + (wr.right - wr.left) / 2;
        cy = wr.top + (wr.bottom - wr.top) / 2;
        for (i = 0; i < list->count; ++i) {
            const DisplayRect* mr = &list->items[i].monitor_rect;
            if (cx >= mr->left && cx < mr->right &&
                cy >= mr->top && cy < mr->bottom) {
                return i;
            }
        }
    }
    return -1;
}

int display_monitor_query_hwnd_refresh_hz(HWND hwnd)
{
    if (hwnd) {
        HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (hmon) {
            MONITORINFOEXW mi;
            memset(&mi, 0, sizeof(mi));
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hmon, (LPMONITORINFO)&mi)) {
                return query_device_refresh_hz(mi.szDevice);
            }
        }
    }
    return query_device_refresh_hz(NULL);
}

int display_monitor_resolve_index(const DisplayMonitorList* list,
                                  int pref_idx,
                                  const char* pref_device,
                                  int current_win_idx)
{
    int is_auto;
    int found;

    if (!list || list->count <= 0) return -1;

    is_auto = (pref_idx < 0 && (!pref_device || pref_device[0] == '\0')) ? 1 : 0;
    if (is_auto) {
        if (current_win_idx >= 0 && current_win_idx < list->count) {
            return current_win_idx;
        }
        return 0;
    }

    if (pref_device && pref_device[0] != '\0') {
        found = display_monitor_find_by_device(list, pref_device);
        if (found >= 0) return found;
    }

    if (pref_idx >= 0 && pref_idx < list->count) {
        return pref_idx;
    }

    if (current_win_idx >= 0 && current_win_idx < list->count) {
        return current_win_idx;
    }
    return 0;
}

void display_monitor_calc_placement(const DisplayMonitorInfo* mon,
                                    int is_windowed,
                                    int render_w, int render_h,
                                    int frame_w, int frame_h,
                                    DisplayWindowPlacement* out)
{
    int mon_w, mon_h;

    if (!mon || !out) return;
    memset(out, 0, sizeof(*out));

    if (render_w < 640) render_w = 1280;
    if (render_h < 400) render_h = 720;
    if (frame_w < 0) frame_w = 0;
    if (frame_h < 0) frame_h = 0;

    mon_w = (mon->width > 0) ? mon->width : (mon->monitor_rect.right - mon->monitor_rect.left);
    mon_h = (mon->height > 0) ? mon->height : (mon->monitor_rect.bottom - mon->monitor_rect.top);
    if (mon_w <= 0) mon_w = 1280;
    if (mon_h <= 0) mon_h = 720;

    out->monitor_index = mon->index;

    if (is_windowed) {
        DisplayRect work = mon->work_rect;
        int wa_w = work.right - work.left;
        int wa_h = work.bottom - work.top;
        int max_cw, max_ch;
        int client_w, client_h;
        int win_w, win_h;
        int win_x, win_y;

        if (wa_w < 640 || wa_h < 400) {
            work = mon->monitor_rect;
            wa_w = mon_w;
            wa_h = mon_h;
        }

        max_cw = wa_w - frame_w;
        max_ch = wa_h - frame_h;
        if (max_cw < 640) max_cw = 640;
        if (max_ch < 400) max_ch = 400;

        if (render_w <= max_cw && render_h <= max_ch) {
            client_w = render_w;
            client_h = render_h;
        } else {
            fit_aspect_rect_i64(render_w, render_h, max_cw, max_ch, &client_w, &client_h);
        }

        win_w = client_w + frame_w;
        win_h = client_h + frame_h;
        win_x = work.left + (wa_w - win_w) / 2;
        win_y = work.top + (wa_h - win_h) / 2;
        if (win_x < work.left) win_x = work.left;
        if (win_y < work.top) win_y = work.top;

        out->client_w = client_w;
        out->client_h = client_h;
        out->win_x = win_x;
        out->win_y = win_y;
        out->win_w = win_w;
        out->win_h = win_h;
    } else {
        out->client_w = mon_w;
        out->client_h = mon_h;
        out->win_x = mon->monitor_rect.left;
        out->win_y = mon->monitor_rect.top;
        out->win_w = mon_w;
        out->win_h = mon_h;
    }
}

int display_resolution_count(void)
{
    return DISPLAY_RESOLUTION_COUNT;
}

void display_resolution_get(int idx, int* out_w, int* out_h)
{
    if (idx < 0 || idx >= DISPLAY_RESOLUTION_COUNT) idx = 0;
    if (out_w) *out_w = k_display_res_presets[idx].w;
    if (out_h) *out_h = k_display_res_presets[idx].h;
}

const wchar_t* display_resolution_label(int idx)
{
    if (idx < 0 || idx >= DISPLAY_RESOLUTION_COUNT) idx = 0;
    return k_display_res_presets[idx].label;
}

const wchar_t* display_resolution_aspect(int idx)
{
    if (idx < 0 || idx >= DISPLAY_RESOLUTION_COUNT) idx = 0;
    return k_display_res_presets[idx].aspect;
}

typedef BOOL (WINAPI *PfnSetProcessDpiAwarenessContext)(HANDLE);
typedef BOOL (WINAPI *PfnSetProcessDPIAware)(void);
typedef HRESULT (WINAPI *PfnSetProcessDpiAwareness)(int);
typedef HRESULT (WINAPI *PfnGetDpiForMonitor)(HMONITOR, int, UINT*, UINT*);
typedef UINT (WINAPI *PfnGetDpiForSystem)(void);
typedef UINT (WINAPI *PfnGetDpiForWindow)(HWND);

static HMODULE get_shcore_module(void)
{
    static HMODULE s_shcore = NULL;
    static int s_tried = 0;
    if (!s_tried) {
        s_shcore = GetModuleHandleW(L"shcore.dll");
        if (!s_shcore) {
            s_shcore = LoadLibraryW(L"shcore.dll");
        }
        s_tried = 1;
    }
    return s_shcore;
}

void display_enable_dpi_awareness(void)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    HMODULE shcore;

    if (user32) {
        PfnSetProcessDpiAwarenessContext pSetCtx =
            (PfnSetProcessDpiAwarenessContext)(void*)GetProcAddress(
                user32, "SetProcessDpiAwarenessContext");
        if (pSetCtx) {
            /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4, fallback -3 */
            if (pSetCtx((HANDLE)(intptr_t)-4)) return;
            if (pSetCtx((HANDLE)(intptr_t)-3)) return;
        }
    }

    shcore = get_shcore_module();
    if (shcore) {
        PfnSetProcessDpiAwareness pSetAware =
            (PfnSetProcessDpiAwareness)(void*)GetProcAddress(
                shcore, "SetProcessDpiAwareness");
        if (pSetAware) {
            /* PROCESS_PER_MONITOR_DPI_AWARE = 2 */
            if (SUCCEEDED(pSetAware(2))) return;
        }
    }

    if (user32) {
        PfnSetProcessDPIAware pSetLegacy =
            (PfnSetProcessDPIAware)(void*)GetProcAddress(
                user32, "SetProcessDPIAware");
        if (pSetLegacy) {
            pSetLegacy();
        }
    }
}

int display_monitor_query_dpi(HMONITOR hmon)
{
    HMODULE shcore;
    HMODULE user32;
    HDC hdc;

    if (hmon) {
        shcore = get_shcore_module();
        if (shcore) {
            PfnGetDpiForMonitor pGetDpiForMonitor =
                (PfnGetDpiForMonitor)(void*)GetProcAddress(
                    shcore, "GetDpiForMonitor");
            if (pGetDpiForMonitor) {
                UINT dx = 0;
                UINT dy = 0;
                /* MDT_EFFECTIVE_DPI = 0 */
                if (SUCCEEDED(pGetDpiForMonitor(hmon, 0, &dx, &dy))) {
                    if (dx >= 48 && dx <= 576) {
                        return (int)dx;
                    }
                }
            }
        }
    }

    user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        PfnGetDpiForSystem pGetSysDpi =
            (PfnGetDpiForSystem)(void*)GetProcAddress(user32, "GetDpiForSystem");
        if (pGetSysDpi) {
            UINT d = pGetSysDpi();
            if (d >= 48 && d <= 576) {
                return (int)d;
            }
        }
    }

    hdc = GetDC(NULL);
    if (hdc) {
        int d = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(NULL, hdc);
        if (d >= 48 && d <= 576) {
            return d;
        }
    }
    return 96;
}

int display_monitor_query_hwnd_dpi(HWND hwnd)
{
    HMODULE user32;
    HMONITOR hmon;

    if (hwnd) {
        user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            PfnGetDpiForWindow pGetWinDpi =
                (PfnGetDpiForWindow)(void*)GetProcAddress(user32, "GetDpiForWindow");
            if (pGetWinDpi) {
                UINT d = pGetWinDpi(hwnd);
                if (d >= 48 && d <= 576) {
                    return (int)d;
                }
            }
        }
        hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (hmon) {
            return display_monitor_query_dpi(hmon);
        }
    }
    return display_monitor_query_dpi(NULL);
}

int display_ui_scale_sanitize_pct(int pct)
{
    int snapped;
    if (pct <= DISPLAY_UI_SCALE_MIN_PCT) return DISPLAY_UI_SCALE_MIN_PCT;
    if (pct >= DISPLAY_UI_SCALE_MAX_PCT) return DISPLAY_UI_SCALE_MAX_PCT;
    snapped = ((pct + DISPLAY_UI_SCALE_STEP_PCT / 2) / DISPLAY_UI_SCALE_STEP_PCT) *
              DISPLAY_UI_SCALE_STEP_PCT;
    if (snapped < DISPLAY_UI_SCALE_MIN_PCT) snapped = DISPLAY_UI_SCALE_MIN_PCT;
    if (snapped > DISPLAY_UI_SCALE_MAX_PCT) snapped = DISPLAY_UI_SCALE_MAX_PCT;
    return snapped;
}

void display_ui_scale_compute(int render_w, int render_h,
                              int monitor_dpi, int user_pct,
                              DisplayUiScaleInfo* out)
{
    float max_w;
    float max_h;
    float max_safe;
    float eff;
    int clamped = 0;

    if (!out) return;
    memset(out, 0, sizeof(*out));

    if (render_w < 1) render_w = 1280;
    if (render_h < 1) render_h = 720;
    if (monitor_dpi < 48 || monitor_dpi > 576) monitor_dpi = 96;
    user_pct = display_ui_scale_sanitize_pct(user_pct);

    out->monitor_dpi = monitor_dpi;
    out->dpi_pct = (monitor_dpi * 100 + 48) / 96;
    out->user_pct = user_pct;
    out->dpi_scale = (float)monitor_dpi / 96.0f;
    out->user_scale = (float)user_pct / 100.0f;
    out->raw_scale = out->dpi_scale * out->user_scale;

    max_w = (float)render_w / (float)DISPLAY_UI_MIN_LOGICAL_W;
    max_h = (float)render_h / (float)DISPLAY_UI_MIN_LOGICAL_H;
    max_safe = (max_w < max_h) ? max_w : max_h;
    if (max_safe < DISPLAY_UI_SCALE_MIN_F) max_safe = DISPLAY_UI_SCALE_MIN_F;
    if (max_safe > DISPLAY_UI_SCALE_MAX_F) max_safe = DISPLAY_UI_SCALE_MAX_F;
    out->max_safe_scale = max_safe;

    eff = out->raw_scale;
    if (eff < DISPLAY_UI_SCALE_MIN_F) {
        eff = DISPLAY_UI_SCALE_MIN_F;
        clamped = 1;
    }
    if (eff > DISPLAY_UI_SCALE_MAX_F) {
        eff = DISPLAY_UI_SCALE_MAX_F;
        clamped = 1;
    }
    if (eff > max_safe + 0.0001f) {
        eff = max_safe;
        clamped = 1;
    }

    out->effective_scale = eff;
    out->effective_pct = (int)(eff * 100.0f + 0.5f);
    out->clamped = clamped;
    out->logical_w = (int)((float)render_w / eff + 0.5f);
    out->logical_h = (int)((float)render_h / eff + 0.5f);
}

int display_dp_to_px(int dp, float scale)
{
    float v;
    if (dp == 0) return 0;
    if (scale <= 0.0f) scale = 1.0f;
    v = (float)dp * scale;
    return (v >= 0.0f) ? (int)(v + 0.5f) : (int)(v - 0.5f);
}

int display_dp_to_px_min1(int dp, float scale)
{
    int px;
    if (dp <= 0) return 0;
    px = display_dp_to_px(dp, scale);
    return (px < 1) ? 1 : px;
}

int display_px_to_dp(int px, float scale)
{
    float v;
    if (px == 0) return 0;
    if (scale <= 0.0f) scale = 1.0f;
    v = (float)px / scale;
    return (v >= 0.0f) ? (int)(v + 0.5f) : (int)(v - 0.5f);
}
