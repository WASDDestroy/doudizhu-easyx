#include "scaffold_game.h"

#include <stdint.h>
#include <string.h>

static IMAGE g_table_bg_img;
static int   g_table_bg_valid = 0;

int game_scaffold_set_bg_image(const wchar_t* wpath)
{
    IMAGE tmp;
    if (!wpath || !*wpath) return 0;
    if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) return 0;
    if (loadimage(&tmp, wpath) != 0) return 0;
    if (tmp.getwidth() <= 0 || tmp.getheight() <= 0) return 0;
    g_table_bg_img = tmp;
    g_table_bg_valid = 1;
    return 1;
}

void game_scaffold_clear_bg_image(void)
{
    g_table_bg_valid = 0;
    Resize(&g_table_bg_img, 0, 0);
}

void game_scaffold_layout(GameScaffold* gs, int win_w, int win_h)
{
    int cx;
    int max_area_w = ui_dp(1760);
    int area_w = (win_w > max_area_w) ? max_area_w : win_w;
    int area_x = (win_w - area_w) / 2;
    int area_r = area_x + area_w;
    int win_h_dp = ui_px_to_dp(win_h);
    int compact = (win_h_dp < 660) ? 1 : 0;
    int pad18 = ui_dp(18);
    int av_w = ui_dp(compact ? 130 : 138);
    int av_h = ui_dp(compact ? 156 : 182);
    int self_av_w = ui_dp(compact ? 196 : 218);
    int self_av_h = ui_dp(compact ? 108 : 124);
    int hand_h;
    int hand_y;
    int act_y;
    int act_h;
    int self_played_y;
    int self_played_h;
    int banner_y;
    int banner_h;
    int timer_sz;
    int timer_y;
    int timer_min_y;
    int timer_max_y;
    int played_w;
    int played_h;
    int side_av_y;
    int side_played_y;
    int max_side_played_w;
    int hand_x;
    int hand_w;
    int sort_w;
    int sort_h;

    if (!gs) return;

    memset(gs, 0, sizeof(*gs));
    gs->win_w = win_w;
    gs->win_h = win_h;
    cx = win_w / 2;

    if (compact) {
        int ll_h = ui_dp(70);
        int ll_y = ui_dp(6);
        int ll_w = ui_dp(200);
        gs->top_bar = ui_rect_make(area_x, 0, area_w, ui_dp(80));
        gs->btn_pause_rect = ui_rect_make(area_x + pad18, ui_dp(14), ui_dp(108), ui_dp(36));
        gs->btn_chat_rect = ui_rect_make(area_r - pad18 - ui_dp(116), ui_dp(14), ui_dp(116), ui_dp(36));
        gs->landlord_cards_rect = ui_rect_make(cx - ll_w / 2, ll_y, ll_w, ll_h);

        banner_y = ui_dp(82);
        banner_h = ui_dp(36);

        hand_h = ui_dp(112);
        hand_y = win_h - hand_h - ui_dp(8);

        act_h = ui_dp(40);
        act_y = hand_y - act_h - ui_dp(6);

        self_played_h = ui_dp(84);
        self_played_y = act_y - self_played_h - ui_dp(6);

        timer_sz = ui_dp(42);
        played_h = ui_dp(90);
        sort_w = ui_dp(100);
        sort_h = ui_dp(38);
    } else {
        int ll_w = ui_dp(220);
        gs->top_bar = ui_rect_make(area_x, 0, area_w, ui_dp(98));
        gs->btn_pause_rect = ui_rect_make(area_x + pad18, ui_dp(16), ui_dp(114), ui_dp(38));
        gs->btn_chat_rect = ui_rect_make(area_r - pad18 - ui_dp(122), ui_dp(16), ui_dp(122), ui_dp(38));
        gs->landlord_cards_rect = ui_rect_make(cx - ll_w / 2, ui_dp(8), ll_w, ui_dp(86));

        banner_y = ui_dp(112);
        banner_h = ui_dp(46);

        hand_h = ui_dp(150);
        hand_y = win_h - ui_dp(166);

        act_h = ui_dp(52);
        act_y = win_h - ui_dp(228);

        self_played_h = ui_dp(102);
        self_played_y = win_h - ui_dp(338);

        timer_sz = ui_dp(48);
        played_h = ui_dp(108);
        sort_w = ui_dp(108);
        sort_h = ui_dp(42);
    }

    {
        int bw = ui_dp(compact ? 440 : 500);
        int aw = ui_dp(compact ? 480 : 540);
        int spw = ui_dp(compact ? 380 : 440);
        if (bw > area_w - ui_dp(40)) bw = area_w - ui_dp(40);
        if (aw > area_w - ui_dp(40)) aw = area_w - ui_dp(40);
        if (spw > area_w - ui_dp(40)) spw = area_w - ui_dp(40);
        gs->center_banner_rect = ui_rect_make(cx - bw / 2, banner_y, bw, banner_h);
        gs->center_action_rect = ui_rect_make(cx - aw / 2, act_y, aw, act_h);
        gs->self_played_rect = ui_rect_make(cx - spw / 2, self_played_y, spw, self_played_h);
    }

    side_av_y = win_h / 2 - ui_dp(compact ? 110 : 145);
    if (side_av_y < gs->top_bar.h + ui_dp(10)) {
        side_av_y = gs->top_bar.h + ui_dp(10);
    }
    gs->left_avatar_rect = ui_rect_make(area_x + pad18, side_av_y, av_w, av_h);
    gs->right_avatar_rect = ui_rect_make(area_r - pad18 - av_w, side_av_y, av_w, av_h);

    if (compact) {
        gs->self_avatar_rect = ui_rect_make(area_r - pad18 - self_av_w,
                                            win_h - self_av_h - ui_dp(10),
                                            self_av_w, self_av_h);
    } else {
        gs->self_avatar_rect = ui_rect_make(area_r - pad18 - self_av_w,
                                            win_h - ui_dp(146),
                                            self_av_w, self_av_h);
    }

    max_side_played_w = (cx - ui_dp(52)) - (gs->left_avatar_rect.x + gs->left_avatar_rect.w + ui_dp(16));
    played_w = ui_dp(250);
    if (played_w > max_side_played_w) played_w = max_side_played_w;
    if (played_w < ui_dp(130)) played_w = ui_dp(130);
    side_played_y = side_av_y + ui_dp(compact ? 18 : 30);
    gs->left_played_rect = ui_rect_make(gs->left_avatar_rect.x + gs->left_avatar_rect.w + ui_dp(16),
                                        side_played_y, played_w, played_h);
    gs->right_played_rect = ui_rect_make(gs->right_avatar_rect.x - ui_dp(16) - played_w,
                                         side_played_y, played_w, played_h);

    timer_min_y = gs->center_banner_rect.y + gs->center_banner_rect.h + ui_dp(8);
    timer_max_y = gs->self_played_rect.y - timer_sz - ui_dp(8);
    if (timer_max_y < timer_min_y) timer_max_y = timer_min_y;
    timer_y = (timer_min_y + timer_max_y) / 2;
    if (!compact) {
        int pref_y = win_h / 2 - ui_dp(85);
        if (pref_y >= timer_min_y && pref_y <= timer_max_y) {
            timer_y = pref_y;
        }
    }
    gs->timer_rect = ui_rect_make(cx - timer_sz / 2, timer_y, timer_sz, timer_sz);

    gs->sort_btn_rect = ui_rect_make(area_x + pad18,
                                     win_h - sort_h - ui_dp(compact ? 38 : 52),
                                     sort_w, sort_h);
    hand_x = gs->sort_btn_rect.x + gs->sort_btn_rect.w + ui_dp(12);
    hand_w = (gs->self_avatar_rect.x - ui_dp(16)) - hand_x;
    if (hand_w < ui_dp(320)) hand_w = ui_dp(320);
    gs->hand_rect = ui_rect_make(hand_x, hand_y, hand_w, hand_h);
}

