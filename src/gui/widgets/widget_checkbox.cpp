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
    c->hovered = 0;
    c->enabled = 1;
}

int widget_checkbox_handle(WidgetCheckbox* c, const ExMessage* msg)
{
    int inside;
    if (!c || !msg || !c->enabled) {
        if (c) c->hovered = 0;
        return 0;
    }

    inside = ui_rect_contains(&c->rect, msg->x, msg->y);
    if (msg->message == WM_MOUSEMOVE) {
        c->hovered = inside;
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            c->checked = !c->checked;
            return 1;
        }
    }
    return 0;
}

void widget_checkbox_draw(const WidgetCheckbox* c)
{
    int box_sz = 22;
    int bx, by;
    UiRect box_r, text_r;
    COLORREF fill, border;

    if (!c) return;

    bx = c->rect.x + 4;
    by = c->rect.y + (c->rect.h - box_sz) / 2;
    box_r = ui_rect_make(bx, by, box_sz, box_sz);

    if (c->checked) {
        fill = UI_COL_PRIMARY_BTN;
        border = c->hovered ? UI_COL_ACCENT : RGB(76, 188, 144);
    } else {
        fill = RGB(40, 50, 68);
        border = c->hovered ? UI_COL_ACCENT : UI_COL_BORDER;
    }
    ui_draw_panel_box(&box_r, fill, border, 5);

    if (c->checked) {
        setlinecolor(UI_COL_TEXT);
        setlinestyle(PS_SOLID, 3);
        line(bx + 5, by + 11, bx + 9, by + 16);
        line(bx + 9, by + 16, bx + 17, by + 6);
    }

    text_r = ui_rect_make(bx + box_sz + 12, c->rect.y,
                          c->rect.w - (box_sz + 16), c->rect.h);
    ui_draw_text_rect(&text_r, c->label,
                      c->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      18, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}
