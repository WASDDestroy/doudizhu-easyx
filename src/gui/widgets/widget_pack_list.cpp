#include "widget_pack_list.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static void sync_toolbar_states(WidgetPackList* pl)
{
    int can_edit;
    int has_sel;
    if (!pl) return;
    can_edit = pl->enabled ? 1 : 0;
    has_sel = (pl->selected >= 0 && pl->selected < pl->count) ? 1 : 0;

    pl->btn_add.enabled = (can_edit && pl->count < WIDGET_PACK_LIST_MAX) ? 1 : 0;
    pl->btn_up.enabled = (can_edit && has_sel && pl->selected > 0) ? 1 : 0;
    pl->btn_down.enabled = (can_edit && has_sel && pl->selected + 1 < pl->count) ? 1 : 0;
    pl->btn_remove.enabled = (can_edit && has_sel) ? 1 : 0;
    pl->btn_clear.enabled = (can_edit && pl->count > 0) ? 1 : 0;
}

static int row_step_px(void)
{
    return ui_dp(56) + ui_dp(8);
}

static void update_scroll_bounds(WidgetPackList* pl)
{
    int pad_y = ui_dp(10);
    int content_h;
    int avail_h;
    if (!pl) return;

    if (pl->count <= 0) {
        pl->max_scroll_y = 0;
        pl->scroll_y = 0;
        return;
    }

    content_h = pad_y * 2 + pl->count * ui_dp(56) + (pl->count - 1) * ui_dp(8);
    avail_h = pl->list_rect.h;
    pl->max_scroll_y = content_h - avail_h;
    if (pl->max_scroll_y < 0) pl->max_scroll_y = 0;
    if (pl->scroll_y > pl->max_scroll_y) pl->scroll_y = pl->max_scroll_y;
    if (pl->scroll_y < 0) pl->scroll_y = 0;
}

static void ensure_selected_visible(WidgetPackList* pl)
{
    int row_h = ui_dp(56);
    int step = row_step_px();
    int pad_y = ui_dp(10);
    int top_y;
    int bot_y;
    if (!pl || pl->selected < 0 || pl->selected >= pl->count) return;

    top_y = pad_y + pl->selected * step;
    bot_y = top_y + row_h;
    if (top_y - pl->scroll_y < pad_y) {
        pl->scroll_y = top_y - pad_y;
    } else if (bot_y - pl->scroll_y > pl->list_rect.h - pad_y) {
        pl->scroll_y = bot_y - (pl->list_rect.h - pad_y);
    }
    update_scroll_bounds(pl);
}

static UiRect calc_row_rect(const WidgetPackList* pl, int idx)
{
    int pad_x = ui_dp(12);
    int pad_y = ui_dp(10);
    int sb_res = (pl->max_scroll_y > 0) ? ui_dp(12) : 0;
    int row_w = pl->list_rect.w - pad_x * 2 - sb_res;
    int row_h = ui_dp(56);
    int y = pl->list_rect.y + pad_y + idx * row_step_px() - pl->scroll_y;
    if (row_w < ui_dp(120)) row_w = ui_dp(120);
    return ui_rect_make(pl->list_rect.x + pad_x, y, row_w, row_h);
}

static void calc_inline_buttons(const UiRect* row_r,
                                UiRect* out_up,
                                UiRect* out_down,
                                UiRect* out_del)
{
    int btn_sz = ui_dp(26);
    int gap = ui_dp(5);
    int right_pad = ui_dp(10);
    int by = row_r->y + (row_r->h - btn_sz) / 2;
    int del_x = row_r->x + row_r->w - right_pad - btn_sz;
    int down_x = del_x - gap - btn_sz;
    int up_x = down_x - gap - btn_sz;

    *out_up = ui_rect_make(up_x, by, btn_sz, btn_sz);
    *out_down = ui_rect_make(down_x, by, btn_sz, btn_sz);
    *out_del = ui_rect_make(del_x, by, btn_sz, btn_sz);
}

