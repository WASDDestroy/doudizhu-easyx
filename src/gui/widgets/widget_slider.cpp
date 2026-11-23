#include "widget_slider.h"

#include <stdio.h>
#include <wchar.h>

static void slider_track_bounds(const WidgetSlider* s, int* out_x0, int* out_x1, int* out_y)
{
    int pad = 10;
    *out_x0 = s->rect.x + pad;
    *out_x1 = s->rect.x + s->rect.w - pad;
    *out_y = s->rect.y + s->rect.h - 14;
}

static int slider_update_from_x(WidgetSlider* s, int px)
{
    int x0, x1, ty;
    int span, rel, new_val;
    int old_val = s->value;

    slider_track_bounds(s, &x0, &x1, &ty);
    span = x1 - x0;
    if (span <= 0) return 0;

    rel = px - x0;
    if (rel < 0) rel = 0;
    if (rel > span) rel = span;

    new_val = s->min_val + (rel * (s->max_val - s->min_val) + span / 2) / span;
    if (new_val < s->min_val) new_val = s->min_val;
    if (new_val > s->max_val) new_val = s->max_val;
    s->value = new_val;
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
    if (value < s->min_val) value = s->min_val;
    if (value > s->max_val) value = s->max_val;
    s->value = value;
    s->dragging = 0;
    s->enabled = 1;
}

int widget_slider_handle(WidgetSlider* s, const ExMessage* msg)
{
    int x0, x1, ty;
    UiRect hit_rect;

    if (!s || !msg || !s->enabled) {
        if (s) s->dragging = 0;
        return 0;
    }

    slider_track_bounds(s, &x0, &x1, &ty);
    hit_rect = ui_rect_make(x0 - 10, ty - 14, (x1 - x0) + 20, 28);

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
    wchar_t val_buf[32];
    UiRect lbl_rect, val_rect;

    if (!s) return;

    lbl_rect = ui_rect_make(s->rect.x + 2, s->rect.y, s->rect.w - 60, 22);
    val_rect = ui_rect_make(s->rect.x + s->rect.w - 58, s->rect.y, 54, 22);
    swprintf(val_buf, 32, L"%d", s->value);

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
    setlinestyle(PS_SOLID, 1);
    fillroundrect(x0, ty - 4, x1, ty + 4, 4, 4);

    /* Filled progress */
    if (knob_x > x0 + 2) {
        setfillcolor(s->enabled ? UI_COL_PRIMARY_BTN : RGB(80, 90, 105));
        solidroundrect(x0, ty - 4, knob_x, ty + 4, 4, 4);
    }

    /* Thumb */
    setfillcolor(s->dragging ? UI_COL_ACCENT_HOVER : UI_COL_ACCENT);
    setlinecolor(RGB(255, 255, 255));
    setlinestyle(PS_SOLID, 2);
    fillcircle(knob_x, ty, 8);
}
