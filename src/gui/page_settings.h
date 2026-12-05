#ifndef DDZ_GUI_PAGE_SETTINGS_H
#define DDZ_GUI_PAGE_SETTINGS_H

#include "app_state.h"
#include "scaffold_menu.h"
#include "widgets/widget_slider.h"
#include "widgets/widget_checkbox.h"
#include "widgets/widget_dropdown.h"
#include "widgets/widget_button.h"
#include "widgets/widget_pack_list.h"

typedef enum {
    SETTINGS_ACT_NONE      = 0,
    SETTINGS_ACT_BACK      = 1,
    SETTINGS_ACT_BACK_GAME = 2,
    SETTINGS_ACT_RESIZED   = 3
} SettingsAction;

typedef struct {
    MenuScaffold       sc;
    WidgetSlider       sld_music;
    WidgetSlider       sld_sfx;
    WidgetCheckbox     chk_mute;
    WidgetCheckbox     chk_anim;
    WidgetCheckbox     chk_quick_msg;
    WidgetDropdown     dd_fps_limit;
    WidgetDropdown     dd_screen_mode;
    WidgetDropdown     dd_monitor;
    WidgetDropdown     dd_resolution;
    WidgetSlider       sld_ui_scale;
    WidgetButton       btn_avatar_pick;
    WidgetButton       btn_avatar_clear;
    WidgetButton       btn_res_packs;
    WidgetTextView     tv_res_cache;
    WidgetButton       btn_res_cache_clear;
    WidgetButton       btn_back_menu;
    WidgetButton       btn_back_game;
    WidgetButton       btn_packs_back_preview;
    WidgetPackList     pack_list;
    int                right_mode; /* 0 = preview, 1 = resource pack manager */
    PageId             return_page;
    DisplayMonitorList monitors;
    DWORD              last_sfx_preview_ms;
    int                sfx_preview_dirty;
    int                settings_dirty;
    int                ui_scale_pending_apply;
    wchar_t            avatar_status[96];
    uint64_t           cache_bytes;
    int                cache_files;
} PageSettings;

void           page_settings_init(PageSettings* ps, AppState* app);
void           page_settings_sync(PageSettings* ps, const AppState* app);
void           page_settings_set_return_page(PageSettings* ps, PageId return_page,
                                             int win_w, int win_h);
void           page_settings_layout(PageSettings* ps, int win_w, int win_h);
SettingsAction page_settings_handle(PageSettings* ps, AppState* app, const ExMessage* msg);
void           page_settings_draw(const PageSettings* ps, const AppState* app);

#endif /* DDZ_GUI_PAGE_SETTINGS_H */
