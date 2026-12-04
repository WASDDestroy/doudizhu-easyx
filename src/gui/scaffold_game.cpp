#include "scaffold_game.h"

#include <string.h>

void game_scaffold_layout(GameScaffold* gs, int win_w, int win_h)
{
    int cx;
    int hand_x, hand_w;
    if (!gs) return;

    memset(gs, 0, sizeof(*gs));
    gs->win_w = win_w;
    gs->win_h = win_h;
    cx = win_w / 2;

    gs->top_bar = ui_rect_make(0, 0, win_w, 98);
    gs->btn_leave_rect = ui_rect_make(18, 16, 114, 38);
    gs->sound_btn_rect = ui_rect_make(18, 62, 114, 32);
    gs->landlord_cards_rect = ui_rect_make(cx - 110, 8, 220, 86);
    gs->room_info_rect = ui_rect_make(win_w - 320, 12, 302, 74);

    gs->left_avatar_rect = ui_rect_make(18, win_h / 2 - 145, 138, 182);
    gs->right_avatar_rect = ui_rect_make(win_w - 156, win_h / 2 - 145, 138, 182);
    gs->self_avatar_rect = ui_rect_make(win_w - 236, win_h - 146, 218, 124);

    gs->left_played_rect = ui_rect_make(174, win_h / 2 - 115, 250, 108);
    gs->right_played_rect = ui_rect_make(win_w - 424, win_h / 2 - 115, 250, 108);
    gs->self_played_rect = ui_rect_make(cx - 220, win_h - 338, 440, 102);

    gs->center_banner_rect = ui_rect_make(cx - 250, 112, 500, 46);
    gs->center_action_rect = ui_rect_make(cx - 270, win_h - 228, 540, 52);
    {
        int timer_y = win_h / 2 - 85;
        int timer_min_y = gs->center_banner_rect.y + gs->center_banner_rect.h + 12;
        int timer_max_y = win_h - 451;
        if (timer_y > timer_max_y) timer_y = timer_max_y;
        if (timer_y < timer_min_y) timer_y = timer_min_y;
        gs->timer_rect = ui_rect_make(cx - 24, timer_y, 48, 48);
    }

    gs->sort_btn_rect = ui_rect_make(18, win_h - 94, 108, 42);
    hand_x = 138;
    hand_w = (gs->self_avatar_rect.x - 16) - hand_x;
    if (hand_w < 320) hand_w = 320;
    gs->hand_rect = ui_rect_make(hand_x, win_h - 166, hand_w, 150);
}

void game_scaffold_draw_table(const GameScaffold* gs)
{
    UiRect rim_r, felt_r, line_r;

    if (!gs) return;

    setbkcolor(UI_COL_TABLE_OUTER);
    cleardevice();

    /* Outer wooden rim and inner green felt table */
    rim_r = ui_rect_make(10, 8, gs->win_w - 20, gs->win_h - 16);
    ui_draw_panel_box(&rim_r, UI_COL_TABLE_RIM, RGB(58, 36, 18), 28);

    felt_r = ui_rect_make(22, 20, gs->win_w - 44, gs->win_h - 40);
    ui_draw_panel_box(&felt_r, UI_COL_TABLE_FELT, RGB(46, 128, 86), 22);

    /* Subtle inner table border */
    line_r = ui_rect_make(46, 44, gs->win_w - 92, gs->win_h - 88);
    setlinecolor(UI_COL_TABLE_LINE);
    setlinestyle(PS_SOLID, 1);
    roundrect(line_r.x, line_r.y, line_r.x + line_r.w, line_r.y + line_r.h, 18, 18);
}
