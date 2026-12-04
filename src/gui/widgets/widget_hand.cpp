#include "widget_hand.h"
#include "widget_card.h"
#include "ddz_rules.h"

#include <string.h>

/* 选中的牌向上平移约牌长的三分之一, 模拟"被手推出牌堆"的动作 */
#define HAND_LIFT_RATIO 3
/* 未选中的牌悬停向上浮起牌高的八分之一 */
#define HAND_HOVER_LIFT_RATIO 8
/* 抬牌动画时间常数(毫秒): 越小越跟手, 越大越柔和 */
#define HAND_LIFT_TAU   45

static int hand_lift_distance(int card_h)
{
    int min_d = ui_dp(8);
    int d = card_h / HAND_LIFT_RATIO;
    if (d < min_d) d = min_d;
    if (d > card_h - min_d) d = card_h - min_d;
    if (d < 0) d = 0;
    return d;
}

static int hand_hover_lift_distance(int card_h)
{
    int min_d = ui_dp(4);
    int d = (card_h + HAND_HOVER_LIFT_RATIO / 2) / HAND_HOVER_LIFT_RATIO;
    int max_d = hand_lift_distance(card_h);
    if (d < min_d) d = min_d;
    if (d > max_d) d = max_d;
    if (d < 0) d = 0;
    return d;
}

static int hand_card_lift(const WidgetHand* h, int idx)
{
    if (!h || idx < 0 || idx >= DDZ_MAX_HAND) return 0;
    return (int)(h->lift[idx] + 0.5f);
}

static void hand_compute_layout(const WidgetHand* h, int* out_x0, int* out_y,
                                int* out_cw, int* out_ch, int* out_step)
{
    int cw = ui_dp(78);
    int ch = ui_dp(112);
    int step = ui_dp(36);
    int min_h_thresh = ui_dp(120);
    int min_ch = ui_dp(74);
    int max_step = ui_dp(38);
    int min_step = ui_dp(18);
    int pad10 = ui_dp(10);
    int pad16 = ui_dp(16);
    int pad4 = ui_dp(4);
    int total_w;

    if (h->area.h < min_h_thresh) {
        ch = h->area.h - pad10;
        if (ch < min_ch) ch = min_ch;
        cw = (ch * 70) / 100;
    }

    if (h->count > 1) {
        int max_span = h->area.w - cw - pad16;
        if (max_span < h->count - 1) max_span = h->count - 1;
        step = max_span / (h->count - 1);
        if (step > max_step) step = max_step;
        if (step < min_step) step = min_step;
    }

    total_w = (h->count > 0) ? (cw + (h->count - 1) * step) : 0;
    *out_x0 = h->area.x + (h->area.w - total_w) / 2;
    *out_y  = h->area.y + h->area.h - ch - pad4;
    *out_cw = cw;
    *out_ch = ch;
    *out_step = step;
}

static void hand_snap_lifts(WidgetHand* h)
{
    int i;
    int lift_px = 0;

    if (!h) return;
    if (h->count > 0) {
        int x0, cy, cw, ch, step;
        hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
        lift_px = hand_lift_distance(ch);
    }
    for (i = 0; i < h->count && i < DDZ_MAX_HAND; ++i) {
        h->lift[i] = h->selected[i] ? (float)lift_px : 0.0f;
    }
    for (; i < DDZ_MAX_HAND; ++i) {
        h->lift[i] = 0.0f;
    }
}