static int hit_test_rows(const WidgetPackList* pl, int px, int py, int* out_sub)
{
    int i;
    if (out_sub) *out_sub = 0;
    if (!pl || !ui_rect_contains(&pl->list_rect, px, py)) return -1;

    for (i = 0; i < pl->count; ++i) {
        UiRect rr = calc_row_rect(pl, i);
        if (rr.y + rr.h <= pl->list_rect.y || rr.y >= pl->list_rect.y + pl->list_rect.h) {
            continue;
        }
        if (ui_rect_contains(&rr, px, py)) {
            UiRect r_up, r_dn, r_del;
            calc_inline_buttons(&rr, &r_up, &r_dn, &r_del);
            if (out_sub) {
                if (ui_rect_contains(&r_up, px, py)) *out_sub = 1;
                else if (ui_rect_contains(&r_dn, px, py)) *out_sub = 2;
                else if (ui_rect_contains(&r_del, px, py)) *out_sub = 3;
                else *out_sub = 0;
            }
            return i;
        }
    }
    return -1;
}

static int calc_drag_target_index(const WidgetPackList* pl, int py)
{
    int pad_y = ui_dp(10);
    int step = row_step_px();
    int rel_y;
    int idx;
    if (!pl || pl->count <= 1) return 0;

    rel_y = py - (pl->list_rect.y + pad_y - pl->scroll_y);
    idx = (rel_y + step / 2) / step;
    if (idx < 0) idx = 0;
    if (idx >= pl->count) idx = pl->count - 1;
    return idx;
}

void widget_pack_list_layout(WidgetPackList* pl, UiRect rect)
{
    int tb_h = ui_dp(36);
    int gap_v = ui_dp(10);
    int status_h = ui_dp(24);
    int gap6 = ui_dp(6);
    int add_w;
    int small_w;
    int x;
    int list_y;
    int list_h;

    if (!pl) return;
    pl->rect = rect;

    add_w = ui_dp(128);
    if (add_w > rect.w / 3) add_w = rect.w / 3;
    small_w = (rect.w - add_w - gap6 * 4) / 4;
    if (small_w < ui_dp(52)) small_w = ui_dp(52);

    x = rect.x;
    pl->btn_add.rect = ui_rect_make(x, rect.y, add_w, tb_h);
    x += add_w + gap6;
    pl->btn_up.rect = ui_rect_make(x, rect.y, small_w, tb_h);
    x += small_w + gap6;
    pl->btn_down.rect = ui_rect_make(x, rect.y, small_w, tb_h);
    x += small_w + gap6;
    pl->btn_remove.rect = ui_rect_make(x, rect.y, small_w, tb_h);
    x += small_w + gap6;
    pl->btn_clear.rect = ui_rect_make(x, rect.y, rect.x + rect.w - x, tb_h);

    list_y = rect.y + tb_h + gap_v;
    list_h = rect.h - tb_h - gap_v - status_h - ui_dp(6);
    if (list_h < ui_dp(80)) list_h = ui_dp(80);
    pl->list_rect = ui_rect_make(rect.x, list_y, rect.w, list_h);

    update_scroll_bounds(pl);
    sync_toolbar_states(pl);
}

void widget_pack_list_init(WidgetPackList* pl, UiRect rect)
{
    UiRect zero = ui_rect_make(0, 0, 100, 36);
    int i;
    if (!pl) return;
    memset(pl, 0, sizeof(*pl));
    pl->selected = -1;
    pl->hovered = -1;
    pl->enabled = 1;
    pl->drag_src = -1;
    pl->drag_dst = -1;

    widget_button_init(&pl->btn_add, zero, L"+ 添加资源包", WIDGET_BTN_STYLE_PRIMARY);
    widget_button_init(&pl->btn_up, zero, L"上移 ↑", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pl->btn_down, zero, L"下移 ↓", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pl->btn_remove, zero, L"删除", WIDGET_BTN_STYLE_DANGER);
    widget_button_init(&pl->btn_clear, zero, L"清空", WIDGET_BTN_STYLE_NEUTRAL);

    for (i = 0; i < WIDGET_PACK_LIST_MAX; ++i) {
        widget_hover_reset(&pl->row_hover[i]);
    }
    widget_pack_list_layout(pl, rect);
}

