#include "widget_card.h"
#include "widget_glow.h"

#define CARD_GLOW_ALPHA_PEAK  1.0f
#define CARD_GLOW_RAD_H_SCALE 0.72f
#define CARD_GLOW_RAD_MIN     54.0f
#define CARD_GLOW_RAD_MAX     112.0f

static const wchar_t* card_rank_str(int rank)
{
    switch (rank) {
    case 0:  return L"3";
    case 1:  return L"4";
    case 2:  return L"5";
    case 3:  return L"6";
    case 4:  return L"7";
    case 5:  return L"8";
    case 6:  return L"9";
    case 7:  return L"10";
    case 8:  return L"J";
    case 9:  return L"Q";
    case 10: return L"K";
    case 11: return L"A";
    case 12: return L"2";
    case 13: return L"小王";
    case 14: return L"大王";
    default: return L"?";
    }
}

static const wchar_t* card_suit_str(int suit)
{
    switch (suit) {
    case 0: return L"\u2663"; /* ♣ */
    case 1: return L"\u2666"; /* ♦ */
    case 2: return L"\u2665"; /* ♥ */
    case 3: return L"\u2660"; /* ♠ */
    default: return L"";
    }
}

void widget_card_draw_ex(int card_id, int x, int y, int w, int h, int vis_state,
                         int glow_x, int glow_y, float glow_alpha)
{
    COLORREF bg_col;
    COLORREF bdr_col;
    COLORREF ink_col;
    int rank;
    int suit;
    int is_red;
    int is_joker;
    int font_rank;
    int font_suit;

    if (vis_state == CARD_VIS_BACK || card_id < 0 || card_id >= DDZ_NUM_CARDS) {
        UiRect outer = ui_rect_make(x, y, w, h);
        ui_draw_panel_box(&outer, UI_COL_CARD_BACK_OUT, RGB(215, 224, 240), 7);
        if (w > 16 && h > 20) {
            UiRect inner = ui_rect_make(x + 5, y + 5, w - 10, h - 10);
            ui_draw_panel_box(&inner, UI_COL_CARD_BACK_IN, UI_COL_ACCENT, 4);
            if (w >= 46 && h >= 64) {
                ui_draw_text_rect(&inner, L"斗", RGB(230, 200, 120),
                                  (w >= 64) ? 22 : 16, 1,
                                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        return;
    }

    if (glow_alpha < 0.0f) glow_alpha = 0.0f;
    if (glow_alpha > 1.0f) glow_alpha = 1.0f;

    rank = ddz_card_rank(card_id);
    suit = ddz_card_suit(card_id);
    is_joker = ddz_card_is_joker(card_id);
    is_red = (suit == 1 || suit == 2 || card_id == DDZ_CARD_JOKER_BIG);

    if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
        /* Static multi-color highlight for bomb / rocket selection */
        setfillcolor(RGB(255, 46, 99));
        setlinecolor(RGB(255, 46, 99));
        setlinestyle(PS_SOLID, 2);
        fillroundrect(x - 3, y - 3, x + w + 3, y + h + 3, 10, 10);

        setfillcolor(RGB(0, 210, 235));
        setlinecolor(RGB(0, 210, 235));
        setlinestyle(PS_SOLID, 2);
        roundrect(x - 1, y - 1, x + w + 1, y + h + 1, 9, 9);

        bg_col = UI_COL_CARD_BOMB_BG;
        bdr_col = RGB(255, 205, 0);
        ink_col = is_red ? RGB(205, 24, 42) : RGB(24, 28, 42);
    } else if (vis_state == CARD_VIS_SELECTED_DIM) {
        /* Dimmed visual treatment for normal selected cards */
        bg_col = UI_COL_CARD_DIM_BG;
        bdr_col = UI_COL_CARD_DIM_BDR;
        ink_col = is_red ? RGB(132, 44, 48) : RGB(46, 52, 62);
    } else {
        bg_col = UI_COL_CARD_BG;
        bdr_col = UI_COL_CARD_BORDER;
        ink_col = is_red ? UI_COL_CARD_RED : UI_COL_CARD_BLACK;
    }

    setfillcolor(bg_col);
    setlinecolor(bdr_col);
    setlinestyle(PS_SOLID, (vis_state == CARD_VIS_BOMB_HIGHLIGHT) ? 2 : 1);
    fillroundrect(x, y, x + w, y + h, 8, 8);

    if (glow_alpha > 0.001f && w > 2 && h > 2) {
        UiRect inner_r = ui_rect_make(x + 1, y + 1, w - 2, h - 2);
        WidgetGlowParams gp;
        float rad = (float)h * CARD_GLOW_RAD_H_SCALE;
        if (rad < CARD_GLOW_RAD_MIN) rad = CARD_GLOW_RAD_MIN;
        if (rad > CARD_GLOW_RAD_MAX) rad = CARD_GLOW_RAD_MAX;

        widget_glow_params_init(&gp, glow_alpha * CARD_GLOW_ALPHA_PEAK);
        gp.corner_r = 3;
        gp.inclusive_end = 1;
        gp.radius = rad;
        gp.match_count = 1;
        gp.match_cols[0] = bg_col;
        widget_glow_apply_rect(&inner_r, glow_x, glow_y, &gp);
    }

    if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
        setlinecolor(RGB(255, 140, 0));
        setlinestyle(PS_SOLID, 1);
        roundrect(x + 3, y + 3, x + w - 3, y + h - 3, 6, 6);
    }

    font_rank = (h >= 96) ? 20 : (h >= 72 ? 17 : 15);
    font_suit = (h >= 96) ? 18 : (h >= 72 ? 15 : 13);

    if (is_joker) {
        UiRect top_r = ui_rect_make(x + 4, y + 5, 22, 40);
        const wchar_t* jlabel = (card_id == DDZ_CARD_JOKER_BIG) ? L"大\n王" : L"小\n王";
        ui_draw_text_rect(&top_r, jlabel, ink_col, (h >= 84) ? 15 : 13, 1,
                          DT_CENTER | DT_TOP);

        if (w >= 54 && h >= 72) {
            UiRect mid_r = ui_rect_make(x + 8, y + h / 2 - 14, w - 16, 32);
            ui_draw_text_rect(&mid_r, (card_id == DDZ_CARD_JOKER_BIG) ? L"★" : L"☆",
                              ink_col, (h >= 96) ? 26 : 20, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    } else {
        UiRect r_rect = ui_rect_make(x + 4, y + 4, 24, font_rank + 2);
        UiRect s_rect = ui_rect_make(x + 4, y + 4 + font_rank, 24, font_suit + 2);
        const wchar_t* rstr = card_rank_str(rank);
        const wchar_t* sstr = card_suit_str(suit);

        ui_draw_text_rect(&r_rect, rstr, ink_col, font_rank, 1,
                          DT_CENTER | DT_TOP | DT_SINGLELINE);
        ui_draw_text_rect(&s_rect, sstr, ink_col, font_suit, 0,
                          DT_CENTER | DT_TOP | DT_SINGLELINE);

        if (w >= 58 && h >= 80) {
            UiRect big_s = ui_rect_make(x + 12, y + h / 2 - 12, w - 20, 32);
            ui_draw_text_rect(&big_s, sstr, ink_col, (h >= 96) ? 28 : 22, 0,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void widget_card_draw(int card_id, int x, int y, int w, int h, int vis_state)
{
    widget_card_draw_ex(card_id, x, y, w, h, vis_state, 0, 0, 0.0f);
}
