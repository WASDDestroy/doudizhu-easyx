#include "widget_card.h"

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

static void card_apply_radial_brightness(int x, int y, int w, int h,
                                         COLORREF base_col,
                                         int glow_x, int glow_y, float max_boost)
{
    DWORD* buf;
    int buf_w;
    int buf_h;
    int ix0, iy0, ix1, iy1;
    int br, bg, bb;
    DWORD bg_px;
    float radius;
    float r_sq;
    float inv_r_sq;
    int px, py;

    if (w <= 2 || h <= 2 || max_boost <= 0.1f) return;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();
    if (!buf || buf_w <= 0 || buf_h <= 0) return;

    GdiFlush();

    ix0 = x + 1;
    iy0 = y + 1;
    ix1 = x + w - 1;
    iy1 = y + h - 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > buf_w - 1) ix1 = buf_w - 1;
    if (iy1 > buf_h - 1) iy1 = buf_h - 1;
    if (ix0 > ix1 || iy0 > iy1) return;

    br = (int)GetRValue(base_col);
    bg = (int)GetGValue(base_col);
    bb = (int)GetBValue(base_col);
    bg_px = ((DWORD)br << 16) | ((DWORD)bg << 8) | (DWORD)bb;

    radius = (float)h * 0.72f;
    if (radius < 54.0f) radius = 54.0f;
    if (radius > 112.0f) radius = 112.0f;
    r_sq = radius * radius;
    inv_r_sq = 1.0f / r_sq;

    for (py = iy0; py <= iy1; ++py) {
        DWORD* row = buf + py * buf_w;
        float dy = (float)(py - glow_y);
        float dy_sq = dy * dy;

        if (dy_sq >= r_sq) continue;

        for (px = ix0; px <= ix1; ++px) {
            float dx = (float)(px - glow_x);
            float d_sq = dx * dx + dy_sq;
            float u;
            int delta;
            int rr, gg, bl;

            if (d_sq >= r_sq) continue;

            if (px < x + 4 && py < y + 4) {
                int cx = (x + 4) - px;
                int cy = (y + 4) - py;
                if (cx * cx + cy * cy > 16) continue;
            } else if (px > x + w - 4 && py < y + 4) {
                int cx = px - (x + w - 4);
                int cy = (y + 4) - py;
                if (cx * cx + cy * cy > 16) continue;
            } else if (px < x + 4 && py > y + h - 4) {
                int cx = (x + 4) - px;
                int cy = py - (y + h - 4);
                if (cx * cx + cy * cy > 16) continue;
            } else if (px > x + w - 4 && py > y + h - 4) {
                int cx = px - (x + w - 4);
                int cy = py - (y + h - 4);
                if (cx * cx + cy * cy > 16) continue;
            }

            if ((row[px] & 0x00FFFFFFUL) != bg_px) continue;

            u = 1.0f - d_sq * inv_r_sq;
            delta = (int)(max_boost * (u * u) + 0.5f);
            if (delta <= 0) continue;

            rr = br + delta;
            gg = bg + delta;
            bl = bb + delta;
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bl > 255) bl = 255;

            row[px] = (row[px] & 0xFF000000UL) |
                      ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
        }
    }
}

void widget_card_draw_ex(int card_id, int x, int y, int w, int h, int vis_state,
                         int glow_x, int glow_y, float glow_alpha)
{
    COLORREF bg_col;
    COLORREF bdr_col;
    COLORREF ink_col;
    float max_boost = 0.0f;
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

    if (glow_alpha > 0.001f) {
        max_boost = glow_alpha * 38.0f;
    }

    setfillcolor(bg_col);
    setlinecolor(bdr_col);
    setlinestyle(PS_SOLID, (vis_state == CARD_VIS_BOMB_HIGHLIGHT) ? 2 : 1);
    fillroundrect(x, y, x + w, y + h, 8, 8);

    if (max_boost > 0.1f) {
        card_apply_radial_brightness(x, y, w, h, bg_col,
                                     glow_x, glow_y, max_boost);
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
