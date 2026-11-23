#include "widget_hand.h"
#include "widget_card.h"
#include "ddz_rules.h"

#include <string.h>

static void hand_compute_layout(const WidgetHand* h, int* out_x0, int* out_y,
                                int* out_cw, int* out_ch, int* out_step)
{
    int cw = 78;
    int ch = 112;
    int step = 36;
    int total_w;

    if (h->area.h < 120) {
        ch = h->area.h - 10;
        if (ch < 74) ch = 74;
        cw = (ch * 70) / 100;
    }

    if (h->count > 1) {
        int max_span = h->area.w - cw - 16;
        if (max_span < h->count - 1) max_span = h->count - 1;
        step = max_span / (h->count - 1);
        if (step > 38) step = 38;
        if (step < 18) step = 18;
    }

    total_w = (h->count > 0) ? (cw + (h->count - 1) * step) : 0;
    *out_x0 = h->area.x + (h->area.w - total_w) / 2;
    *out_y  = h->area.y + h->area.h - ch - 4;
    *out_cw = cw;
    *out_ch = ch;
    *out_step = step;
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

void widget_hand_init(WidgetHand* h, UiRect area)
{
    if (!h) return;
    memset(h, 0, sizeof(*h));
    h->area = area;
    h->sort_mode = 0;
}

void widget_hand_set_area(WidgetHand* h, UiRect area)
{
    if (!h) return;
    h->area = area;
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
    }
    hand_sort_internal(h);
    h->is_bomb_selected = 0;
    h->is_rocket_selected = 0;
}

void widget_hand_toggle_sort(WidgetHand* h)
{
    if (!h) return;
    h->sort_mode = !h->sort_mode;
    widget_hand_clear_selection(h);
    hand_sort_internal(h);
}

void widget_hand_clear_selection(WidgetHand* h)
{
    int i;
    if (!h) return;
    for (i = 0; i < DDZ_MAX_HAND; ++i) h->selected[i] = 0;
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

int widget_hand_handle(WidgetHand* h, const ExMessage* msg)
{
    int x0, cy, cw, ch, step;
    int i;

    if (!h || !msg || h->count <= 0) return 0;

    if (msg->message == WM_LBUTTONDOWN) {
        hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);
        /* Hit-test right-to-left so the topmost overlapping card receives the click */
        for (i = h->count - 1; i >= 0; --i) {
            UiRect r = ui_rect_make(x0 + i * step, cy, cw, ch);
            if (ui_rect_contains(&r, msg->x, msg->y)) {
                h->selected[i] = !h->selected[i];
                hand_update_bomb_state(h);
                return 1;
            }
        }
    }
    return 0;
}

void widget_hand_draw(const WidgetHand* h)
{
    int x0, cy, cw, ch, step;
    int i;

    if (!h) return;

    if (h->count <= 0) {
        ui_draw_text_rect(&h->area, L"等待发牌...", UI_COL_TEXT_MUTED, 18, 0,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    hand_compute_layout(h, &x0, &cy, &cw, &ch, &step);

    if (h->is_bomb_selected || h->is_rocket_selected) {
        UiRect badge = ui_rect_make(h->area.x + h->area.w / 2 - 90, cy - 30, 180, 24);
        const wchar_t* txt = h->is_rocket_selected ? L"★ 王炸牌型 ★" : L"★ 炸弹牌型 ★";
        ui_draw_panel_box(&badge, RGB(156, 26, 54), RGB(255, 212, 0), 12);
        ui_draw_text_rect(&badge, txt, RGB(255, 245, 195), 15, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    for (i = 0; i < h->count; ++i) {
        int vis = CARD_VIS_NORMAL;
        if (h->selected[i]) {
            if (h->is_bomb_selected || h->is_rocket_selected) {
                vis = CARD_VIS_BOMB_HIGHLIGHT;
            } else {
                vis = CARD_VIS_SELECTED_DIM;
            }
        }
        widget_card_draw(h->cards[i], x0 + i * step, cy, cw, ch, vis);
    }
}