static void hand_sort_internal(WidgetHand* h)
{
    int rank_cnt[15];
    int i, j;

    if (!h || h->count <= 1) return;

    memset(rank_cnt, 0, sizeof(rank_cnt));
    for (i = 0; i < h->count; ++i) {
        int r = ddz_card_rank(h->cards[i]);
        if (r >= 0 && r < 15) ++rank_cnt[r];
    }

    for (i = 0; i < h->count - 1; ++i) {
        for (j = i + 1; j < h->count; ++j) {
            int a = h->cards[i];
            int b = h->cards[j];
            int ra = ddz_card_rank(a);
            int rb = ddz_card_rank(b);
            int swap = 0;

            if (h->sort_mode == 1) {
                /* Group mode: Rocket jokers & 4-of-a-kind bombs first, then 3, 2, 1 */
                int pa = (ra >= 13 && rank_cnt[13] == 1 && rank_cnt[14] == 1) ? 5 : rank_cnt[ra];
                int pb = (rb >= 13 && rank_cnt[13] == 1 && rank_cnt[14] == 1) ? 5 : rank_cnt[rb];
                if (pb > pa) swap = 1;
                else if (pb == pa && rb > ra) swap = 1;
                else if (pb == pa && rb == ra && ddz_card_suit(b) > ddz_card_suit(a)) swap = 1;
            } else {
                /* Standard descending rank mode */
                if (rb > ra) swap = 1;
                else if (rb == ra && ddz_card_suit(b) > ddz_card_suit(a)) swap = 1;
            }

            if (swap) {
                h->cards[i] = b;
                h->cards[j] = a;
            }
        }
    }
}

static void hand_update_bomb_state(WidgetHand* h)
{
    int sel[DDZ_MAX_HAND];
    int n = 0;
    DdzCombo combo;

    if (!h) return;
    h->is_bomb_selected = 0;
    h->is_rocket_selected = 0;

    n = widget_hand_get_selected(h, sel, DDZ_MAX_HAND);
    if (n >= 2 && ddz_identify_combo(sel, n, &combo)) {
        if (combo.type == DDZ_COMBO_BOMB) h->is_bomb_selected = 1;
        else if (combo.type == DDZ_COMBO_ROCKET) h->is_rocket_selected = 1;
    }
}

static void hand_reset_drag(WidgetHand* h)
{
    if (!h) return;
    h->dragging = 0;
    memset(h->drag_toggled, 0, sizeof(h->drag_toggled));
}

static void hand_reset_hover(WidgetHand* h)
{
    int i;
    if (!h) return;
    h->hover_idx = -1;
    h->has_mouse_pos = 0;
    for (i = 0; i < DDZ_MAX_HAND; ++i) {
        widget_hover_reset(&h->hover[i]);
    }
}

static void hand_set_hover_idx(WidgetHand* h, int new_idx, int mx, int my)
{
    int old_idx;
    if (!h) return;
    if (new_idx < 0 || new_idx >= h->count) new_idx = -1;

    if (new_idx >= 0) {
        widget_hover_set_pos(&h->hover[new_idx], mx, my);
    }
    if (h->hover_idx == new_idx) return;

    old_idx = h->hover_idx;
    if (old_idx >= 0 && old_idx < DDZ_MAX_HAND) {
        widget_hover_set(&h->hover[old_idx], 0);
    }
    if (new_idx >= 0) {
        widget_hover_set(&h->hover[new_idx], 1);
    }
    h->hover_idx = new_idx;
}

static int hand_hit_test(const WidgetHand* h, int px, int py)
{
    int x0, cy, cw, ch, step;
    int i;

    if (!h || h->count <= 0) return -1;

    hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
    /* Hit-test right-to-left so the topmost overlapping card receives the hit */
    for (i = h->count - 1; i >= 0; --i) {
        int lift = hand_card_lift(h, i);
        int rect_h = (h->anim_enabled && i == h->hover_idx && !h->selected[i]) ? (ch + lift) : ch;
        UiRect r = ui_rect_make(x0 + i * step, cy - lift, cw, rect_h);
        if (ui_rect_contains(&r, px, py)) {
            return i;
        }
    }
    return -1;
}

static void hand_update_hover(WidgetHand* h, int mx, int my)
{
    if (!h) return;
    h->last_mouse_x = mx;
    h->last_mouse_y = my;
    h->has_mouse_pos = 1;
    if (!h->anim_enabled || h->count <= 0) {
        hand_set_hover_idx(h, -1, mx, my);
        return;
    }
    hand_set_hover_idx(h, hand_hit_test(h, mx, my), mx, my);
}

