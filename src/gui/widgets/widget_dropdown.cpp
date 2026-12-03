#include "widget_dropdown.h"

#include <wchar.h>

#define DROPDOWN_HOVER_ANIM_MS 120

static float dropdown_eval_hover_t(int enabled, int is_hovered,
                                   float start_t, DWORD change_tick, DWORD now)
{
    float target;
    DWORD elapsed;
    float u;
    float inv;
    float ease;

    if (!enabled) return 0.0f;

    target = is_hovered ? 1.0f : 0.0f;
    if (change_tick == 0) return target;

    elapsed = now - change_tick;
    if (elapsed >= DROPDOWN_HOVER_ANIM_MS) return target;

    u = (float)elapsed / (float)DROPDOWN_HOVER_ANIM_MS;
    inv = 1.0f - u;
    ease = 1.0f - inv * inv * inv;
    return start_t + (target - start_t) * ease;
}

static void dropdown_set_box_hovered(WidgetDropdown* d, int new_hovered)
{
    DWORD now;
    new_hovered = new_hovered ? 1 : 0;
    if (!d || d->hovered == new_hovered) return;

    now = GetTickCount();
    d->hover_start_t = dropdown_eval_hover_t(d->enabled, d->hovered,
                                             d->hover_start_t,
                                             d->hover_change_tick, now);
    d->hover_change_tick = (now != 0) ? now : 1;
    d->hovered = new_hovered;
}

static void dropdown_reset_popup_hover(WidgetDropdown* d)
{
    int i;
    if (!d) return;
    d->hover_idx = -1;
    for (i = 0; i < WIDGET_DROPDOWN_MAX_OPTS; ++i) {
        d->item_hover_start_t[i] = 0.0f;
        d->item_hover_change_tick[i] = 0;
        d->item_hover_x[i] = 0;
        d->item_hover_y[i] = 0;
    }
}

static void dropdown_set_hover_idx(WidgetDropdown* d, int new_idx, int mx, int my)
{
    DWORD now;
    int old_idx;
    if (!d) return;
    if (new_idx < 0 || new_idx >= d->option_count) new_idx = -1;

    if (new_idx >= 0) {
        d->item_hover_x[new_idx] = mx;
        d->item_hover_y[new_idx] = my;
    }
    if (d->hover_idx == new_idx) return;

    now = GetTickCount();
    old_idx = d->hover_idx;
    if (old_idx >= 0 && old_idx < WIDGET_DROPDOWN_MAX_OPTS) {
        d->item_hover_start_t[old_idx] = dropdown_eval_hover_t(
            d->enabled, 1,
            d->item_hover_start_t[old_idx],
            d->item_hover_change_tick[old_idx], now);
        d->item_hover_change_tick[old_idx] = (now != 0) ? now : 1;
    }
    if (new_idx >= 0) {
        d->item_hover_start_t[new_idx] = dropdown_eval_hover_t(
            d->enabled, 0,
            d->item_hover_start_t[new_idx],
            d->item_hover_change_tick[new_idx], now);
        d->item_hover_change_tick[new_idx] = (now != 0) ? now : 1;
    }
    d->hover_idx = new_idx;
}

