#ifndef DDZ_GUI_DISPLAY_MONITOR_H
#define DDZ_GUI_DISPLAY_MONITOR_H

/* winsock2.h must be included before windows.h */
#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#include <wchar.h>

#define DISPLAY_MAX_MONITORS     8
#define DISPLAY_DEVICE_NAME_CAP  64
#define DISPLAY_LABEL_CAP        96
#define DISPLAY_RESOLUTION_COUNT 24

#define DISPLAY_UI_SCALE_MIN_PCT  75
#define DISPLAY_UI_SCALE_MAX_PCT  150
#define DISPLAY_UI_SCALE_STEP_PCT 5
#define DISPLAY_UI_SCALE_DEF_PCT  100
#define DISPLAY_UI_MIN_LOGICAL_W  840
#define DISPLAY_UI_MIN_LOGICAL_H  480
#define DISPLAY_UI_SCALE_MIN_F    0.50f
#define DISPLAY_UI_SCALE_MAX_F    4.00f

typedef struct {
    int            w;
    int            h;
    const wchar_t* aspect;
    const wchar_t* label;
} DisplayResolutionPreset;

typedef struct {
    int left;
    int top;
    int right;
    int bottom;
} DisplayRect;

typedef struct {
    HMONITOR    hmonitor;
    int         index;
    int         is_primary;
    DisplayRect monitor_rect;
    DisplayRect work_rect;
    int         width;
    int         height;
    int         refresh_hz;
    int         dpi;
    char        device_name[DISPLAY_DEVICE_NAME_CAP];
    wchar_t     label[DISPLAY_LABEL_CAP];
} DisplayMonitorInfo;

typedef struct {
    int   monitor_dpi;
    int   dpi_pct;
    int   user_pct;
    float dpi_scale;
    float user_scale;
    float raw_scale;
    float max_safe_scale;
    float effective_scale;
    int   effective_pct;
    int   clamped;
    int   logical_w;
    int   logical_h;
} DisplayUiScaleInfo;

typedef struct {
    DisplayMonitorInfo items[DISPLAY_MAX_MONITORS];
    int                count;
} DisplayMonitorList;

typedef struct {
    int monitor_index;
    int client_w;
    int client_h;
    int win_x;
    int win_y;
    int win_w;
    int win_h;
} DisplayWindowPlacement;

void display_monitor_enumerate(DisplayMonitorList* out_list);
void display_monitor_finalize_list(DisplayMonitorList* list);

int  display_monitor_find_by_device(const DisplayMonitorList* list, const char* device_name);
int  display_monitor_find_by_hmonitor(const DisplayMonitorList* list, HMONITOR hmon);
int  display_monitor_find_by_hwnd(const DisplayMonitorList* list, HWND hwnd);
int  display_monitor_query_hwnd_refresh_hz(HWND hwnd);

int  display_monitor_resolve_index(const DisplayMonitorList* list,
                                   int pref_idx,
                                   const char* pref_device,
                                   int current_win_idx);

void display_monitor_calc_placement(const DisplayMonitorInfo* mon,
                                    int is_windowed,
                                    int render_w, int render_h,
                                    int frame_w, int frame_h,
                                    DisplayWindowPlacement* out);

int            display_resolution_count(void);
void           display_resolution_get(int idx, int* out_w, int* out_h);
const wchar_t* display_resolution_label(int idx);
const wchar_t* display_resolution_aspect(int idx);

void           display_enable_dpi_awareness(void);
int            display_monitor_query_dpi(HMONITOR hmon);
int            display_monitor_query_hwnd_dpi(HWND hwnd);
int            display_ui_scale_sanitize_pct(int pct);
void           display_ui_scale_compute(int render_w, int render_h,
                                        int monitor_dpi, int user_pct,
                                        DisplayUiScaleInfo* out);
int            display_dp_to_px(int dp, float scale);
int            display_dp_to_px_min1(int dp, float scale);
int            display_px_to_dp(int px, float scale);

#endif /* DDZ_GUI_DISPLAY_MONITOR_H */
