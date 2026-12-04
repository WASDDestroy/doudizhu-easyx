#include "widget_button.h"

#include <wchar.h>

void widget_button_init(WidgetButton* b, UiRect rect, const wchar_t* label, int primary)
{
    if (!b) return;
    b->rect = rect;
    b->enabled = 1;
    b->visible = 1;
    b->pressed = 0;
    b->primary = primary;
    widget_hover_reset(&b->hover);
    widget_button_set_label(b, label);
}

void widget_button_set_style(WidgetButton* b, int style)
{
    if (!b) return;
    b->primary = style;
}

void widget_button_set_label(WidgetButton* b, const wchar_t* label)
{
    if (!b) return;
    if (label) {
        wcsncpy(b->label, label, 63);
        b->label[63] = L'\0';
    } else {
        b->label[0] = L'\0';
    }
}

int widget_button_handle(WidgetButton* b, const ExMessage* msg)
{
    int inside;
    if (!b || !msg || !b->visible || !b->enabled) {
        if (b) {
            b->pressed = 0;
            widget_hover_reset(&b->hover);
        }
        return 0;
    }

    inside = ui_rect_contains(&b->rect, msg->x, msg->y);

    if (msg->message == WM_MOUSEMOVE) {
        if (inside) {
            widget_hover_set_pos(&b->hover, msg->x, msg->y);
        }
        widget_hover_set(&b->hover, inside);
        if (!inside && !msg->lbutton) b->pressed = 0;
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            b->pressed = 1;
            widget_hover_set_pos(&b->hover, msg->x, msg->y);
            widget_hover_set(&b->hover, 1);
        }
    } else if (msg->message == WM_LBUTTONUP) {
        int was_pressed = b->pressed;
        b->pressed = 0;
        if (inside) {
            widget_hover_set_pos(&b->hover, msg->x, msg->y);
        }
        widget_hover_set(&b->hover, inside);
        if (was_pressed && inside) {
            return 1;
        }
    }
    return 0;
}

void widget_button_draw(const WidgetButton* b)
{
    COLORREF fill;
    COLORREF text_col;
    UiRect draw_r;
    float glow_alpha;
    int font_h;

    if (!b || !b->visible) return;

    if (!widget_anim_get_enabled()) {
        int rect_h_dp = ui_px_to_dp(b->rect.h);
        draw_r = b->rect;
        glow_alpha = 0.0f;
        font_h = (rect_h_dp >= 44) ? 20 : 17;

        if (!b->enabled) {
            fill = UI_COL_BTN_DISABLED;
            text_col = RGB(112, 122, 138);
        } else if (b->primary == WIDGET_BTN_STYLE_DANGER) {
            if (b->pressed) fill = UI_COL_DANGER_PRESS;
            else if (b->hover.hovered) fill = UI_COL_DANGER_HOVER;
            else fill = UI_COL_DANGER_BTN;
            text_col = UI_COL_TEXT;
        } else if (b->primary) {
            if (b->pressed) fill = UI_COL_PRIMARY_PRESS;
            else if (b->hover.hovered) fill = UI_COL_PRIMARY_HOVER;
            else fill = UI_COL_PRIMARY_BTN;
            text_col = UI_COL_TEXT;
        } else {
            if (b->pressed) fill = UI_COL_BTN_PRESS;
            else if (b->hover.hovered) fill = UI_COL_BTN_HOVER;
            else fill = UI_COL_BTN;
            text_col = UI_COL_TEXT;
        }

        widget_glow_fill_rect(&draw_r, fill, 0, 0, glow_alpha);
        ui_draw_text_rect(&draw_r, b->label, text_col, font_h, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    {
        float hover_t;
        float scale_t;
        float max_gx, max_gy;
        int gx, gy;

        float min_gx = ui_dp_f(3.0f);
        float max_gx_cap = ui_dp_f(6.0f);
        float min_gy = ui_dp_f(2.0f);
        float max_gy_cap = ui_dp_f(3.0f);
        int rect_h_dp = ui_px_to_dp(b->rect.h);

        hover_t = widget_hover_eval(&b->hover, b->enabled && b->visible, ui_time_now_ms());
        scale_t = (b->enabled && b->pressed) ? (hover_t * 0.35f) : hover_t;

        max_gx = (float)b->rect.w * 0.020f;
        if (max_gx < min_gx) max_gx = min_gx;
        if (max_gx > max_gx_cap) max_gx = max_gx_cap;

        max_gy = (float)b->rect.h * 0.060f;
        if (max_gy < min_gy) max_gy = min_gy;
        if (max_gy > max_gy_cap) max_gy = max_gy_cap;

        gx = (int)(max_gx * scale_t + 0.5f);
        gy = (int)(max_gy * scale_t + 0.5f);
        draw_r = ui_rect_make(b->rect.x - gx, b->rect.y - gy,
                              b->rect.w + gx * 2, b->rect.h + gy * 2);

        if (!b->enabled) {
            fill = UI_COL_BTN_DISABLED;
            text_col = RGB(112, 122, 138);
        } else if (b->primary == WIDGET_BTN_STYLE_DANGER) {
            fill = b->pressed ? UI_COL_DANGER_PRESS
                              : widget_color_lerp(UI_COL_DANGER_BTN, UI_COL_DANGER_HOVER, hover_t);
            text_col = UI_COL_TEXT;
        } else if (b->primary) {
            fill = b->pressed ? UI_COL_PRIMARY_PRESS
                              : widget_color_lerp(UI_COL_PRIMARY_BTN, UI_COL_PRIMARY_HOVER, hover_t);
            text_col = UI_COL_TEXT;
        } else {
            fill = b->pressed ? UI_COL_BTN_PRESS
                              : widget_color_lerp(UI_COL_BTN, UI_COL_BTN_HOVER, hover_t);
            text_col = UI_COL_TEXT;
        }

        if (b->enabled && b->hover.has_hover_pos && hover_t > 0.001f) {
            float peak = b->pressed ? WIDGET_GLOW_ALPHA_PRESSED
                                    : ((b->primary != WIDGET_BTN_STYLE_NEUTRAL)
                                           ? WIDGET_GLOW_ALPHA_PRIMARY
                                           : WIDGET_GLOW_ALPHA_DEFAULT);
            glow_alpha = peak * hover_t;
        } else {
            glow_alpha = 0.0f;
        }

        widget_glow_fill_rect(&draw_r, fill, b->hover.hover_x, b->hover.hover_y, glow_alpha);

        font_h = ((rect_h_dp >= 44) ? 20 : 17) + ((scale_t > 0.5f) ? 1 : 0);
        ui_draw_text_rect(&draw_r, b->label, text_col, font_h, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}