static void dropdown_apply_radial_brightness(const UiRect* r, int corner_r, int inclusive_end,
                                             COLORREF match_col1, int use_match2, COLORREF match_col2,
                                             int glow_x, int glow_y, float max_boost)
{
    DWORD* buf;
    int buf_w;
    int buf_h;
    int ix0, iy0, ix1, iy1;
    DWORD px1, px2;
    float rad_w, rad_h, radius;
    float r_sq, inv_r_sq;
    int cr_sq;
    int px, py;

    if (!r || r->w <= 0 || r->h <= 0 || max_boost <= 0.1f) return;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();
    if (!buf || buf_w <= 0 || buf_h <= 0) return;

    GdiFlush();

    ix0 = r->x;
    iy0 = r->y;
    ix1 = inclusive_end ? (r->x + r->w) : (r->x + r->w - 1);
    iy1 = inclusive_end ? (r->y + r->h) : (r->y + r->h - 1);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > buf_w - 1) ix1 = buf_w - 1;
    if (iy1 > buf_h - 1) iy1 = buf_h - 1;
    if (ix0 > ix1 || iy0 > iy1) return;

    rad_w = (float)r->w * 0.42f;
    rad_h = (float)r->h * 2.40f;
    radius = (rad_w > rad_h) ? rad_w : rad_h;
    if (radius < 72.0f) radius = 72.0f;
    if (radius > 148.0f) radius = 148.0f;
    r_sq = radius * radius;
    inv_r_sq = 1.0f / r_sq;
    cr_sq = (corner_r > 0) ? (corner_r * corner_r) : 0;

    px1 = ((DWORD)GetRValue(match_col1) << 16) |
          ((DWORD)GetGValue(match_col1) << 8) |
          (DWORD)GetBValue(match_col1);
    px2 = ((DWORD)GetRValue(match_col2) << 16) |
          ((DWORD)GetGValue(match_col2) << 8) |
          (DWORD)GetBValue(match_col2);

    for (py = iy0; py <= iy1; ++py) {
        DWORD* row = buf + py * buf_w;
        float dy = (float)(py - glow_y);
        float dy_sq = dy * dy;

        if (dy_sq >= r_sq) continue;

        for (px = ix0; px <= ix1; ++px) {
            float dx = (float)(px - glow_x);
            float d_sq = dx * dx + dy_sq;
            DWORD p;
            DWORD rgb;
            float u;
            int delta;
            int rr, gg, bl;

            if (d_sq >= r_sq) continue;

            if (corner_r > 0) {
                if (px < ix0 + corner_r && py < iy0 + corner_r) {
                    int cx = (ix0 + corner_r) - px;
                    int cy = (iy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ix1 - corner_r && py < iy0 + corner_r) {
                    int cx = px - (ix1 - corner_r);
                    int cy = (iy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px < ix0 + corner_r && py > iy1 - corner_r) {
                    int cx = (ix0 + corner_r) - px;
                    int cy = py - (iy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ix1 - corner_r && py > iy1 - corner_r) {
                    int cx = px - (ix1 - corner_r);
                    int cy = py - (iy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                }
            }

            p = row[px];
            rgb = p & 0x00FFFFFFUL;
            if (rgb != px1 && (!use_match2 || rgb != px2)) continue;

            u = 1.0f - d_sq * inv_r_sq;
            delta = (int)(max_boost * (u * u) + 0.5f);
            if (delta <= 0) continue;

            rr = (int)((rgb >> 16) & 0xFF) + delta;
            gg = (int)((rgb >> 8) & 0xFF) + delta;
            bl = (int)(rgb & 0xFF) + delta;
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bl > 255) bl = 255;

            row[px] = (p & 0xFF000000UL) |
                      ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
        }
    }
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
    d->hovered = 0;
    d->enabled = 1;
    d->hover_x = 0;
    d->hover_y = 0;
    d->has_hover_pos = 0;
    d->hover_start_t = 0.0f;
    d->hover_change_tick = 0;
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
            d->hovered = 0;
            d->hover_x = 0;
            d->hover_y = 0;
            d->has_hover_pos = 0;
            d->hover_start_t = 0.0f;
            d->hover_change_tick = 0;
            dropdown_reset_popup_hover(d);
        }
        return 0;
    }

    box = dropdown_box_rect(d);
    pop = dropdown_popup_rect(d);

    if (msg->message == WM_MOUSEMOVE) {
        int in_box = ui_rect_contains(&box, msg->x, msg->y);
        if (in_box) {
            d->hover_x = msg->x;
            d->hover_y = msg->y;
            d->has_hover_pos = 1;
        }
        dropdown_set_box_hovered(d, in_box);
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
                d->hover_x = msg->x;
                d->hover_y = msg->y;
                d->has_hover_pos = 1;
                dropdown_set_box_hovered(d, 1);
                return 2;
            }
            d->expanded = 0;
            dropdown_reset_popup_hover(d);
            dropdown_set_box_hovered(d, 0);
            return 0;
        } else {
            if (ui_rect_contains(&box, msg->x, msg->y)) {
                d->expanded = 1;
                dropdown_reset_popup_hover(d);
                d->hover_x = msg->x;
                d->hover_y = msg->y;
                d->has_hover_pos = 1;
                dropdown_set_box_hovered(d, 1);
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

    glow_t = dropdown_eval_hover_t(d->enabled, d->hovered,
                                   d->hover_start_t, d->hover_change_tick,
                                   GetTickCount());
    if (d->has_hover_pos && glow_t > 0.001f) {
        dropdown_apply_radial_brightness(&box, 3, 1,
                                         UI_COL_BTN, !d->expanded, UI_COL_BORDER,
                                         d->hover_x, d->hover_y, glow_t * 44.0f);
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
    DWORD now;

    if (!d || !d->expanded || d->option_count <= 0) return;

    pop = dropdown_popup_rect(d);
    ui_draw_panel_box(&pop, RGB(34, 44, 62), UI_COL_ACCENT, 6);
    now = GetTickCount();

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

        item_glow = dropdown_eval_hover_t(d->enabled, (i == d->hover_idx),
                                          d->item_hover_start_t[i],
                                          d->item_hover_change_tick[i], now);
        if (item_glow > 0.001f) {
            dropdown_apply_radial_brightness(&item_r, 2, 1,
                                             base_col, 0, 0,
                                             d->item_hover_x[i], d->item_hover_y[i],
                                             item_glow * 44.0f);
        }

        ui_draw_text_rect(&txt_r, d->options[i] ? d->options[i] : L"",
                          (i == d->selected) ? UI_COL_ACCENT : UI_COL_TEXT,
                          16, (i == d->selected) ? 1 : 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}
