#ifndef DDZ_GUI_PAGE_GAME_H
#define DDZ_GUI_PAGE_GAME_H

#include "app_state.h"
#include "scaffold_game.h"
#include "ddz_rules.h"
#include "messages.h"
#include "widgets/widget_button.h"
#include "widgets/widget_checkbox.h"
#include "widgets/widget_hand.h"
#include "widgets/widget_avatar.h"
#include "widgets/widget_timer.h"
#include "widgets/widget_glow.h"

typedef enum {
    GAME_ACT_NONE          = 0,
    GAME_ACT_BACK_MENU     = 1,
    GAME_ACT_OPEN_SETTINGS = 2
} GameAction;

typedef enum {
    JOIN_POLL_PENDING = 0,
    JOIN_POLL_SUCCESS = 1,
    JOIN_POLL_FAILED  = -1
} JoinPollResult;

typedef struct {
    int    active;
    int    count;
    int    cards[DDZ_MAX_HAND];
    int    is_bomb;
    int    from_self;
    UiRect src_rects[DDZ_MAX_HAND];
    double start_ms;
    double duration_ms;
    double stagger_ms;
} PlayCardAnim;

typedef struct {
    int    active;
    int    card_count;        /* cards dealt per seat (17) */
    double start_ms;
    double last_sfx_ms;
    int    deferred_bid_turn; /* 1 if BID_TURN arrived while dealing */
} DealAnim;

typedef struct {
    int     active;
    int     msg_id;
    int     scope;
    wchar_t text[128];
    DWORD   expire_tick;
} SeatChatBubble;

typedef struct {
    GameScaffold gs;
    WidgetHand   hand;
    WidgetAvatar avatar_left;
    WidgetAvatar avatar_right;
    WidgetAvatar avatar_self;
    WidgetTimer  timer;
    WidgetHoverState banner_hover;
    WidgetHoverState pass_hover[DDZ_NUM_SEATS];

    WidgetButton btn_pause;
    WidgetButton btn_chat;
    WidgetButton btn_sort;

    /* Quick messages popover & seat bubbles */
    int            chat_panel_open;
    int            chat_scope;
    int            chat_hover_idx;
    int            chat_scroll;
    UiRect         chat_panel_rect;
    UiRect         chat_list_rect;
    WidgetButton   btn_chat_close;
    WidgetButton   btn_chat_scope_global;
    WidgetButton   btn_chat_scope_farmers;
    WidgetCheckbox chk_chat_display;
    SeatChatBubble seat_chat[DDZ_NUM_SEATS];

    /* Pause menu & quit confirmation modal */
    int          pause_menu_open;
    int          quit_confirm_open;
    UiRect       pause_panel_rect;
    UiRect       pause_info_rect;
    WidgetButton btn_pause_resume;
    WidgetButton btn_pause_settings;
    WidgetButton btn_pause_quit;
    UiRect       confirm_panel_rect;
    WidgetButton btn_confirm_cancel;
    WidgetButton btn_confirm_quit;

    /* Waiting / Over buttons */
    WidgetButton btn_ready;
    WidgetButton btn_fill_bots;
    WidgetButton btn_again;
    WidgetButton btn_back_menu;

    /* Bidding buttons */
    WidgetButton btn_bid0;
    WidgetButton btn_bid1;
    WidgetButton btn_bid2;
    WidgetButton btn_bid3;

    /* Playing buttons */
    WidgetButton btn_play;
    WidgetButton btn_pass;
    WidgetButton btn_hint;

    /* Session & table state */
    int          auto_ready;
    int          ready_sent;
    int          disconnected;
    int          round_over;
    int          win_side;
    int          win_seat;
    int          join_in_progress;
    DWORD        join_start_tick;
    int          join_timeout_ms;

    int          has_landlord_cards;
    int          landlord_cards[3];

    int          seat_occupied[DDZ_NUM_SEATS];
    int          seat_avatar_synced[DDZ_NUM_SEATS];
    wchar_t      seat_names[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    wchar_t      seat_user_ids[DDZ_NUM_SEATS][DDZ_USER_ID_LEN];
    int          seat_action[DDZ_NUM_SEATS]; /* 0=none, 1=played, 2=passed, 3=bid */
    int          seat_played[DDZ_NUM_SEATS][DDZ_MAX_HAND];
    int          seat_played_n[DDZ_NUM_SEATS];
    int          seat_bid_score[DDZ_NUM_SEATS];
    PlayCardAnim seat_play_anim[DDZ_NUM_SEATS];
    int          pending_deal_anim;
    DealAnim     deal_anim;

    int          top_bid;
    int          turn_lead;
    int          last_play_seat;
    DdzCombo     last_combo;

    wchar_t      status_banner[128];
    wchar_t      toast_msg[128];
    DWORD        toast_expire_tick;
    int          seat_rematch_req[DDZ_NUM_SEATS];
    wchar_t      seat_rematch_nick[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    int          rematch_order[DDZ_NUM_SEATS];
    int          rematch_order_n;
    char         host_ip_display[64];

    /* Protocol v2 session resources & optional-policy warning banner */
    int          res_applied;
    int          res_warning_active;
    int          res_warning_count;
    wchar_t      res_warning_msg[256];
    UiRect       res_warning_rect;
    WidgetButton btn_res_warning_close;
} PageGame;

void       page_game_init(PageGame* pg, int win_w, int win_h);
void       page_game_layout(PageGame* pg, int win_w, int win_h);

int        page_game_start_single(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap);
int        page_game_start_host(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap);
int        page_game_start_join(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap);
JoinPollResult page_game_poll_join(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap);
void       page_game_stop(PageGame* pg, AppState* app);
void       page_game_on_return_from_settings(PageGame* pg);

void       page_game_update(PageGame* pg, AppState* app);
GameAction page_game_handle(PageGame* pg, AppState* app, const ExMessage* msg);
void       page_game_draw(const PageGame* pg, const AppState* app);

#endif /* DDZ_GUI_PAGE_GAME_H */