void widget_hand_init(WidgetHand* h, UiRect area)
{
    if (!h) return;
    memset(h, 0, sizeof(*h));
    hand_reset_drag(h);
    hand_reset_hover(h);
    h->area = area;
    h->sort_mode = 0;
    h->anim_enabled = 1;
}

void widget_hand_set_area(WidgetHand* h, UiRect area)
{
    if (!h) return;
    h->area = area;
    hand_snap_lifts(h);
    if (h->anim_enabled && h->has_mouse_pos) {
        hand_update_hover(h, h->last_mouse_x, h->last_mouse_y);
    }
}

void widget_hand_set_anim_enabled(WidgetHand* h, int enabled)
{
    int flag = enabled ? 1 : 0;
    if (!h) return;
    if (h->anim_enabled == flag) return;
    h->anim_enabled = flag;
    if (!h->anim_enabled) {
        hand_reset_hover(h);
        hand_snap_lifts(h);
    }
    h->anim_ms = ui_time_now_ms();
}

void widget_hand_set_cards(WidgetHand* h, const int* cards, int count)
{
    int i;
    if (!h) return;
    if (count < 0) count = 0;
    if (count > DDZ_MAX_HAND) count = DDZ_MAX_HAND;

    h->count = count;
    for (i = 0; i < count; ++i) {
        h->cards[i] = cards ? cards[i] : 0;
        h->selected[i] = 0;
        h->lift[i] = 0.0f;
    }
    for (; i < DDZ_MAX_HAND; ++i) {
        h->lift[i] = 0.0f;
    }
    h->anim_ms = ui_time_now_ms();
    hand_reset_drag(h);
    hand_reset_hover(h);
    hand_sort_internal(h);
    h->is_bomb_selected = 0;
    h->is_rocket_selected = 0;
}

void widget_hand_toggle_sort(WidgetHand* h)
{
    int i;
    if (!h) return;
    h->sort_mode = !h->sort_mode;
    widget_hand_clear_selection(h);
    hand_reset_drag(h);
    hand_reset_hover(h);
    hand_sort_internal(h);
    /* 理牌后牌序变了, 旧的抬牌动画不能跟着下标走, 直接落回原位 */
    for (i = 0; i < DDZ_MAX_HAND; ++i) h->lift[i] = 0.0f;
    h->anim_ms = ui_time_now_ms();
}

void widget_hand_clear_selection(WidgetHand* h)
{
    int i;
    if (!h) return;
    for (i = 0; i < DDZ_MAX_HAND; ++i) {
        h->selected[i] = 0;
        if (!h->anim_enabled) {
            h->lift[i] = 0.0f;
        }
    }
    h->is_bomb_selected = 0;
    h->is_rocket_selected = 0;
}

void widget_hand_select_cards(WidgetHand* h, const int* cards, int count)
{
    int i, j;
    if (!h) return;
    widget_hand_clear_selection(h);
    if (!cards || count <= 0) return;

    for (i = 0; i < h->count; ++i) {
        for (j = 0; j < count; ++j) {
            if (h->cards[i] == cards[j]) {
                h->selected[i] = 1;
                break;
            }
        }
    }
    hand_update_bomb_state(h);
    if (!h->anim_enabled) {
        hand_snap_lifts(h);
    }
}

int widget_hand_get_selected(const WidgetHand* h, int* out, int cap)
{
    int i, n = 0;
    if (!h || !out || cap <= 0) return 0;
    for (i = 0; i < h->count && n < cap; ++i) {
        if (h->selected[i]) out[n++] = h->cards[i];
    }
    return n;
}

int widget_hand_get_card_rect(const WidgetHand* h, int card_id, UiRect* out_rect)
{
    int x0, cy, cw, ch, step;
    int i;

    if (!h || !out_rect || h->count <= 0) return 0;

    hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
    for (i = 0; i < h->count; ++i) {
        if (h->cards[i] == card_id) {
            *out_rect = ui_rect_make(x0 + i * step, cy - hand_card_lift(h, i), cw, ch);
            return 1;
        }
    }
    return 0;
}