void widget_pack_list_set_items(WidgetPackList* pl, const WidgetPackItem* items, int count)
{
    int i;
    if (!pl) return;
    if (count < 0) count = 0;
    if (count > WIDGET_PACK_LIST_MAX) count = WIDGET_PACK_LIST_MAX;

    memset(pl->items, 0, sizeof(pl->items));
    for (i = 0; i < count; ++i) {
        pl->items[i] = items[i];
        widget_hover_reset(&pl->row_hover[i]);
    }
    pl->count = count;
    if (pl->selected >= count) pl->selected = count - 1;
    if (count == 0) pl->selected = -1;
    pl->hovered = -1;
    pl->hover_sub = 0;
    pl->dragging = 0;
    pl->drag_src = -1;
    pl->drag_dst = -1;
    pl->drag_moved = 0;

    update_scroll_bounds(pl);
    sync_toolbar_states(pl);
}

void widget_pack_list_set_status(WidgetPackList* pl, const wchar_t* msg, int is_err)
{
    if (!pl) return;
    if (msg && msg[0]) {
        wcsncpy(pl->status_msg, msg, 127);
        pl->status_msg[127] = L'\0';
    } else {
        pl->status_msg[0] = L'\0';
    }
    pl->status_is_err = is_err ? 1 : 0;
}

void widget_pack_list_set_enabled(WidgetPackList* pl, int enabled)
{
    if (!pl) return;
    pl->enabled = enabled ? 1 : 0;
    if (!pl->enabled) {
        pl->dragging = 0;
        pl->drag_src = -1;
        pl->drag_dst = -1;
        pl->drag_moved = 0;
    }
    sync_toolbar_states(pl);
}

WidgetPackAction widget_pack_list_handle(WidgetPackList* pl,
                                         const ExMessage* msg,
                                         int* out_idx_a,
                                         int* out_idx_b)
{
    int i;
    if (out_idx_a) *out_idx_a = -1;
    if (out_idx_b) *out_idx_b = -1;
    if (!pl || !msg) return WIDGET_PACK_ACT_NONE;

    sync_toolbar_states(pl);

    if (widget_button_handle(&pl->btn_add, msg)) {
        return WIDGET_PACK_ACT_ADD;
    }
    if (widget_button_handle(&pl->btn_up, msg)) {
        if (pl->selected > 0 && pl->selected < pl->count) {
            if (out_idx_a) *out_idx_a = pl->selected;
            if (out_idx_b) *out_idx_b = pl->selected - 1;
            return WIDGET_PACK_ACT_MOVE;
        }
        return WIDGET_PACK_ACT_NONE;
    }
    if (widget_button_handle(&pl->btn_down, msg)) {
        if (pl->selected >= 0 && pl->selected + 1 < pl->count) {
            if (out_idx_a) *out_idx_a = pl->selected;
            if (out_idx_b) *out_idx_b = pl->selected + 1;
            return WIDGET_PACK_ACT_MOVE;
        }
        return WIDGET_PACK_ACT_NONE;
    }
    if (widget_button_handle(&pl->btn_remove, msg)) {
        if (pl->selected >= 0 && pl->selected < pl->count) {
            if (out_idx_a) *out_idx_a = pl->selected;
            return WIDGET_PACK_ACT_REMOVE;
        }
        return WIDGET_PACK_ACT_NONE;
    }
    if (widget_button_handle(&pl->btn_clear, msg)) {
        if (pl->count > 0) {
            return WIDGET_PACK_ACT_CLEAR;
        }
        return WIDGET_PACK_ACT_NONE;
    }

    if (msg->message == WM_MOUSEWHEEL &&
        ui_rect_contains(&pl->list_rect, msg->x, msg->y)) {
        if (pl->max_scroll_y > 0) {
            int step = ui_dp(44);
            if (step < 16) step = 16;
            if (msg->wheel > 0) pl->scroll_y -= step;
            else if (msg->wheel < 0) pl->scroll_y += step;
            update_scroll_bounds(pl);
        }
        return WIDGET_PACK_ACT_NONE;
    }

    if (msg->message == WM_MOUSEMOVE) {
        int sub = 0;
        int hit = hit_test_rows(pl, msg->x, msg->y, &sub);
        pl->hovered = hit;
        pl->hover_sub = sub;
        for (i = 0; i < pl->count; ++i) {
            int is_h = (i == hit && !pl->dragging) ? 1 : 0;
            if (is_h) widget_hover_set_pos(&pl->row_hover[i], msg->x, msg->y);
            widget_hover_set(&pl->row_hover[i], is_h);
        }
        if (pl->dragging && pl->enabled) {
            int dy = msg->y - pl->drag_start_y;
            if (dy < 0) dy = -dy;
            if (dy >= ui_dp(6)) {
                pl->drag_moved = 1;
            }
            pl->drag_cur_y = msg->y;
            pl->drag_dst = calc_drag_target_index(pl, msg->y);
        }
        return WIDGET_PACK_ACT_NONE;
    }

    if (msg->message == WM_LBUTTONDOWN) {
        int sub = 0;
        int hit = hit_test_rows(pl, msg->x, msg->y, &sub);
        if (hit >= 0) {
            pl->selected = hit;
            ensure_selected_visible(pl);
            sync_toolbar_states(pl);

            if (pl->enabled) {
                if (sub == 1 && hit > 0) {
                    if (out_idx_a) *out_idx_a = hit;
                    if (out_idx_b) *out_idx_b = hit - 1;
                    return WIDGET_PACK_ACT_MOVE;
                }
                if (sub == 2 && hit + 1 < pl->count) {
                    if (out_idx_a) *out_idx_a = hit;
                    if (out_idx_b) *out_idx_b = hit + 1;
                    return WIDGET_PACK_ACT_MOVE;
                }
                if (sub == 3) {
                    if (out_idx_a) *out_idx_a = hit;
                    return WIDGET_PACK_ACT_REMOVE;
                }
                if (sub == 0 && pl->count > 1) {
                    pl->dragging = 1;
                    pl->drag_src = hit;
                    pl->drag_dst = hit;
                    pl->drag_start_y = msg->y;
                    pl->drag_cur_y = msg->y;
                    pl->drag_moved = 0;
                }
            }
        }
        return WIDGET_PACK_ACT_NONE;
    }

    if (msg->message == WM_LBUTTONUP) {
        if (pl->dragging) {
            int src = pl->drag_src;
            int dst = pl->drag_dst;
            int moved = pl->drag_moved;
            pl->dragging = 0;
            pl->drag_src = -1;
            pl->drag_dst = -1;
            pl->drag_moved = 0;
            if (pl->enabled && moved && src >= 0 && dst >= 0 &&
                src < pl->count && dst < pl->count && src != dst) {
                if (out_idx_a) *out_idx_a = src;
                if (out_idx_b) *out_idx_b = dst;
                return WIDGET_PACK_ACT_MOVE;
            }
        }
        return WIDGET_PACK_ACT_NONE;
    }

    return WIDGET_PACK_ACT_NONE;
}

