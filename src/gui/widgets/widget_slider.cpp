#include "widget_slider.h"

#include <stdio.h>
#include <wchar.h>

static void slider_track_bounds(const WidgetSlider* s, int* out_x0, int* out_x1, int* out_y)
{
    int pad = ui_dp(10);
    *out_x0 = s->rect.x + pad;
    *out_x1 = s->rect.x + s->rect.w - pad;
    *out_y = s->rect.y + s->rect.h - ui_dp(14);
}

static int slider_snap_value(const WidgetSlider* s, int raw_val)
{
    int step = (s->step > 1) ? s->step : 1;
    int offset;
    int snapped;
    if (raw_val <= s->min_val) return s->min_val;
    if (raw_val >= s->max_val) return s->max_val;
    offset = raw_val - s->min_val;
    snapped = s->min_val + ((offset + step / 2) / step) * step;
    if (snapped < s->min_val) snapped = s->min_val;
    if (snapped > s->max_val) snapped = s->max_val;
    return snapped;
}

static int slider_update_from_x(WidgetSlider* s, int px)
{
    int x0, x1, ty;
    int span, rel, raw_val;
    int old_val = s->value;

    slider_track_bounds(s, &x0, &x1, &ty);
    span = x1 - x0;
    if (span <= 0) return 0;

    rel = px - x0;
    if (rel < 0) rel = 0;
    if (rel > span) rel = span;

    raw_val = s->min_val + (rel * (s->max_val - s->min_val) + span / 2) / span;
    s->value = slider_snap_value(s, raw_val);
    return (s->value != old_val) ? 1 : 0;
}

void widget_slider_init(WidgetSlider* s, UiRect rect, const wchar_t* label,
                        int min_val, int max_val, int value)
{
    if (!s) return;
    s->rect = rect;
    if (label) {
        wcsncpy(s->label, label, 63);
        s->label[63] = L'\0';
    } else {
        s->label[0] = L'\0';
    }
    s->min_val = min_val;
    s->max_val = (max_val > min_val) ? max_val : min_val + 1;
    s->step = 1;
    s->suffix[0] = L'\0';
    s->value = slider_snap_value(s, value);
    s->dragging = 0;
    s->enabled = 1;
}

void widget_slider_set_step(WidgetSlider* s, int step)
{
    if (!s) return;
    s->step = (step > 1) ? step : 1;
    s->value = slider_snap_value(s, s->value);
}

void widget_slider_set_suffix(WidgetSlider* s, const wchar_t* suffix)
{
    if (!s) return;
    if (suffix) {
        wcsncpy(s->suffix, suffix, 7);
        s->suffix[7] = L'\0';
    } else {
        s->suffix[0] = L'\0';
    }
}

int widget_slider_handle(WidgetSlider* s, const ExMessage* msg)
{
    int x0, x1, ty;
    int hit_pad = ui_dp(10);
    int hit_half_h = ui_dp(14);
    UiRect hit_rect;

    if (!s || !msg || !s->enabled) {
        if (s) s->dragging = 0;
        return 0;
    }

    slider_track_bounds(s, &x0, &x1, &ty);
    hit_rect = ui_rect_make(x0 - hit_pad, ty - hit_half_h,
                            (x1 - x0) + hit_pad * 2, hit_half_h * 2);

    if (msg->message == WM_LBUTTONDOWN) {
        if (ui_rect_contains(&hit_rect, msg->x, msg->y)) {
            s->dragging = 1;
            return slider_update_from_x(s, msg->x);
        }
    } else if (msg->message == WM_MOUSEMOVE) {
        if (s->dragging) {
            if (msg->lbutton) {
                return slider_update_from_x(s, msg->x);
            } else {
                s->dragging = 0;
            }
        }
    } else if (msg->message == WM_LBUTTONUP) {
        if (s->dragging) {
            int chg = slider_update_from_x(s, msg->x);
            s->dragging = 0;
            return chg;
        }
    }
    return 0;
}

void widget_slider_draw(const WidgetSlider* s)
{
    int x0, x1, ty;
    int span, knob_x;
    int val_w = ui_dp(64);
    int lbl_h = ui_dp(22);
    int track_half_h = ui_dp_min1(4);
    int track_r = ui_dp_min1(4);
    int knob_r = ui_dp_min1(8);
    wchar_t val_buf[32];
    UiRect lbl_rect, val_rect;

    if (!s) return;

    lbl_rect = ui_rect_make(s->rect.x + ui_dp(2), s->rect.y,
                            s->rect.w - val_w - ui_dp(4), lbl_h);
    val_rect = ui_rect_make(s->rect.x + s->rect.w - val_w, s->rect.y,
                            val_w - ui_dp(4), lbl_h);
    swprintf(val_buf, 32, L"%d%ls", s->value, s->suffix);

    ui_draw_text_rect(&lbl_rect, s->label,
                      s->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      17, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui_draw_text_rect(&val_rect, val_buf, UI_COL_ACCENT,
                      17, 1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    slider_track_bounds(s, &x0, &x1, &ty);
    span = x1 - x0;
    if (span <= 0) span = 1;
    knob_x = x0 + ((s->value - s->min_val) * span) / (s->max_val - s->min_val);

    /* Track background */
    setfillcolor(RGB(44, 56, 76));
    setlinecolor(UI_COL_BORDER);
    setlinestyle(PS_SOLID, ui_dp_min1(1));
    fillroundrect(x0, ty - track_half_h, x1, ty + track_half_h, track_r, track_r);

    /* Filled progress */
    if (knob_x > x0 + ui_dp_min1(2)) {
        setfillcolor(s->enabled ? UI_COL_PRIMARY_BTN : RGB(80, 90, 105));
        solidroundrect(x0, ty - track_half_h, knob_x, ty + track_half_h, track_r, track_r);
    }

    /* Thumb */
    setfillcolor(s->dragging ? UI_COL_ACCENT_HOVER : UI_COL_ACCENT);
    setlinecolor(RGB(255, 255, 255));
    setlinestyle(PS_SOLID, ui_dp_min1(2));
    fillcircle(knob_x, ty, knob_r);
}