int widget_hand_get_slot_rect(const WidgetHand* h, int index, UiRect* out_rect)
{
    int x0, cy, cw, ch, step;

    if (!h || !out_rect || index < 0 || index >= h->count) return 0;

    hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
    *out_rect = ui_rect_make(x0 + index * step, cy - hand_card_lift(h, index), cw, ch);
    return 1;
}

int widget_hand_handle(WidgetHand* h, const ExMessage* msg)
{
    if (!h || !msg) return 0;

    if (h->count <= 0) {
        hand_reset_drag(h);
        hand_reset_hover(h);
        return 0;
    }

    if (msg->message == WM_LBUTTONDOWN) {
        int idx = hand_hit_test(h, msg->x, msg->y);
        hand_reset_drag(h);
        h->dragging = 1;
        h->drag_prev_x = msg->x;
        h->drag_prev_y = msg->y;
        if (idx >= 0) {
            h->selected[idx] = !h->selected[idx];
            h->drag_toggled[idx] = 1;
            hand_update_bomb_state(h);
            if (!h->anim_enabled) {
                hand_snap_lifts(h);
            }
            hand_update_hover(h, msg->x, msg->y);
            return 1;
        }
        hand_update_hover(h, msg->x, msg->y);
        return 0;
    }

    if (msg->message == WM_MOUSEMOVE) {
        hand_update_hover(h, msg->x, msg->y);
        if (!msg->lbutton) {
            hand_reset_drag(h);
            return 0;
        }
        if (h->dragging) {
            int x0 = h->drag_prev_x;
            int y0 = h->drag_prev_y;
            int x1 = msg->x;
            int y1 = msg->y;
            int dx = x1 - x0;
            int dy = y1 - y0;
            int adx = (dx >= 0) ? dx : -dx;
            int ady = (dy >= 0) ? dy : -dy;
            int dist = (adx > ady) ? adx : ady;
            int step_px = ui_dp_min1(8);
            int steps = (dist / step_px) + 1;
            int s;
            int changed = 0;

            for (s = 1; s <= steps; ++s) {
                int sx = x0 + (dx * s) / steps;
                int sy = y0 + (dy * s) / steps;
                int idx = hand_hit_test(h, sx, sy);
                if (idx >= 0 && !h->drag_toggled[idx]) {
                    h->drag_toggled[idx] = 1;
                    h->selected[idx] = !h->selected[idx];
                    changed = 1;
                }
            }

            h->drag_prev_x = x1;
            h->drag_prev_y = y1;
            if (changed) {
                hand_update_bomb_state(h);
                if (!h->anim_enabled) {
                    hand_snap_lifts(h);
                }
                return 1;
            }
        }
        return 0;
    }

    if (msg->message == WM_LBUTTONUP) {
        hand_reset_drag(h);
        hand_update_hover(h, msg->x, msg->y);
        return 0;
    }

    return 0;
}

