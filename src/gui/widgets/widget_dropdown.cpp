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

static int dropdown_item_height(void)
{
    int h = ui_dp(30);
    return (h < 18) ? 18 : h;
}

static UiRect dropdown_box_rect(const WidgetDropdown* d)
{
    int top_off = (d->label[0] != L'\0') ? ui_dp(22) : 0;
    int min_h = ui_dp(28);
    int h = d->rect.h - top_off;
    if (h < min_h) h = min_h;
    return ui_rect_make(d->rect.x, d->rect.y + top_off, d->rect.w, h);
}

static int dropdown_clamp_scroll(int scroll, int option_count, int vis)
{
    int max_scroll = option_count - vis;
    if (max_scroll < 0) max_scroll = 0;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    return scroll;
}

static void dropdown_ensure_visible(WidgetDropdown* d, int idx, int vis)
{
    int scroll;
    if (!d || vis <= 0) return;
    scroll = dropdown_clamp_scroll(d->scroll_offset, d->option_count, vis);
    if (idx >= 0 && idx < d->option_count) {
        if (idx < scroll) {
            scroll = idx;
        } else if (idx >= scroll + vis) {
            scroll = idx - vis + 1;
        }
    }
    d->scroll_offset = dropdown_clamp_scroll(scroll, d->option_count, vis);
}

static void dropdown_popup_layout(const WidgetDropdown* d, UiRect* out_pop, int* out_vis_count)
{
    UiRect box = dropdown_box_rect(d);
    UiRenderState rs;
    int item_h = dropdown_item_height();
    int margin = ui_dp(8);
    int gap = ui_dp_min1(2);
    int limit_h;
    int space_below;
    int space_above;
    int desired_vis;
    int desired_h;
    int vis;
    int pop_h;
    int pop_y;

    ui_render_get_state(&rs);
    limit_h = (rs.render_h > 0) ? rs.render_h : getheight();

    desired_vis = (d->option_count < WIDGET_DROPDOWN_MAX_VISIBLE)
                ? d->option_count : WIDGET_DROPDOWN_MAX_VISIBLE;
    if (desired_vis < 0) desired_vis = 0;
    desired_h = desired_vis * item_h;

    if (limit_h > 0) {
        space_below = limit_h - margin - (box.y + box.h + gap);
        space_above = (box.y - gap) - margin;
        if (space_below < 0) space_below = 0;
        if (space_above < 0) space_above = 0;

        if (desired_vis == 0) {
            vis = 0;
            pop_y = box.y + box.h + gap;
        } else if (space_below >= desired_h) {
            vis = desired_vis;
            pop_y = box.y + box.h + gap;
        } else if (space_above >= desired_h) {
            vis = desired_vis;
            pop_y = box.y - gap - desired_h;
        } else if (space_above >= space_below) {
            vis = space_above / item_h;
            if (vis < 1) vis = 1;
            if (vis > desired_vis) vis = desired_vis;
            pop_y = box.y - gap - vis * item_h;
        } else {
            vis = space_below / item_h;
            if (vis < 1) vis = 1;
            if (vis > desired_vis) vis = desired_vis;
            pop_y = box.y + box.h + gap;
        }

        pop_h = vis * item_h;
        if (pop_y + pop_h > limit_h - margin) {
            pop_y = limit_h - margin - pop_h;
        }
        if (pop_y < margin) {
            pop_y = margin;
        }
    } else {
        vis = desired_vis;
        pop_h = vis * item_h;
        pop_y = box.y + box.h + gap;
    }

    if (out_pop) *out_pop = ui_rect_make(box.x, pop_y, box.w, pop_h);
    if (out_vis_count) *out_vis_count = vis;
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
    d->scroll_offset = 0;
    d->enabled = 1;
    widget_hover_reset(&d->hover);
    dropdown_reset_popup_hover(d);
}

