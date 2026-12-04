#include "widget_timer.h"

#include <stdio.h>
#include <wchar.h>

#define TIMER_GLOW_RAD_SCALE 2.4f
#define TIMER_GLOW_RAD_MIN   48.0f

static void timer_circle_geom(const WidgetTimer* t, int* out_cx, int* out_cy, int* out_r)
{
    int min_r = ui_dp(16);
    int r = (t->rect.w < t->rect.h ? t->rect.w : t->rect.h) / 2;
    if (r < min_r) r = min_r;
    *out_cx = t->rect.x + t->rect.w / 2;
    *out_cy = t->rect.y + t->rect.h / 2;
    *out_r = r;
}

void widget_timer_init(WidgetTimer* t, UiRect rect)
{
    if (!t) return;
    t->rect = rect;
    t->seconds_left = 0;
    t->active = 0;
    t->last_tick = 0;
    widget_hover_reset(&t->hover);
}

void widget_timer_start(WidgetTimer* t, int seconds)
{
    if (!t) return;
    t->seconds_left = (seconds > 0) ? seconds : 0;
    t->active = 1;
    t->last_tick = GetTickCount();
}

void widget_timer_stop(WidgetTimer* t)
{
    if (!t) return;
    t->active = 0;
    widget_hover_reset(&t->hover);
}

void widget_timer_tick(WidgetTimer* t)
{
    DWORD now;
    DWORD elapsed;
    if (!t || !t->active || t->seconds_left <= 0) return;

    now = GetTickCount();
    elapsed = now - t->last_tick;
    if (elapsed >= 1000) {
        int dec = (int)(elapsed / 1000);
        t->last_tick += (DWORD)(dec * 1000);
        t->seconds_left -= dec;
        if (t->seconds_left < 0) t->seconds_left = 0;
    }
}

void widget_timer_handle(WidgetTimer* t, const ExMessage* msg)
{
    int cx, cy, r;
    int dx, dy;
    int inside;

    if (!t || !msg || !t->active) {
        if (t) {
            widget_hover_reset(&t->hover);
        }
        return;
    }
    if (msg->message != WM_MOUSEMOVE &&
        msg->message != WM_LBUTTONDOWN &&
        msg->message != WM_LBUTTONUP) {
        return;
    }

    timer_circle_geom(t, &cx, &cy, &r);
    dx = msg->x - cx;
    dy = msg->y - cy;
    inside = (dx * dx + dy * dy <= r * r) ? 1 : 0;
    if (inside) {
        widget_hover_set_pos(&t->hover, msg->x, msg->y);
    }
    widget_hover_set(&t->hover, inside);
}

void widget_timer_draw(const WidgetTimer* t)
{
    wchar_t buf[16];
    int cx, cy, r;
    COLORREF fill_col;
    COLORREF bdr_col;
    COLORREF txt_col;
    float glow_t;

    if (!t || !t->active) return;

    timer_circle_geom(t, &cx, &cy, &r);

    if (t->seconds_left <= 5) {
        fill_col = RGB(145, 32, 42);
        bdr_col = RGB(255, 110, 110);
        txt_col = RGB(255, 240, 220);
    } else {
        fill_col = RGB(28, 46, 62);
        bdr_col = UI_COL_ACCENT;
        txt_col = UI_COL_ACCENT_HOVER;
    }

    setfillcolor(fill_col);
    setlinecolor(bdr_col);
    setlinestyle(PS_SOLID, ui_dp_min1(2));
    fillcircle(cx, cy, r);

    glow_t = widget_hover_eval(&t->hover, t->active, ui_time_now_ms());
    if (t->hover.has_hover_pos && glow_t > 0.001f) {
        UiRect circ_r = ui_rect_make(cx - r, cy - r, r * 2, r * 2);
        WidgetGlowParams gp;
        float rad = (float)r * TIMER_GLOW_RAD_SCALE;
        float min_rad = ui_dp_f(TIMER_GLOW_RAD_MIN);
        float max_rad = ui_dp_f(WIDGET_GLOW_RAD_MAX);
        if (rad < min_rad) rad = min_rad;
        if (rad > max_rad) rad = max_rad;

        widget_glow_params_init(&gp, glow_t * WIDGET_GLOW_ALPHA_DEFAULT);
        gp.corner_r = r;
        gp.inclusive_end = 1;
        gp.radius = rad;
        gp.match_count = 1;
        gp.match_cols[0] = fill_col;
        widget_glow_apply_rect(&circ_r, t->hover.hover_x, t->hover.hover_y, &gp);
    }

    swprintf(buf, 16, L"%d", t->seconds_left);
    ui_draw_text_rect(&t->rect, buf, txt_col,
                      (ui_px_to_dp(r * 2) >= 44) ? 20 : 17, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
