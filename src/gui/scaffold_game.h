#ifndef DDZ_GUI_SCAFFOLD_GAME_H
#define DDZ_GUI_SCAFFOLD_GAME_H

#include "ui_common.h"

typedef struct {
    int    win_w;
    int    win_h;
    UiRect top_bar;
    UiRect btn_pause_rect;
    UiRect btn_chat_rect;
    UiRect landlord_cards_rect;

    UiRect left_avatar_rect;
    UiRect right_avatar_rect;
    UiRect self_avatar_rect;

    UiRect left_played_rect;
    UiRect right_played_rect;
    UiRect self_played_rect;

    UiRect center_banner_rect;
    UiRect center_action_rect;
    UiRect timer_rect;

    UiRect sort_btn_rect;
    UiRect hand_rect;
} GameScaffold;

void game_scaffold_layout(GameScaffold* gs, int win_w, int win_h);
void game_scaffold_draw_table(const GameScaffold* gs);

int  game_scaffold_set_bg_image(const wchar_t* wpath);
void game_scaffold_clear_bg_image(void);

#endif /* DDZ_GUI_SCAFFOLD_GAME_H */