int widget_dropdown_handle(WidgetDropdown* d, const ExMessage* msg)
{
    UiRect box;
    UiRect pop;
    int vis = 0;
    int scrollable;
    int track_x;
    int item_h = dropdown_item_height();

    if (!d || !msg || !d->enabled) {
        if (d) {
            d->expanded = 0;
            widget_hover_reset(&d->hover);
            dropdown_reset_popup_hover(d);
        }
        return 0;
    }

    box = dropdown_box_rect(d);
    dropdown_popup_layout(d, &pop, &vis);
    scrollable = (d->option_count > vis) ? 1 : 0;
    track_x = pop.x + pop.w - ui_dp(14);
    d->scroll_offset = dropdown_clamp_scroll(d->scroll_offset, d->option_count, vis);

    if (msg->message == WM_MOUSEWHEEL && d->expanded) {
        if (scrollable) {
            int delta = (msg->wheel > 0) ? -2 : ((msg->wheel < 0) ? 2 : 0);
            d->scroll_offset = dropdown_clamp_scroll(d->scroll_offset + delta,
                                                     d->option_count, vis);
        }
        if (ui_rect_contains(&pop, msg->x, msg->y) &&
            !(scrollable && msg->x >= track_x)) {
            int idx = d->scroll_offset + (msg->y - pop.y) / item_h;
            dropdown_set_hover_idx(d, idx, msg->x, msg->y);
        } else {
            dropdown_set_hover_idx(d, -1, msg->x, msg->y);
        }
        return 2;
    }

    if (msg->message == WM_MOUSEMOVE) {
        int in_box = ui_rect_contains(&box, msg->x, msg->y);
        if (in_box) {
            widget_hover_set_pos(&d->hover, msg->x, msg->y);
        }
        widget_hover_set(&d->hover, in_box);
        if (d->expanded && ui_rect_contains(&pop, msg->x, msg->y) &&
            !(scrollable && msg->x >= track_x)) {
            int idx = d->scroll_offset + (msg->y - pop.y) / item_h;
            dropdown_set_hover_idx(d, idx, msg->x, msg->y);
        } else {
            dropdown_set_hover_idx(d, -1, msg->x, msg->y);
        }
        return 0;
    }

    if (msg->message == WM_LBUTTONDOWN) {
        if (d->expanded) {
            if (ui_rect_contains(&pop, msg->x, msg->y)) {
                if (scrollable && msg->x >= track_x) {
                    int max_scroll = d->option_count - vis;
                    if (pop.h > 0 && max_scroll > 0) {
                        int rel_y = msg->y - pop.y;
                        int new_scroll = (rel_y * (max_scroll + 1)) / pop.h;
                        d->scroll_offset = dropdown_clamp_scroll(new_scroll,
                                                                 d->option_count, vis);
                    }
                    return 2;
                }
                {
                    int idx = d->scroll_offset + (msg->y - pop.y) / item_h;
                    d->expanded = 0;
                    dropdown_reset_popup_hover(d);
                    if (idx >= 0 && idx < d->option_count && idx != d->selected) {
                        d->selected = idx;
                        return 1;
                    }
                    return 2;
                }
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
                dropdown_ensure_visible(d, d->selected, vis);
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
        UiRect lbl_r = ui_rect_make(d->rect.x + ui_dp(2), d->rect.y, d->rect.w, ui_dp(20));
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
        gp.corner_r = ui_dp(3);
        gp.inclusive_end = 1;
        gp.match_count = d->expanded ? 1 : 2;
        gp.match_cols[0] = UI_COL_BTN;
        gp.match_cols[1] = UI_COL_BORDER;
        widget_glow_apply_rect(&box, d->hover.hover_x, d->hover.hover_y, &gp);
    }

    if (d->selected >= 0 && d->selected < d->option_count && d->options[d->selected]) {
        cur_text = d->options[d->selected];
    }
    text_r = ui_rect_make(box.x + ui_dp(10), box.y, box.w - ui_dp(34), box.h);
    ui_draw_text_rect(&text_r, cur_text, UI_COL_TEXT,
                      17, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Dropdown indicator triangle */
    {
        int cx = box.x + box.w - ui_dp(16);
        int cy = box.y + box.h / 2;
        int ax = ui_dp_min1(5);
        int ay = ui_dp_min1(3);
        if (d->expanded) {
            arrow[0].x = cx - ax; arrow[0].y = cy + ay;
            arrow[1].x = cx + ax; arrow[1].y = cy + ay;
            arrow[2].x = cx;      arrow[2].y = cy - ay;
        } else {
            arrow[0].x = cx - ax; arrow[0].y = cy - ay;
            arrow[1].x = cx + ax; arrow[1].y = cy - ay;
            arrow[2].x = cx;      arrow[2].y = cy + ay;
        }
        setfillcolor(UI_COL_ACCENT);
        solidpolygon(arrow, 3);
    }
}

void widget_dropdown_draw_popup(const WidgetDropdown* d)
{
    UiRect pop;
    int vis = 0;
    int scrollable;
    int scroll;
    int row;
    int item_h = dropdown_item_height();
    int pad2 = ui_dp_min1(2);
    int pad8 = ui_dp(8);
    int r4 = ui_dp_min1(4);
    double now;

    if (!d || !d->expanded || d->option_count <= 0) return;

    dropdown_popup_layout(d, &pop, &vis);
    if (vis <= 0) return;
    scrollable = (d->option_count > vis) ? 1 : 0;
    scroll = dropdown_clamp_scroll(d->scroll_offset, d->option_count, vis);

    ui_draw_panel_box(&pop, RGB(34, 44, 62), UI_COL_ACCENT, 6);
    now = ui_time_now_ms();

    for (row = 0; row < vis; ++row) {
        int i = scroll + row;
        int right_pad = scrollable ? ui_dp(14) : 0;
        UiRect item_r = ui_rect_make(pop.x + pad2, pop.y + row * item_h + 1,
                                     pop.w - pad2 * 2 - right_pad, item_h - 2);
        UiRect txt_r = ui_rect_make(item_r.x + pad8, item_r.y, item_r.w - pad8 * 2, item_r.h);
        COLORREF base_col = (i == d->selected) ? RGB(40, 82, 72) : RGB(34, 44, 62);
        float item_glow;

        if (i >= d->option_count) break;

        if (i == d->selected) {
            setfillcolor(base_col);
            solidroundrect(item_r.x, item_r.y, item_r.x + item_r.w, item_r.y + item_r.h, r4, r4);
        }

        item_glow = widget_hover_eval(&d->item_hover[i], d->enabled, now);
        if (d->item_hover[i].has_hover_pos && item_glow > 0.001f) {
            WidgetGlowParams gp;
            float peak = (i == d->selected) ? WIDGET_GLOW_ALPHA_PRIMARY : WIDGET_GLOW_ALPHA_DEFAULT;
            widget_glow_params_init(&gp, item_glow * peak);
            gp.corner_r = ui_dp(2);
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

    if (scrollable) {
        int tr_w = ui_dp(8);
        int tr_pad = ui_dp(4);
        int min_th = ui_dp(24);
        int r3 = ui_dp_min1(3);
        UiRect track_r = ui_rect_make(pop.x + pop.w - ui_dp(12), pop.y + tr_pad,
                                      tr_w, pop.h - tr_pad * 2);
        int max_scroll = d->option_count - vis;
        int thumb_h = (track_r.h * vis) / d->option_count;
        int travel;
        int thumb_y;
        if (thumb_h < min_th) thumb_h = min_th;
        if (thumb_h > track_r.h) thumb_h = track_r.h;
        travel = track_r.h - thumb_h;
        thumb_y = track_r.y + ((max_scroll > 0) ? (travel * scroll) / max_scroll : 0);

        setfillcolor(RGB(24, 32, 46));
        solidroundrect(track_r.x, track_r.y,
                       track_r.x + track_r.w, track_r.y + track_r.h, r4, r4);

        setfillcolor(UI_COL_BORDER);
        solidroundrect(track_r.x + 1, thumb_y,
                       track_r.x + track_r.w - 1, thumb_y + thumb_h, r3, r3);
    }
}
