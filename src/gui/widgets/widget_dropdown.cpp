#include "widget_dropdown.h"

#include <wchar.h>

static UiRect dropdown_box_rect(const WidgetDropdown* d)
{
    int top_off = (d->label[0] != L'\0') ? 22 : 0;
    int h = d->rect.h - top_off;
    if (h < 28) h = 28;
    return ui_rect_make(d->rect.x, d->rect.y + top_off, d->rect.w, h);
}

static UiRect dropdown_popup_rect(const WidgetDropdown* d)
{
    UiRect box = dropdown_box_rect(d);
    UiRenderState rs;
    int item_h = 30;
    int pop_h = d->option_count * item_h;
    int pop_y = box.y + box.h + 2;
    int limit_h;

    ui_render_get_state(&rs);
    limit_h = (rs.render_h > 0) ? rs.render_h : getheight();
    if (limit_h > 0 && pop_y + pop_h > limit_h - 8 && box.y - 2 - pop_h >= 8) {
        pop_y = box.y - 2 - pop_h;
    }

    return ui_rect_make(box.x, pop_y, box.w, pop_h);
}

void widget_dropdown_init(WidgetDropdown* d, UiRect rect, const wchar_t* label,
                          const wchar_t* const* options, int option_count, int selected)
{
    int i;
    if (!d) return;
    d->rect = rect;
    if (label) {
        wcsncpy(d->label, label, 63);
        d->label[63] = L'\0';
    } else {
        d->label[0] = L'\0';
    }
    if (option_count < 0) option_count = 0;
    if (option_count > WIDGET_DROPDOWN_MAX_OPTS) option_count = WIDGET_DROPDOWN_MAX_OPTS;
    d->option_count = option_count;
    for (i = 0; i < option_count; ++i) {
        d->options[i] = options[i];
    }
    if (selected < 0 || selected >= option_count) selected = 0;
    d->selected = selected;
    d->expanded = 0;
    d->hovered = 0;
    d->hover_idx = -1;
    d->enabled = 1;
}

int widget_dropdown_handle(WidgetDropdown* d, const ExMessage* msg)
{
    UiRect box;
    UiRect pop;
    int item_h = 30;

    if (!d || !msg || !d->enabled) {
        if (d) {
            d->expanded = 0;
            d->hovered = 0;
            d->hover_idx = -1;
        }
        return 0;
    }

    box = dropdown_box_rect(d);
    pop = dropdown_popup_rect(d);

    if (msg->message == WM_MOUSEMOVE) {
        d->hovered = ui_rect_contains(&box, msg->x, msg->y);
        if (d->expanded && ui_rect_contains(&pop, msg->x, msg->y)) {
            int idx = (msg->y - pop.y) / item_h;
            if (idx >= 0 && idx < d->option_count) d->hover_idx = idx;
            else d->hover_idx = -1;
        } else {
            d->hover_idx = -1;
        }
        return 0;
    }

    if (msg->message == WM_LBUTTONDOWN) {
        if (d->expanded) {
            if (ui_rect_contains(&pop, msg->x, msg->y)) {
                int idx = (msg->y - pop.y) / item_h;
                d->expanded = 0;
                d->hover_idx = -1;
                if (idx >= 0 && idx < d->option_count && idx != d->selected) {
                    d->selected = idx;
                    return 1;
                }
                return 2;
            }
            if (ui_rect_contains(&box, msg->x, msg->y)) {
                d->expanded = 0;
                return 2;
            }
            d->expanded = 0;
            return 0;
        } else {
            if (ui_rect_contains(&box, msg->x, msg->y)) {
                d->expanded = 1;
                d->hover_idx = d->selected;
                return 2;
            }
        }
    }

    return 0;
}

void widget_dropdown_draw_base(const WidgetDropdown* d)
{
    UiRect box;
    UiRect text_r;
    const wchar_t* cur_text = L"";
    POINT arrow[3];

    if (!d) return;

    if (d->label[0] != L'\0') {
        UiRect lbl_r = ui_rect_make(d->rect.x + 2, d->rect.y, d->rect.w, 20);
        ui_draw_text_rect(&lbl_r, d->label,
                          d->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                          16, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    box = dropdown_box_rect(d);
    ui_draw_panel_box(&box,
                      d->hovered || d->expanded ? UI_COL_BTN_HOVER : UI_COL_BTN,
                      d->expanded ? UI_COL_ACCENT : (d->hovered ? UI_COL_ACCENT : UI_COL_BORDER),
                      6);

    if (d->selected >= 0 && d->selected < d->option_count && d->options[d->selected]) {
        cur_text = d->options[d->selected];
    }
    text_r = ui_rect_make(box.x + 10, box.y, box.w - 34, box.h);
    ui_draw_text_rect(&text_r, cur_text, UI_COL_TEXT,
                      17, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Dropdown indicator triangle */
    {
        int cx = box.x + box.w - 16;
        int cy = box.y + box.h / 2;
        if (d->expanded) {
            arrow[0].x = cx - 5; arrow[0].y = cy + 3;
            arrow[1].x = cx + 5; arrow[1].y = cy + 3;
            arrow[2].x = cx;     arrow[2].y = cy - 3;
        } else {
            arrow[0].x = cx - 5; arrow[0].y = cy - 3;
            arrow[1].x = cx + 5; arrow[1].y = cy - 3;
            arrow[2].x = cx;     arrow[2].y = cy + 3;
        }
        setfillcolor(UI_COL_ACCENT);
        solidpolygon(arrow, 3);
    }
}

void widget_dropdown_draw_popup(const WidgetDropdown* d)
{
    UiRect pop;
    int i;
    int item_h = 30;

    if (!d || !d->expanded || d->option_count <= 0) return;

    pop = dropdown_popup_rect(d);
    ui_draw_panel_box(&pop, RGB(34, 44, 62), UI_COL_ACCENT, 6);

    for (i = 0; i < d->option_count; ++i) {
        UiRect item_r = ui_rect_make(pop.x + 2, pop.y + i * item_h + 1,
                                     pop.w - 4, item_h - 2);
        UiRect txt_r = ui_rect_make(item_r.x + 8, item_r.y, item_r.w - 16, item_r.h);
        if (i == d->hover_idx) {
            setfillcolor(UI_COL_BTN_HOVER);
            solidroundrect(item_r.x, item_r.y, item_r.x + item_r.w, item_r.y + item_r.h, 4, 4);
        } else if (i == d->selected) {
            setfillcolor(RGB(40, 82, 72));
            solidroundrect(item_r.x, item_r.y, item_r.x + item_r.w, item_r.y + item_r.h, 4, 4);
        }
        ui_draw_text_rect(&txt_r, d->options[i] ? d->options[i] : L"",
                          (i == d->selected) ? UI_COL_ACCENT : UI_COL_TEXT,
                          16, (i == d->selected) ? 1 : 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}
