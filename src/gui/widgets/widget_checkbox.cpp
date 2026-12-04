#include "widget_checkbox.h"

#include <wchar.h>

void widget_checkbox_init(WidgetCheckbox* c, UiRect rect, const wchar_t* label, int checked)
{
    if (!c) return;
    c->rect = rect;
    if (label) {
        wcsncpy(c->label, label, 63);
        c->label[63] = L'\0';
    } else {
        c->label[0] = L'\0';
    }
    c->checked = checked ? 1 : 0;
    c->enabled = 1;
    widget_hover_reset(&c->hover);
}

int widget_checkbox_handle(WidgetCheckbox* c, const ExMessage* msg)
{
    int inside;
    if (!c || !msg || !c->enabled) {
        if (c) {
            widget_hover_reset(&c->hover);
        }
        return 0;
    }

    inside = ui_rect_contains(&c->rect, msg->x, msg->y);
    if (msg->message == WM_MOUSEMOVE) {
        if (inside) {
            widget_hover_set_pos(&c->hover, msg->x, msg->y);
        }
        widget_hover_set(&c->hover, inside);
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            widget_hover_set_pos(&c->hover, msg->x, msg->y);
            widget_hover_set(&c->hover, 1);
            c->checked = !c->checked;
            return 1;
        }
    }
    return 0;
}

void widget_checkbox_draw(const WidgetCheckbox* c)
{
    int box_sz = ui_dp(22);
    int left_pad = ui_dp(4);
    int text_gap = ui_dp(12);
    int bx, by;
    UiRect box_r, text_r;
    COLORREF fill, border;
    float glow_t;

    if (!c) return;

    if (box_sz < 12) box_sz = 12;
    bx = c->rect.x + left_pad;
    by = c->rect.y + (c->rect.h - box_sz) / 2;
    box_r = ui_rect_make(bx, by, box_sz, box_sz);

    if (c->checked) {
        fill = UI_COL_PRIMARY_BTN;
        border = RGB(76, 188, 144);
    } else {
        fill = RGB(40, 50, 68);
        border = UI_COL_BORDER;
    }
    ui_draw_panel_box(&box_r, fill, border, 5);

    glow_t = widget_hover_eval(&c->hover, c->enabled, ui_time_now_ms());
    if (c->hover.has_hover_pos && glow_t > 0.001f) {
        WidgetGlowParams gp;
        widget_glow_params_init(&gp, glow_t * WIDGET_GLOW_ALPHA_DEFAULT);
        gp.corner_r = ui_dp(6);
        gp.inclusive_end = 0;
        gp.match_count = 0;
        widget_glow_apply_rect(&c->rect, c->hover.hover_x, c->hover.hover_y, &gp);
    }

    if (c->checked) {
        setlinecolor(UI_COL_TEXT);
        setlinestyle(PS_SOLID, ui_dp_min1(3));
        line(bx + ui_dp(5), by + ui_dp(11), bx + ui_dp(9), by + ui_dp(16));
        line(bx + ui_dp(9), by + ui_dp(16), bx + ui_dp(17), by + ui_dp(6));
    }

    text_r = ui_rect_make(bx + box_sz + text_gap, c->rect.y,
                          c->rect.w - (left_pad + box_sz + text_gap), c->rect.h);
    ui_draw_text_rect(&text_r, c->label,
                      c->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      18, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}