void widget_hand_tick(WidgetHand* h)
{
    double now;
    double elapsed;
    int select_lift_px;
    int hover_lift_px;
    int i;
    float k_lift;

    if (!h) return;

    if (!h->anim_enabled) {
        hand_reset_hover(h);
        hand_snap_lifts(h);
        h->anim_ms = ui_time_now_ms();
        return;
    }

    now = ui_time_now_ms();
    if (h->anim_ms <= 0.0) {
        h->anim_ms = now;
        return;
    }
    elapsed = now - h->anim_ms;
    h->anim_ms = now;
    if (elapsed <= 0.0) return;
    if (elapsed > 120.0) elapsed = 120.0; /* 窗口卡顿后不要"跳帧" */

    if (h->count <= 0) {
        hand_reset_hover(h);
        for (i = 0; i < DDZ_MAX_HAND; ++i) {
            h->lift[i] = 0.0f;
        }
        return;
    }

    if (h->hover_idx >= 0 || h->has_mouse_pos) {
        HWND hwnd = GetHWnd();
        POINT pt;
        UiRenderState rs;
        if (hwnd && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
            ui_render_get_state(&rs);
            if (rs.viewport_w > 0 && rs.viewport_h > 0 &&
                (pt.x < rs.viewport_x || pt.x >= rs.viewport_x + rs.viewport_w ||
                 pt.y < rs.viewport_y || pt.y >= rs.viewport_y + rs.viewport_h)) {
                hand_set_hover_idx(h, -1, 0, 0);
                h->has_mouse_pos = 0;
            }
        }
        if (h->hover_idx >= 0 && h->has_mouse_pos) {
            hand_update_hover(h, h->last_mouse_x, h->last_mouse_y);
        }
    }

    {
        int x0, cy, cw, ch, step;
        hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
        select_lift_px = hand_lift_distance(ch);
        hover_lift_px = hand_hover_lift_distance(ch);
    }

    /* 与帧率无关的指数趋近: 选中抬起与未选中悬停浮起 */
    k_lift = (float)(elapsed / (elapsed + (double)HAND_LIFT_TAU));
    for (i = 0; i < h->count; ++i) {
        float target_lift = h->selected[i]
                          ? (float)select_lift_px
                          : ((i == h->hover_idx) ? (float)hover_lift_px : 0.0f);
        float diff_lift = target_lift - h->lift[i];

        if (diff_lift > -0.4f && diff_lift < 0.4f) {
            h->lift[i] = target_lift;
        } else {
            h->lift[i] += diff_lift * k_lift;
        }
    }
    for (; i < DDZ_MAX_HAND; ++i) {
        h->lift[i] = 0.0f;
    }
}

void widget_hand_draw_prefix(const WidgetHand* h, int visible_count)
{
    int x0, cy, cw, ch, step;
    int i;

    if (!h) return;

    if (h->count <= 0) {
        ui_draw_text_rect(&h->area, L"等待发牌...", UI_COL_TEXT_MUTED, 18, 0,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    if (visible_count < 0) visible_count = 0;
    if (visible_count > h->count) visible_count = h->count;
    if (visible_count <= 0) return;

    hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);

    if (visible_count == h->count && (h->is_bomb_selected || h->is_rocket_selected)) {
        int badge_w = ui_dp(180);
        int badge_h = ui_dp(24);
        int badge_y = cy - hand_lift_distance(ch) - badge_h - ui_dp(4);
        UiRect badge;
        const wchar_t* txt = h->is_rocket_selected ? L"★ 王炸牌型 ★" : L"★ 炸弹牌型 ★";

        if (badge_y < 0) badge_y = 0;
        badge = ui_rect_make(h->area.x + (h->area.w - badge_w) / 2, badge_y, badge_w, badge_h);
        ui_draw_panel_box(&badge, RGB(156, 26, 54), RGB(255, 212, 0), 12);
        ui_draw_text_rect(&badge, txt, RGB(255, 245, 195), 15, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    {
        double now = ui_time_now_ms();
        for (i = 0; i < visible_count; ++i) {
            int vis = CARD_VIS_NORMAL;
            float glow = (h->anim_enabled && visible_count == h->count && h->hover[i].has_hover_pos)
                       ? widget_hover_eval(&h->hover[i], h->anim_enabled, now)
                       : 0.0f;
            if (h->selected[i]) {
                if (h->is_bomb_selected || h->is_rocket_selected) {
                    vis = CARD_VIS_BOMB_HIGHLIGHT;
                } else if (!h->anim_enabled) {
                    vis = CARD_VIS_SELECTED_DIM;
                }
            }
            widget_card_draw_ex(h->cards[i], x0 + i * step, cy - hand_card_lift(h, i),
                                cw, ch, vis, h->hover[i].hover_x, h->hover[i].hover_y, glow);
        }
    }
}

void widget_hand_draw(const WidgetHand* h)
{
    widget_hand_draw_prefix(h, h ? h->count : 0);
}