static void draw_inline_mini_btn(const UiRect* r,
                                 const wchar_t* sym,
                                 int enabled,
                                 int hovered,
                                 int danger)
{
    COLORREF fill;
    COLORREF border;
    COLORREF fg;

    if (!enabled) {
        fill = RGB(30, 38, 52);
        border = RGB(48, 58, 76);
        fg = RGB(92, 104, 122);
    } else if (danger) {
        fill = hovered ? UI_COL_DANGER_HOVER : RGB(112, 40, 48);
        border = hovered ? UI_COL_DANGER : RGB(146, 56, 64);
        fg = UI_COL_TEXT;
    } else {
        fill = hovered ? UI_COL_BTN_HOVER : RGB(44, 56, 78);
        border = hovered ? UI_COL_ACCENT : UI_COL_BORDER;
        fg = UI_COL_TEXT;
    }
    ui_draw_panel_box(r, fill, border, 5);
    ui_draw_text_rect(r, sym, fg, 14, 1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void widget_pack_list_draw(const WidgetPackList* pl)
{
    const UiRect* lr;
    int i;
    double now_ms;
    UiRect status_r;

    if (!pl) return;

    widget_button_draw(&pl->btn_add);
    widget_button_draw(&pl->btn_up);
    widget_button_draw(&pl->btn_down);
    widget_button_draw(&pl->btn_remove);
    widget_button_draw(&pl->btn_clear);

    lr = &pl->list_rect;
    ui_draw_panel_box(lr, RGB(22, 30, 44), UI_COL_BORDER, 10);

    now_ms = ui_time_now_ms();

    {
        HDC hdc = GetImageHDC(GetWorkingImage());
        HRGN hrgn = NULL;
        UiRect clip_in = ui_rect_make(lr->x + ui_dp_min1(2), lr->y + ui_dp_min1(2),
                                      lr->w - ui_dp_min1(4), lr->h - ui_dp_min1(4));
        if (hdc && clip_in.w > 0 && clip_in.h > 0) {
            hrgn = CreateRectRgn(clip_in.x, clip_in.y,
                                 clip_in.x + clip_in.w, clip_in.y + clip_in.h);
            if (hrgn) SelectClipRgn(hdc, hrgn);
        }
        widget_glow_set_clip(&clip_in);

        if (pl->count == 0) {
            UiRect empty_r = ui_rect_make(lr->x + ui_dp(20), lr->y + ui_dp(20),
                                          lr->w - ui_dp(40), lr->h - ui_dp(40));
            ui_draw_text_rect(&empty_r,
                              L"尚未加载任何资源包\n点击左上角「+ 添加资源包」选择主题资源目录",
                              UI_COL_TEXT_MUTED, 15, 0,
                              DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        } else {
            for (i = 0; i < pl->count; ++i) {
                UiRect rr = calc_row_rect(pl, i);
                const WidgetPackItem* it = &pl->items[i];
                int is_sel = (i == pl->selected) ? 1 : 0;
                int is_drag_src = (pl->dragging && pl->drag_moved && i == pl->drag_src) ? 1 : 0;
                COLORREF fill, border;
                UiRect badge_r, grip_r, name_r, meta_r, path_r;
                UiRect r_up, r_dn, r_del;
                wchar_t pri_buf[16];
                float glow_t;
                int badge_w = ui_dp(40);
                int badge_h = ui_dp(24);
                int grip_w = ui_dp(18);
                int left_x;
                int text_w;
                int meta_w;

                if (rr.y + rr.h <= lr->y || rr.y >= lr->y + lr->h) continue;

                if (is_drag_src) {
                    fill = RGB(36, 48, 66);
                    border = UI_COL_ACCENT_HOVER;
                } else if (is_sel) {
                    fill = RGB(40, 64, 58);
                    border = UI_COL_ACCENT;
                } else if (i == pl->hovered) {
                    fill = RGB(38, 49, 70);
                    border = RGB(96, 122, 160);
                } else {
                    fill = RGB(30, 40, 58);
                    border = it->valid ? RGB(54, 70, 96) : UI_COL_DANGER;
                }
                ui_draw_panel_box(&rr, fill, border, 8);

                glow_t = widget_hover_eval(&pl->row_hover[i], pl->enabled, now_ms);
                if (pl->row_hover[i].has_hover_pos && glow_t > 0.001f) {
                    WidgetGlowParams gp;
                    widget_glow_params_init(&gp, glow_t * 0.16f);
                    gp.corner_r = ui_dp(8);
                    widget_glow_apply_rect(&rr, pl->row_hover[i].hover_x,
                                           pl->row_hover[i].hover_y, &gp);
                }

                grip_r = ui_rect_make(rr.x + ui_dp(8), rr.y, grip_w, rr.h);
                ui_draw_text_rect(&grip_r, L"≡",
                                  pl->enabled ? UI_COL_TEXT_MUTED : RGB(84, 94, 110),
                                  16, 1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

                badge_r = ui_rect_make(grip_r.x + grip_w + ui_dp(4),
                                       rr.y + (rr.h - badge_h) / 2,
                                       badge_w, badge_h);
                swprintf(pri_buf, 16, L"#%d", i + 1);
                if (i == 0) {
                    ui_draw_panel_box(&badge_r, RGB(78, 56, 20), UI_COL_ACCENT, 6);
                    ui_draw_text_rect(&badge_r, pri_buf, UI_COL_ACCENT_HOVER, 13, 1,
                                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else {
                    ui_draw_panel_box(&badge_r, RGB(38, 50, 72), UI_COL_BORDER, 6);
                    ui_draw_text_rect(&badge_r, pri_buf, UI_COL_TEXT_MUTED, 13, 1,
                                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }

                calc_inline_buttons(&rr, &r_up, &r_dn, &r_del);
                draw_inline_mini_btn(&r_up, L"↑",
                                     (pl->enabled && i > 0) ? 1 : 0,
                                     (pl->hovered == i && pl->hover_sub == 1) ? 1 : 0, 0);
                draw_inline_mini_btn(&r_dn, L"↓",
                                     (pl->enabled && i + 1 < pl->count) ? 1 : 0,
                                     (pl->hovered == i && pl->hover_sub == 2) ? 1 : 0, 0);
                draw_inline_mini_btn(&r_del, L"×",
                                     pl->enabled ? 1 : 0,
                                     (pl->hovered == i && pl->hover_sub == 3) ? 1 : 0, 1);

                left_x = badge_r.x + badge_w + ui_dp(10);
                text_w = (r_up.x - ui_dp(10)) - left_x;
                if (text_w < ui_dp(60)) text_w = ui_dp(60);
                meta_w = text_w * 42 / 100;
                if (meta_w > ui_dp(160)) meta_w = ui_dp(160);
                if (meta_w < ui_dp(70)) meta_w = ui_dp(70);

                name_r = ui_rect_make(left_x, rr.y + ui_dp(6), text_w - meta_w - ui_dp(6), ui_dp(22));
                meta_r = ui_rect_make(left_x + text_w - meta_w, rr.y + ui_dp(6), meta_w, ui_dp(22));
                path_r = ui_rect_make(left_x, rr.y + ui_dp(30), text_w, ui_dp(18));

                ui_draw_text_rect(&name_r, it->name[0] ? it->name : L"(未命名资源包)",
                                  UI_COL_TEXT, 15, 1,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                ui_draw_text_rect(&meta_r, it->meta,
                                  it->valid ? UI_COL_SUCCESS : UI_COL_DANGER, 12, 1,
                                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                ui_draw_text_rect(&path_r, it->path,
                                  UI_COL_TEXT_MUTED, 12, 0,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
            }

            if (pl->dragging && pl->drag_moved &&
                pl->drag_dst >= 0 && pl->drag_dst < pl->count &&
                pl->drag_dst != pl->drag_src) {
                int line_y;
                if (pl->drag_dst > pl->drag_src) {
                    UiRect tr = calc_row_rect(pl, pl->drag_dst);
                    line_y = tr.y + tr.h + ui_dp(4);
                } else {
                    UiRect tr = calc_row_rect(pl, pl->drag_dst);
                    line_y = tr.y - ui_dp(4);
                }
                setlinecolor(UI_COL_ACCENT_HOVER);
                setlinestyle(PS_SOLID, ui_dp_min1(3));
                line(lr->x + ui_dp(12), line_y, lr->x + lr->w - ui_dp(12), line_y);
            }
        }

        widget_glow_clear_clip();
        if (hdc && hrgn) {
            SelectClipRgn(hdc, NULL);
            DeleteObject(hrgn);
        }
    }

    if (pl->max_scroll_y > 0 && lr->h > ui_dp(24)) {
        int sb_w = ui_dp_min1(6);
        int sb_x = lr->x + lr->w - ui_dp(10);
        int sb_y = lr->y + ui_dp(8);
        int sb_h = lr->h - ui_dp(16);
        int total_h = lr->h + pl->max_scroll_y;
        int thumb_h = (sb_h * lr->h) / ((total_h > 0) ? total_h : 1);
        int min_th = ui_dp(24);
        int thumb_y;
        int r3 = ui_dp_min1(3);
        if (thumb_h < min_th) thumb_h = min_th;
        if (thumb_h > sb_h) thumb_h = sb_h;
        thumb_y = sb_y + ((sb_h - thumb_h) * pl->scroll_y) / pl->max_scroll_y;
        setfillcolor(RGB(16, 22, 34));
        solidroundrect(sb_x, sb_y, sb_x + sb_w, sb_y + sb_h, r3, r3);
        setfillcolor(UI_COL_BORDER);
        solidroundrect(sb_x, thumb_y, sb_x + sb_w, thumb_y + thumb_h, r3, r3);
    }

    status_r = ui_rect_make(pl->rect.x, lr->y + lr->h + ui_dp(6),
                            pl->rect.w, ui_dp(24));
    if (!pl->enabled) {
        ui_draw_text_rect(&status_r,
                          L"对局进行中，资源包列表已锁定；请返回主菜单后再修改。",
                          UI_COL_WARN, 13, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else if (pl->status_msg[0] != L'\0') {
        ui_draw_text_rect(&status_r, pl->status_msg,
                          pl->status_is_err ? UI_COL_DANGER : UI_COL_SUCCESS, 13, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        ui_draw_text_rect(&status_r,
                          L"提示: #1 优先级最高（同名资源覆盖低优先级）；支持按钮或鼠标上下拖拽排序",
                          UI_COL_TEXT_MUTED, 13, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}
