#ifndef DDZ_GUI_PAGE_MENU_H
#define DDZ_GUI_PAGE_MENU_H

#include "app_state.h"
#include "scaffold_menu.h"
#include "widgets/widget_button.h"
#include "widgets/widget_checkbox.h"
#include "widgets/widget_textview.h"

typedef enum {
    MENU_ACT_NONE         = 0,
    MENU_ACT_START_SINGLE = 1,
    MENU_ACT_HOST_LAN     = 2,
    MENU_ACT_JOIN_LAN     = 3,
    MENU_ACT_GO_SETTINGS  = 4,
    MENU_ACT_GO_CREDITS   = 5,
    MENU_ACT_EXIT         = 6,
    MENU_ACT_CANCEL_JOIN  = 7
} MenuAction;

typedef struct {
    MenuScaffold   sc;
    WidgetButton   btn_single;
    WidgetButton   btn_lan;
    WidgetButton   btn_settings;
    WidgetButton   btn_credits;
    WidgetButton   btn_exit;
    WidgetTextView tv_nick;
    WidgetTextView tv_hint;

    /* Right-pane LAN sub-panel controls */
    int            show_lan_panel;
    WidgetButton   btn_lan_close;
    WidgetButton   btn_edit_nick;
    WidgetButton   btn_edit_uid;
    WidgetButton   btn_pick_avatar;
    WidgetButton   btn_clear_avatar;
    UiRect         avatar_preview_rect;
    WidgetButton   btn_bot_cycle;
    WidgetButton   btn_host_port;
    WidgetCheckbox chk_lan_use_packs;
    WidgetButton   btn_res_policy;
    UiRect         host_res_info_rect;
    int            has_loaded_packs;
    WidgetButton   btn_host_start;
    WidgetButton   btn_join_ip;
    WidgetButton   btn_join_port;
    WidgetButton   btn_lan_scan;
    WidgetButton   btn_join_start;
    UiRect         scan_list_rect;
    DdzLanScanner* scanner;
    DdzLanRoom     scan_rooms[DDZ_LAN_SCAN_MAX_ROOMS];
    int            scan_room_count;
    int            scan_running;
    int            scan_done;
    int            scan_elapsed_ms;
    int            scan_selected;
    int            scan_hovered;
    int            scan_scroll;
    DWORD          scan_last_click_tick;
    int            scan_last_click_idx;
    wchar_t        lan_error[128];
    char           local_ip[64];
    int            join_pending;
    DWORD          join_start_tick;
    int            join_timeout_ms;

    /* Optional external hero image flag */
    int            has_hero_img;

    /* Pending action from right-pane clicks */
    MenuAction     pending_action;
} PageMenu;

void       page_menu_init(PageMenu* pm, AppState* app);
void       page_menu_sync(PageMenu* pm, const AppState* app);
void       page_menu_layout(PageMenu* pm, int win_w, int win_h);
void       page_menu_set_error(PageMenu* pm, const wchar_t* err_msg);
void       page_menu_set_joining(PageMenu* pm, int joining, int timeout_ms);
void       page_menu_update(PageMenu* pm, AppState* app);
void       page_menu_stop_scan(PageMenu* pm);
void       page_menu_cleanup(PageMenu* pm);
MenuAction page_menu_handle(PageMenu* pm, AppState* app, const ExMessage* msg);
void       page_menu_draw(const PageMenu* pm, const AppState* app);

#endif /* DDZ_GUI_PAGE_MENU_H */
