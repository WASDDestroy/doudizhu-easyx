#include "widget_card.h"
#include "widget_glow.h"

#define CARD_GLOW_ALPHA_PEAK  1.0f
#define CARD_GLOW_RAD_H_SCALE 0.72f
#define CARD_GLOW_RAD_MIN     54.0f
#define CARD_GLOW_RAD_MAX     112.0f

static IMAGE g_card_back_img;
static int   g_card_back_valid = 0;
static IMAGE g_card_face_imgs[DDZ_NUM_CARDS];
static int   g_card_face_valid[DDZ_NUM_CARDS];

static int load_card_image_file(IMAGE* dst, const wchar_t* wpath)
{
    IMAGE tmp;
    if (!dst || !wpath || !*wpath) return 0;
    if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) return 0;
    if (loadimage(&tmp, wpath) != 0) return 0;
    if (tmp.getwidth() <= 0 || tmp.getheight() <= 0) return 0;
    *dst = tmp;
    return 1;
}

static int draw_card_image_stretched(IMAGE* img, int x, int y, int w, int h, int round_ell_px)
{
    HDC  dst_dc;
    HDC  src_dc;
    int  sw;
    int  sh;
    int  saved;
    HRGN rgn = NULL;

    if (!img || w <= 0 || h <= 0) return 0;
    dst_dc = GetImageHDC(GetWorkingImage());
    src_dc = GetImageHDC(img);
    sw = img->getwidth();
    sh = img->getheight();
    if (!dst_dc || !src_dc || sw <= 0 || sh <= 0) return 0;

    saved = SaveDC(dst_dc);
    if (round_ell_px > 0) {
        rgn = CreateRoundRectRgn(x, y, x + w + 1, y + h + 1, round_ell_px, round_ell_px);
        if (rgn) {
            ExtSelectClipRgn(dst_dc, rgn, RGN_AND);
        }
    }

    SetStretchBltMode(dst_dc, HALFTONE);
    SetBrushOrgEx(dst_dc, 0, 0, NULL);
    StretchBlt(dst_dc, x, y, w, h, src_dc, 0, 0, sw, sh, SRCCOPY);

    if (saved) RestoreDC(dst_dc, saved);
    if (rgn) DeleteObject(rgn);
    return 1;
}

