#include "widget_button.h"

#include <wchar.h>

void widget_button_init(WidgetButton* b, UiRect rect, const wchar_t* label, int primary)
{
    if (!b) return;
    b->rect = rect;
    b->enabled = 1;
    b->visible = 1;
    b->hovered = 0;
    b->pressed = 0;
    b->primary = primary;
    widget_button_set_label(b, label);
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
            b->hovered = 0;
            b->pressed = 0;
        }
        return 0;
    }

    inside = ui_rect_contains(&b->rect, msg->x, msg->y);

    if (msg->message == WM_MOUSEMOVE) {
        b->hovered = inside;
        if (!inside && !msg->lbutton) b->pressed = 0;
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            b->pressed = 1;
            b->hovered = 1;
        }
    } else if (msg->message == WM_LBUTTONUP) {
        int was_pressed = b->pressed;
        b->pressed = 0;
        b->hovered = inside;
        if (was_pressed && inside) {
            return 1;
        }
    }
    return 0;
}

void widget_button_draw(const WidgetButton* b)
{
    COLORREF fill;
    COLORREF border;
    COLORREF text_col;
    int font_h;

    if (!b || !b->visible) return;

    if (!b->enabled) {
        fill = UI_COL_BTN_DISABLED;
        border = RGB(52, 60, 74);
        text_col = RGB(112, 122, 138);
    } else if (b->primary) {
        if (b->pressed) fill = UI_COL_PRIMARY_PRESS;
        else if (b->hovered) fill = UI_COL_PRIMARY_HOVER;
        else fill = UI_COL_PRIMARY_BTN;
        border = b->hovered ? RGB(92, 206, 160) : RGB(56, 160, 122);
        text_col = UI_COL_TEXT;
    } else {
        if (b->pressed) fill = UI_COL_BTN_PRESS;
        else if (b->hovered) fill = UI_COL_BTN_HOVER;
        else fill = UI_COL_BTN;
        border = b->hovered ? UI_COL_ACCENT : UI_COL_BORDER;
        text_col = UI_COL_TEXT;
    }

    ui_draw_panel_box(&b->rect, fill, border, WIDGET_RADIUS);

    font_h = (b->rect.h >= 44) ? 20 : 17;
    ui_draw_text_rect(&b->rect, b->label, text_col, font_h, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