void game_scaffold_draw_table(const GameScaffold* gs)
{
    UiRect rim_r, felt_r, line_r;
    int r18;

    if (!gs) return;

    if (g_table_bg_valid && gs->win_w > 0 && gs->win_h > 0) {
        HDC dst_dc = GetImageHDC(GetWorkingImage());
        HDC src_dc = GetImageHDC(&g_table_bg_img);
        int sw = g_table_bg_img.getwidth();
        int sh = g_table_bg_img.getheight();
        if (dst_dc && src_dc && sw > 0 && sh > 0) {
            int dw = gs->win_w;
            int dh = gs->win_h;
            int sx = 0;
            int sy = 0;
            int cw = sw;
            int ch = sh;
            int64_t lhs = (int64_t)sw * (int64_t)dh;
            int64_t rhs = (int64_t)dw * (int64_t)sh;
            int saved;

            if (lhs > rhs) {
                /* Source is wider than window: crop horizontally */
                cw = (int)(((int64_t)sh * (int64_t)dw + (int64_t)(dh / 2)) / (int64_t)dh);
                if (cw < 1) cw = 1;
                if (cw > sw) cw = sw;
                sx = (sw - cw) / 2;
            } else if (lhs < rhs) {
                /* Source is taller than window: crop vertically */
                ch = (int)(((int64_t)sw * (int64_t)dh + (int64_t)(dw / 2)) / (int64_t)dw);
                if (ch < 1) ch = 1;
                if (ch > sh) ch = sh;
                sy = (sh - ch) / 2;
            }

            saved = SaveDC(dst_dc);
            SetStretchBltMode(dst_dc, HALFTONE);
            SetBrushOrgEx(dst_dc, 0, 0, NULL);
            StretchBlt(dst_dc, 0, 0, dw, dh, src_dc, sx, sy, cw, ch, SRCCOPY);
            if (saved) RestoreDC(dst_dc, saved);
            return;
        }
    }

    setbkcolor(UI_COL_TABLE_OUTER);
    cleardevice();

    /* Outer wooden rim and inner green felt table */
    {
        int x10 = ui_dp(10), y8 = ui_dp(8);
        int x22 = ui_dp(22), y20 = ui_dp(20);
        int x46 = ui_dp(46), y44 = ui_dp(44);
        rim_r = ui_rect_make(x10, y8, gs->win_w - x10 * 2, gs->win_h - y8 * 2);
        ui_draw_panel_box(&rim_r, UI_COL_TABLE_RIM, RGB(58, 36, 18), 28);

        felt_r = ui_rect_make(x22, y20, gs->win_w - x22 * 2, gs->win_h - y20 * 2);
        ui_draw_panel_box(&felt_r, UI_COL_TABLE_FELT, RGB(46, 128, 86), 22);

        /* Subtle inner table border */
        line_r = ui_rect_make(x46, y44, gs->win_w - x46 * 2, gs->win_h - y44 * 2);
    }
    r18 = ui_dp(18);
    setlinecolor(UI_COL_TABLE_LINE);
    setlinestyle(PS_SOLID, ui_dp_min1(1));
    roundrect(line_r.x, line_r.y, line_r.x + line_r.w, line_r.y + line_r.h, r18, r18);
}