static void darken_card_rect_pixels(int x, int y, int w, int h, int corner_r)
{
    DWORD* buf;
    int    buf_w;
    int    buf_h;
    int    ox0, oy0, ox1, oy1;
    int    x0, y0, x1, y1;
    int    cr_sq;
    int    px, py;

    if (w <= 0 || h <= 0) return;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();
    if (!buf || buf_w <= 0 || buf_h <= 0) return;

    GdiFlush();

    ox0 = x;
    oy0 = y;
    ox1 = x + w - 1;
    oy1 = y + h - 1;

    x0 = ox0;
    y0 = oy0;
    x1 = ox1;
    y1 = oy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > buf_w - 1) x1 = buf_w - 1;
    if (y1 > buf_h - 1) y1 = buf_h - 1;
    if (x0 > x1 || y0 > y1) return;

    if (corner_r > w / 2) corner_r = w / 2;
    if (corner_r > h / 2) corner_r = h / 2;
    if (corner_r < 0) corner_r = 0;
    cr_sq = corner_r * corner_r;

    for (py = y0; py <= y1; ++py) {
        DWORD* row = buf + py * buf_w;
        for (px = x0; px <= x1; ++px) {
            DWORD p;
            int sr, sg, sb;
            int rr, gg, bl;

            if (corner_r > 0) {
                if (px < ox0 + corner_r && py < oy0 + corner_r) {
                    int cx = (ox0 + corner_r) - px;
                    int cy = (oy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ox1 - corner_r && py < oy0 + corner_r) {
                    int cx = px - (ox1 - corner_r);
                    int cy = (oy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px < ox0 + corner_r && py > oy1 - corner_r) {
                    int cx = (ox0 + corner_r) - px;
                    int cy = py - (oy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ox1 - corner_r && py > oy1 - corner_r) {
                    int cx = px - (ox1 - corner_r);
                    int cy = py - (oy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                }
            }

            p = row[px];
            sr = (int)((p >> 16) & 0xFF);
            sg = (int)((p >> 8) & 0xFF);
            sb = (int)(p & 0xFF);
            rr = (sr * 156) >> 8;
            gg = (sg * 162) >> 8;
            bl = (sb * 174) >> 8;
            row[px] = (p & 0xFF000000UL) |
                      ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
        }
    }
}

int widget_card_set_back_image(const wchar_t* wpath)
{
    if (!load_card_image_file(&g_card_back_img, wpath)) {
        return 0;
    }
    g_card_back_valid = 1;
    return 1;
}

int widget_card_set_face_image(int card_id, const wchar_t* wpath)
{
    if (card_id < 0 || card_id >= DDZ_NUM_CARDS) return 0;
    if (!load_card_image_file(&g_card_face_imgs[card_id], wpath)) {
        return 0;
    }
    g_card_face_valid[card_id] = 1;
    return 1;
}

void widget_card_clear_custom_images(void)
{
    int i;
    g_card_back_valid = 0;
    Resize(&g_card_back_img, 0, 0);
    for (i = 0; i < DDZ_NUM_CARDS; ++i) {
        g_card_face_valid[i] = 0;
        Resize(&g_card_face_imgs[i], 0, 0);
    }
}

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
    int w_dp = ui_px_to_dp(w);
    int h_dp = ui_px_to_dp(h);

    if (vis_state == CARD_VIS_BACK || card_id < 0 || card_id >= DDZ_NUM_CARDS) {
        if (g_card_back_valid && w > 0 && h > 0) {
            int r7 = ui_dp(7);
            if (draw_card_image_stretched(&g_card_back_img, x, y, w, h, r7)) {
                setlinecolor(RGB(215, 224, 240));
                setlinestyle(PS_SOLID, ui_dp_min1(1));
                roundrect(x, y, x + w, y + h, r7, r7);
                return;
            }
        }
        UiRect outer = ui_rect_make(x, y, w, h);
        int pad5 = ui_dp(5);
        ui_draw_panel_box(&outer, UI_COL_CARD_BACK_OUT, RGB(215, 224, 240), 7);
        if (w_dp > 16 && h_dp > 20 && w > pad5 * 2 && h > pad5 * 2) {
            UiRect inner = ui_rect_make(x + pad5, y + pad5, w - pad5 * 2, h - pad5 * 2);
            ui_draw_panel_box(&inner, UI_COL_CARD_BACK_IN, UI_COL_ACCENT, 4);
            if (w_dp >= 46 && h_dp >= 64) {
                ui_draw_text_rect(&inner, L"斗", RGB(230, 200, 120),
                                  (w_dp >= 64) ? 22 : 16, 1,
                                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        return;
    }

    if (g_card_face_valid[card_id] && w > 0 && h > 0) {
        int r8 = ui_dp(8);
        if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
            int o3 = ui_dp_min1(3);
            int o1 = ui_dp_min1(1);
            int r10 = ui_dp(10);
            int r9 = ui_dp(9);
            int lw2 = ui_dp_min1(2);
            setfillcolor(RGB(255, 46, 99));
            setlinecolor(RGB(255, 46, 99));
            setlinestyle(PS_SOLID, lw2);
            fillroundrect(x - o3, y - o3, x + w + o3, y + h + o3, r10, r10);

            setfillcolor(RGB(0, 210, 235));
            setlinecolor(RGB(0, 210, 235));
            setlinestyle(PS_SOLID, lw2);
            roundrect(x - o1, y - o1, x + w + o1, y + h + o1, r9, r9);
        }

        if (draw_card_image_stretched(&g_card_face_imgs[card_id], x, y, w, h, r8)) {
            if (vis_state == CARD_VIS_SELECTED_DIM) {
                darken_card_rect_pixels(x, y, w, h, r8 / 2);
                setlinecolor(UI_COL_CARD_DIM_BDR);
                setlinestyle(PS_SOLID, ui_dp_min1(1));
                roundrect(x, y, x + w, y + h, r8, r8);
            } else if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
                int o3 = ui_dp_min1(3);
                int r6 = ui_dp(6);
                setlinecolor(RGB(255, 205, 0));
                setlinestyle(PS_SOLID, ui_dp_min1(2));
                roundrect(x, y, x + w, y + h, r8, r8);

                setlinecolor(RGB(255, 140, 0));
                setlinestyle(PS_SOLID, ui_dp_min1(1));
                roundrect(x + o3, y + o3, x + w - o3, y + h - o3, r6, r6);
            } else {
                setlinecolor(UI_COL_CARD_BORDER);
                setlinestyle(PS_SOLID, ui_dp_min1(1));
                roundrect(x, y, x + w, y + h, r8, r8);
            }
            return;
        }
    }

    if (glow_alpha < 0.0f) glow_alpha = 0.0f;
    if (glow_alpha > 1.0f) glow_alpha = 1.0f;

    rank = ddz_card_rank(card_id);
    suit = ddz_card_suit(card_id);
    is_joker = ddz_card_is_joker(card_id);
    is_red = (suit == 1 || suit == 2 || card_id == DDZ_CARD_JOKER_BIG);

    if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
        int o3 = ui_dp_min1(3);
        int o1 = ui_dp_min1(1);
        int r10 = ui_dp(10);
        int r9 = ui_dp(9);
        int lw2 = ui_dp_min1(2);
        /* Static multi-color highlight for bomb / rocket selection */
        setfillcolor(RGB(255, 46, 99));
        setlinecolor(RGB(255, 46, 99));
        setlinestyle(PS_SOLID, lw2);
        fillroundrect(x - o3, y - o3, x + w + o3, y + h + o3, r10, r10);

        setfillcolor(RGB(0, 210, 235));
        setlinecolor(RGB(0, 210, 235));
        setlinestyle(PS_SOLID, lw2);
        roundrect(x - o1, y - o1, x + w + o1, y + h + o1, r9, r9);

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

    {
        int r8 = ui_dp(8);
        setfillcolor(bg_col);
        setlinecolor(bdr_col);
        setlinestyle(PS_SOLID, (vis_state == CARD_VIS_BOMB_HIGHLIGHT) ? ui_dp_min1(2) : ui_dp_min1(1));
        fillroundrect(x, y, x + w, y + h, r8, r8);
    }

    if (glow_alpha > 0.001f && w > 2 && h > 2) {
        UiRect inner_r = ui_rect_make(x + 1, y + 1, w - 2, h - 2);
        WidgetGlowParams gp;
        float rad = (float)h * CARD_GLOW_RAD_H_SCALE;
        float min_rad = ui_dp_f(CARD_GLOW_RAD_MIN);
        float max_rad = ui_dp_f(CARD_GLOW_RAD_MAX);
        if (rad < min_rad) rad = min_rad;
        if (rad > max_rad) rad = max_rad;

        widget_glow_params_init(&gp, glow_alpha * CARD_GLOW_ALPHA_PEAK);
        gp.corner_r = ui_dp(3);
        gp.inclusive_end = 1;
        gp.radius = rad;
        gp.match_count = 1;
        gp.match_cols[0] = bg_col;
        widget_glow_apply_rect(&inner_r, glow_x, glow_y, &gp);
    }

    if (vis_state == CARD_VIS_BOMB_HIGHLIGHT) {
        int o3 = ui_dp_min1(3);
        int r6 = ui_dp(6);
        setlinecolor(RGB(255, 140, 0));
        setlinestyle(PS_SOLID, ui_dp_min1(1));
        roundrect(x + o3, y + o3, x + w - o3, y + h - o3, r6, r6);
    }

    font_rank = (h_dp >= 96) ? 20 : (h_dp >= 72 ? 17 : 15);
    font_suit = (h_dp >= 96) ? 18 : (h_dp >= 72 ? 15 : 13);

    if (is_joker) {
        UiRect top_r = ui_rect_make(x + ui_dp(4), y + ui_dp(5), ui_dp(22), ui_dp(40));
        const wchar_t* jlabel = (card_id == DDZ_CARD_JOKER_BIG) ? L"大\n王" : L"小\n王";
        ui_draw_text_rect(&top_r, jlabel, ink_col, (h_dp >= 84) ? 15 : 13, 1,
                          DT_CENTER | DT_TOP);

        if (w_dp >= 54 && h_dp >= 72) {
            UiRect mid_r = ui_rect_make(x + ui_dp(8), y + h / 2 - ui_dp(14),
                                        w - ui_dp(16), ui_dp(32));
            ui_draw_text_rect(&mid_r, (card_id == DDZ_CARD_JOKER_BIG) ? L"★" : L"☆",
                              ink_col, (h_dp >= 96) ? 26 : 20, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    } else {
        int pad4 = ui_dp(4);
        int cw24 = ui_dp(24);
        int rh = ui_dp(font_rank + 2);
        int sh = ui_dp(font_suit + 2);
        UiRect r_rect = ui_rect_make(x + pad4, y + pad4, cw24, rh);
        UiRect s_rect = ui_rect_make(x + pad4, y + pad4 + ui_dp(font_rank), cw24, sh);
        const wchar_t* rstr = card_rank_str(rank);
        const wchar_t* sstr = card_suit_str(suit);

        ui_draw_text_rect(&r_rect, rstr, ink_col, font_rank, 1,
                          DT_CENTER | DT_TOP | DT_SINGLELINE);
        ui_draw_text_rect(&s_rect, sstr, ink_col, font_suit, 0,
                          DT_CENTER | DT_TOP | DT_SINGLELINE);

        if (w_dp >= 58 && h_dp >= 80) {
            UiRect big_s = ui_rect_make(x + ui_dp(12), y + h / 2 - ui_dp(12),
                                        w - ui_dp(20), ui_dp(32));
            ui_draw_text_rect(&big_s, sstr, ink_col, (h_dp >= 96) ? 28 : 22, 0,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void widget_card_draw(int card_id, int x, int y, int w, int h, int vis_state)
{
    widget_card_draw_ex(card_id, x, y, w, h, vis_state, 0, 0, 0.0f);
}
