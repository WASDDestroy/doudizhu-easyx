#ifndef DDZ_GUI_UI_COMMON_H
#define DDZ_GUI_UI_COMMON_H

/* winsock2.h must be included before windows.h and easyx.h */
#include <winsock2.h>
#include <windows.h>
#include <easyx.h>
#include <stdint.h>
#include <wchar.h>
#include "display_monitor.h"

/* Layout rectangle */
typedef struct {
    int x;
    int y;
    int w;
    int h;
} UiRect;

/* Screen modes */
enum UiScreenMode {
    UI_SCREEN_WINDOWED   = 0,
    UI_SCREEN_BORDERLESS = 1,
    UI_SCREEN_FULLSCREEN = 2
};

#define UI_RESOLUTION_COUNT DISPLAY_RESOLUTION_COUNT

/* FPS limit presets */
enum UiFpsLimit {
    UI_FPS_30      = 0,
    UI_FPS_60      = 1,
    UI_FPS_120     = 2,
    UI_FPS_144     = 3,
    UI_FPS_MONITOR = 4
};

#define UI_FPS_LIMIT_COUNT 5

typedef struct {
    int render_w;
    int render_h;
    int display_w;
    int display_h;
    int viewport_x;
    int viewport_y;
    int viewport_w;
    int viewport_h;
    int scaled;
    int monitor_index;
    int monitor_count;
    int monitor_x;
    int monitor_y;
    int   monitor_w;
    int   monitor_h;
    int   monitor_refresh_hz;
    int   monitor_dpi;
    int   ui_scale_user_pct;
    float ui_scale;
    int   ui_scale_clamped;
    int   logical_w;
    int   logical_h;
} UiRenderState;

/* Menu / Settings / Credits palette */
#define UI_COL_BG             RGB(18, 24, 34)
#define UI_COL_PANEL          RGB(28, 37, 52)
#define UI_COL_PANEL_ALT      RGB(36, 47, 66)
#define UI_COL_BORDER         RGB(68, 86, 114)
#define UI_COL_ACCENT         RGB(224, 174, 52)
#define UI_COL_ACCENT_HOVER   RGB(245, 198, 82)
#define UI_COL_PRIMARY_BTN    RGB(38, 134, 98)
#define UI_COL_PRIMARY_HOVER  RGB(52, 162, 120)
#define UI_COL_PRIMARY_PRESS  RGB(28, 104, 76)
#define UI_COL_BTN            RGB(48, 60, 82)
#define UI_COL_BTN_HOVER      RGB(66, 82, 110)
#define UI_COL_BTN_PRESS      RGB(36, 46, 64)
#define UI_COL_DANGER_BTN     RGB(178, 48, 56)
#define UI_COL_DANGER_HOVER   RGB(208, 64, 72)
#define UI_COL_DANGER_PRESS   RGB(142, 34, 42)
#define UI_COL_BTN_DISABLED   RGB(38, 44, 56)
#define UI_COL_TEXT           RGB(240, 244, 250)
#define UI_COL_TEXT_MUTED     RGB(154, 168, 190)
#define UI_COL_TEXT_DARK      RGB(24, 28, 36)
#define UI_COL_DANGER         RGB(214, 66, 74)
#define UI_COL_WARN           RGB(238, 168, 48)
#define UI_COL_SUCCESS        RGB(68, 190, 124)

/* Game table felt palette */
#define UI_COL_TABLE_OUTER    RGB(16, 46, 32)
#define UI_COL_TABLE_FELT     RGB(22, 86, 56)
#define UI_COL_TABLE_RIM      RGB(92, 58, 32)
#define UI_COL_TABLE_LINE     RGB(42, 118, 82)

/* Card palette */
#define UI_COL_CARD_BG        RGB(224, 222, 216)
#define UI_COL_CARD_BORDER    RGB(170, 165, 155)
#define UI_COL_CARD_DIM_BG    RGB(146, 154, 168)
#define UI_COL_CARD_DIM_BDR   RGB(86, 94, 108)
#define UI_COL_CARD_BOMB_BG   RGB(255, 246, 206)
#define UI_COL_CARD_RED       RGB(198, 38, 44)
#define UI_COL_CARD_BLACK     RGB(28, 32, 38)
#define UI_COL_CARD_BACK_OUT  RGB(28, 64, 126)
#define UI_COL_CARD_BACK_IN   RGB(44, 92, 170)

UiRect ui_rect_make(int x, int y, int w, int h);
int    ui_rect_contains(const UiRect* r, int px, int py);

void   ui_utf8_to_wide(const char* src, wchar_t* dst, int cap);
void   ui_wide_to_utf8(const wchar_t* src, char* dst, int cap);

/* Global DP -> PX scaling helpers */
void   ui_dp_set_scale(float scale);
float  ui_dp_get_scale(void);
int    ui_dp(int dp);
int    ui_dp_min1(int dp);
float  ui_dp_f(float dp);
int    ui_px_to_dp(int px);

void   ui_apply_ui_scale(int user_scale_pct);
int    ui_refresh_monitor_dpi(int user_scale_pct);

/* height / font_h / radius are in DP; UiRect r is in render PX */
void   ui_set_font(int height_dp, int bold);
void   ui_draw_text_rect(const UiRect* r, const wchar_t* text,
                         COLORREF color, int font_h_dp, int bold, UINT align);

void   ui_draw_panel_box(const UiRect* r, COLORREF fill, COLORREF border, int radius_dp);
void   ui_draw_dim_overlay(int alpha);

int            ui_resolution_count(void);
void           ui_resolution_get(int idx, int* out_w, int* out_h);
const wchar_t* ui_resolution_label(int idx);
const wchar_t* ui_resolution_aspect(int idx);

void           ui_apply_screen_mode(int mode, int render_w, int render_h,
                                    int monitor_idx, const char* monitor_device,
                                    int* out_w, int* out_h);
void           ui_render_get_state(UiRenderState* out);
void           ui_render_begin_frame(void);
void           ui_render_end_frame(void);
void           ui_render_map_message(ExMessage* msg);
void           ui_render_shutdown(void);

double         ui_time_now_ms(void);

int            ui_fps_limit_count(void);
const wchar_t* ui_fps_limit_label(int idx);
int            ui_fps_resolve_target_hz(int fps_limit_idx, int monitor_refresh_hz);

void           ui_frame_set_fps_limit(int fps_limit_idx);
int            ui_frame_get_target_hz(void);
void           ui_frame_begin(void);
void           ui_frame_wait_next(void);
void           ui_frame_shutdown(void);

#endif /* DDZ_GUI_UI_COMMON_H */
