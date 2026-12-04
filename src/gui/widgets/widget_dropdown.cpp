#include "widget_dropdown.h"

#include <wchar.h>

static void dropdown_reset_popup_hover(WidgetDropdown* d)
{
    int i;
    if (!d) return;
    d->hover_idx = -1;
    for (i = 0; i < WIDGET_DROPDOWN_MAX_OPTS; ++i) {
        widget_hover_reset(&d->item_hover[i]);
    }
}

static void dropdown_set_hover_idx(WidgetDropdown* d, int new_idx, int mx, int my)
{
    int old_idx;
    if (!d) return;
    if (new_idx < 0 || new_idx >= d->option_count) new_idx = -1;

    if (new_idx >= 0) {
        widget_hover_set_pos(&d->item_hover[new_idx], mx, my);
    }
    if (d->hover_idx == new_idx) return;

    old_idx = d->hover_idx;
    if (old_idx >= 0 && old_idx < WIDGET_DROPDOWN_MAX_OPTS) {
        widget_hover_set(&d->item_hover[old_idx], 0);
    }
    if (new_idx >= 0) {
        widget_hover_set(&d->item_hover[new_idx], 1);
    }
    d->hover_idx = new_idx;
}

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
    d->enabled = 1;
    widget_hover_reset(&d->hover);
    dropdown_reset_popup_hover(d);
}

int widget_dropdown_handle(WidgetDropdown* d, const ExMessage* msg)
{
    UiRect box;
    UiRect pop;
    int item_h = 30;

    if (!d || !msg || !d->enabled) {
        if (d) {
            d->expanded = 0;
            widget_hover_reset(&d->hover);
            dropdown_reset_popup_hover(d);
        }
        return 0;
    }

    box = dropdown_box_rect(d);
    pop = dropdown_popup_rect(d);

    if (msg->message == WM_MOUSEMOVE) {
        int in_box = ui_rect_contains(&box, msg->x, msg->y);
        if (in_box) {
            widget_hover_set_pos(&d->hover, msg->x, msg->y);
        }
        widget_hover_set(&d->hover, in_box);
        if (d->expanded && ui_rect_contains(&pop, msg->x, msg->y)) {
            int idx = (msg->y - pop.y) / item_h;
            dropdown_set_hover_idx(d, idx, msg->x, msg->y);
        } else {
            dropdown_set_hover_idx(d, -1, msg->x, msg->y);
        }
        return 0;
    }

    if (msg->message == WM_LBUTTONDOWN) {
        if (d->expanded) {
            if (ui_rect_contains(&pop, msg->x, msg->y)) {
                int idx = (msg->y - pop.y) / item_h;
                d->expanded = 0;
                dropdown_reset_popup_hover(d);
                if (idx >= 0 && idx < d->option_count && idx != d->selected) {
                    d->selected = idx;
                    return 1;
                }
                return 2;
            }
            if (ui_rect_contains(&box, msg->x, msg->y)) {
                d->expanded = 0;
                dropdown_reset_popup_hover(d);
                widget_hover_set_pos(&d->hover, msg->x, msg->y);
                widget_hover_set(&d->hover, 1);
                return 2;
            }
            d->expanded = 0;
            dropdown_reset_popup_hover(d);
            widget_hover_set(&d->hover, 0);
            return 0;
        } else {
            if (ui_rect_contains(&box, msg->x, msg->y)) {
                d->expanded = 1;
                dropdown_reset_popup_hover(d);
                widget_hover_set_pos(&d->hover, msg->x, msg->y);
                widget_hover_set(&d->hover, 1);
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
    float glow_t;

    if (!d) return;

    if (d->label[0] != L'\0') {
        UiRect lbl_r = ui_rect_make(d->rect.x + 2, d->rect.y, d->rect.w, 20);
        ui_draw_text_rect(&lbl_r, d->label,
                          d->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                          16, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    box = dropdown_box_rect(d);
    ui_draw_panel_box(&box,
                      UI_COL_BTN,
                      d->expanded ? UI_COL_ACCENT : UI_COL_BORDER,
                      6);

    glow_t = widget_hover_eval(&d->hover, d->enabled, ui_time_now_ms());
    if (d->hover.has_hover_pos && glow_t > 0.001f) {
        WidgetGlowParams gp;
        widget_glow_params_init(&gp, glow_t * WIDGET_GLOW_ALPHA_DEFAULT);
        gp.corner_r = 3;
        gp.inclusive_end = 1;
        gp.match_count = d->expanded ? 1 : 2;
        gp.match_cols[0] = UI_COL_BTN;
        gp.match_cols[1] = UI_COL_BORDER;
        widget_glow_apply_rect(&box, d->hover.hover_x, d->hover.hover_y, &gp);
    }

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
    double now;

    if (!d || !d->expanded || d->option_count <= 0) return;

    pop = dropdown_popup_rect(d);
    ui_draw_panel_box(&pop, RGB(34, 44, 62), UI_COL_ACCENT, 6);
    now = ui_time_now_ms();

    for (i = 0; i < d->option_count; ++i) {
        UiRect item_r = ui_rect_make(pop.x + 2, pop.y + i * item_h + 1,
                                     pop.w - 4, item_h - 2);
        UiRect txt_r = ui_rect_make(item_r.x + 8, item_r.y, item_r.w - 16, item_r.h);
        COLORREF base_col = (i == d->selected) ? RGB(40, 82, 72) : RGB(34, 44, 62);
        float item_glow;

        if (i == d->selected) {
            setfillcolor(base_col);
            solidroundrect(item_r.x, item_r.y, item_r.x + item_r.w, item_r.y + item_r.h, 4, 4);
        }

        item_glow = widget_hover_eval(&d->item_hover[i], d->enabled, now);
        if (d->item_hover[i].has_hover_pos && item_glow > 0.001f) {
            WidgetGlowParams gp;
            float peak = (i == d->selected) ? WIDGET_GLOW_ALPHA_PRIMARY : WIDGET_GLOW_ALPHA_DEFAULT;
            widget_glow_params_init(&gp, item_glow * peak);
            gp.corner_r = 2;
            gp.inclusive_end = 1;
            gp.match_count = 1;
            gp.match_cols[0] = base_col;
            widget_glow_apply_rect(&item_r, d->item_hover[i].hover_x, d->item_hover[i].hover_y, &gp);
        }

        ui_draw_text_rect(&txt_r, d->options[i] ? d->options[i] : L"",
                          (i == d->selected) ? UI_COL_ACCENT : UI_COL_TEXT,
                          16, (i == d->selected) ? 1 : 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}
