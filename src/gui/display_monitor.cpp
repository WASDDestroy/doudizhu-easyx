#include "display_monitor.h"

#include <stdio.h>
#include <string.h>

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
