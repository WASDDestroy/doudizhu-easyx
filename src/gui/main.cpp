#include "app_state.h"
#include "page_menu.h"
#include "page_settings.h"
#include "page_credits.h"
#include "page_game.h"
#include "sound.h"
#include "settings_store.h"
#include "avatar_gui.h"
#include "res_gui.h"
#include "widgets/widget_glow.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    AppState         app;
    PageMenu         menu;
    PageSettings     settings;
    PageCredits      credits;
    PageGame         game;
    ResDownloadModal res_modal;
} GuiContext;

static void relayout_all_pages(GuiContext* ctx)
{
    page_menu_layout(&ctx->menu, ctx->app.win_w, ctx->app.win_h);
    page_settings_layout(&ctx->settings, ctx->app.win_w, ctx->app.win_h);
    page_credits_layout(&ctx->credits, ctx->app.win_w, ctx->app.win_h);
    page_game_layout(&ctx->game, ctx->app.win_w, ctx->app.win_h);
    res_modal_layout(&ctx->res_modal, ctx->app.win_w, ctx->app.win_h);
}

static void handle_message(GuiContext* ctx, const ExMessage* msg)
{
    switch (ctx->app.current_page) {
    case PAGE_MENU: {
        MenuAction act;
        wchar_t err[128] = L"";
        if (ctx->menu.join_pending) {
            if (res_modal_handle(&ctx->res_modal, msg)) {
                sound_play(SND_CLICK);
                page_game_stop(&ctx->game, &ctx->app);
                page_menu_set_joining(&ctx->menu, 0, 0);
                page_menu_set_error(&ctx->menu, L"");
            }
            break;
        }
        act = page_menu_handle(&ctx->menu, &ctx->app, msg);
        if (act != MENU_ACT_NONE) {
            page_menu_stop_scan(&ctx->menu);
        }
        if (act != MENU_ACT_NONE && act != MENU_ACT_JOIN_LAN && ctx->menu.join_pending) {
            page_game_stop(&ctx->game, &ctx->app);
            page_menu_set_joining(&ctx->menu, 0, 0);
        }
        if (act == MENU_ACT_CANCEL_JOIN) {
            page_menu_set_error(&ctx->menu, L"");
        } else if (act == MENU_ACT_START_SINGLE) {
            if (page_game_start_single(&ctx->game, &ctx->app, err, 128)) {
                ctx->app.current_page = PAGE_GAME;
            } else {
                page_menu_set_error(&ctx->menu, err);
            }
        } else if (act == MENU_ACT_HOST_LAN) {
            if (page_game_start_host(&ctx->game, &ctx->app, err, 128)) {
                ctx->app.current_page = PAGE_GAME;
            } else {
                page_menu_set_error(&ctx->menu, err);
            }
        } else if (act == MENU_ACT_JOIN_LAN) {
            if (!ctx->menu.join_pending) {
                if (page_game_start_join(&ctx->game, &ctx->app, err, 128)) {
                    res_modal_reset(&ctx->res_modal, ctx->app.lan.host_ip, ctx->app.lan.port);
                    page_menu_set_joining(&ctx->menu, 1, DDZ_CONNECT_TIMEOUT_MS);
                } else {
                    page_menu_set_error(&ctx->menu, err);
                }
            }
        } else if (act == MENU_ACT_GO_SETTINGS) {
            page_settings_sync(&ctx->settings, &ctx->app);
            page_settings_set_return_page(&ctx->settings, PAGE_MENU,
                                          ctx->app.win_w, ctx->app.win_h);
            ctx->app.current_page = PAGE_SETTINGS;
        } else if (act == MENU_ACT_GO_CREDITS) {
            ctx->app.current_page = PAGE_CREDITS;
        } else if (act == MENU_ACT_EXIT) {
            ctx->app.running = 0;
        }
        break;
    }

    case PAGE_SETTINGS: {
        SettingsAction act = page_settings_handle(&ctx->settings, &ctx->app, msg);
        if (act == SETTINGS_ACT_BACK) {
            page_menu_sync(&ctx->menu, &ctx->app);
            relayout_all_pages(ctx);
            ctx->app.current_page = PAGE_MENU;
        } else if (act == SETTINGS_ACT_BACK_GAME) {
            relayout_all_pages(ctx);
            page_game_on_return_from_settings(&ctx->game);
            ctx->app.current_page = PAGE_GAME;
        } else if (act == SETTINGS_ACT_RESIZED) {
            relayout_all_pages(ctx);
        }
        break;
    }

    case PAGE_CREDITS:
        if (page_credits_handle(&ctx->credits, msg) == CREDITS_ACT_BACK) {
            ctx->app.current_page = PAGE_MENU;
        }
        break;

    case PAGE_GAME: {
        GameAction act = page_game_handle(&ctx->game, &ctx->app, msg);
        if (act == GAME_ACT_BACK_MENU) {
            ctx->app.current_page = PAGE_MENU;
        } else if (act == GAME_ACT_OPEN_SETTINGS) {
            page_settings_sync(&ctx->settings, &ctx->app);
            page_settings_set_return_page(&ctx->settings, PAGE_GAME,
                                          ctx->app.win_w, ctx->app.win_h);
            ctx->app.current_page = PAGE_SETTINGS;
        }
        break;
    }
    }
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nCmdShow)
{
    static GuiContext ctx;
    ExMessage msg;
    int res_w = 1280;
    int res_h = 720;
    double last_dpi_check_ms = 0.0;
    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    display_enable_dpi_awareness();

    memset(&ctx, 0, sizeof(ctx));
    ctx.app.current_page = PAGE_MENU;
    ctx.app.running = 1;
    ctx.app.win_w = 1280;
    ctx.app.win_h = 720;

    settings_store_load(&ctx.app.settings);
    avatar_gui_init();
    if (ctx.app.settings.avatar_path[0] != '\0') {
        wchar_t wpath[DDZ_SETTINGS_AVATAR_PATH_CAP];
        ui_utf8_to_wide(ctx.app.settings.avatar_path, wpath, DDZ_SETTINGS_AVATAR_PATH_CAP);
        if (!avatar_gui_load_local_file(wpath, NULL, 0)) {
            ctx.app.settings.avatar_path[0] = '\0';
        }
    }
    ui_resolution_get(ctx.app.settings.resolution_idx, &res_w, &res_h);

    strncpy(ctx.app.lan.nick, "Player", DDZ_NICK_LEN - 1);
    strncpy(ctx.app.lan.host_ip, "127.0.0.1", sizeof(ctx.app.lan.host_ip) - 1);
    ctx.app.lan.port = DDZ_DEFAULT_PORT;
    ctx.app.lan.host_bot_count = 0;

    initgraph(ctx.app.win_w, ctx.app.win_h);
    SetWindowTextW(GetHWnd(), L"斗地主 EasyX 客户端 (dev-backup)");
    BeginBatchDraw();

    ui_apply_ui_scale(ctx.app.settings.ui_scale_pct);
    ui_apply_screen_mode(ctx.app.settings.screen_mode, res_w, res_h,
                         ctx.app.settings.monitor_idx,
                         ctx.app.settings.monitor_device,
                         &ctx.app.win_w, &ctx.app.win_h);
    ui_frame_set_fps_limit(ctx.app.settings.fps_limit_idx);

    sound_apply_settings(ctx.app.settings.music_volume,
                         ctx.app.settings.sfx_volume,
                         ctx.app.settings.muted);
    widget_anim_set_enabled(ctx.app.settings.anim_enabled);
    sound_init();
    res_gui_apply_local_packs(&ctx.app.settings);

    page_menu_init(&ctx.menu, &ctx.app);
    page_settings_init(&ctx.settings, &ctx.app);
    page_credits_init(&ctx.credits, ctx.app.win_w, ctx.app.win_h);
    page_game_init(&ctx.game, ctx.app.win_w, ctx.app.win_h);
    res_modal_init(&ctx.res_modal, ctx.app.win_w, ctx.app.win_h);

    while (ctx.app.running) {
        HWND hwnd = GetHWnd();
        ui_frame_begin();
        if (hwnd && !IsWindow(hwnd)) {
            break;
        }

        while (peekmessage(&msg, EX_MOUSE | EX_KEY)) {
            ui_render_map_message(&msg);
            handle_message(&ctx, &msg);
        }

        if (!ctx.app.running) break;

        if (!(ctx.app.current_page == PAGE_SETTINGS &&
              (ctx.settings.sld_ui_scale.dragging || ctx.settings.ui_scale_pending_apply))) {
            double now_ms = ui_time_now_ms();
            if (last_dpi_check_ms <= 0.0 || (now_ms - last_dpi_check_ms) >= 250.0) {
                last_dpi_check_ms = now_ms;
                if (ui_refresh_monitor_dpi()) {
                    relayout_all_pages(&ctx);
                }
            }
        }

        if (ctx.app.current_page == PAGE_MENU) {
            page_menu_update(&ctx.menu, &ctx.app);
            if (ctx.menu.join_pending) {
                wchar_t err[128] = L"";
                JoinPollResult jr = page_game_poll_join(&ctx.game, &ctx.app, err, 128);
                if (jr == JOIN_POLL_SUCCESS) {
                    if (!ctx.game.res_applied) {
                        int allow_fallback = (!ctx.app.is_hosting_lan &&
                                              ctx.app.local_server == NULL &&
                                              ctx.app.settings.lan_use_res_packs) ? 1 : 0;
                        res_gui_apply_session(ctx.app.client, &ctx.app.settings, allow_fallback);
                        ctx.game.res_applied = 1;
                    }
                    page_menu_set_joining(&ctx.menu, 0, 0);
                    ctx.app.current_page = PAGE_GAME;
                } else if (jr == JOIN_POLL_FAILED) {
                    page_menu_set_joining(&ctx.menu, 0, 0);
                    page_menu_set_error(&ctx.menu, err);
                } else {
                    res_modal_update(&ctx.res_modal, ctx.app.client);
                }
            }
        } else if (ctx.app.current_page == PAGE_GAME ||
                   (ctx.app.current_page == PAGE_SETTINGS &&
                    ctx.settings.return_page == PAGE_GAME &&
                    ctx.app.client != NULL)) {
            page_game_update(&ctx.game, &ctx.app);
        }

        ui_render_begin_frame();
        switch (ctx.app.current_page) {
        case PAGE_MENU:
            page_menu_draw(&ctx.menu, &ctx.app);
            if (ctx.menu.join_pending) {
                res_modal_draw(&ctx.res_modal);
            }
            break;
        case PAGE_SETTINGS: page_settings_draw(&ctx.settings, &ctx.app); break;
        case PAGE_CREDITS:  page_credits_draw(&ctx.credits); break;
        case PAGE_GAME:     page_game_draw(&ctx.game, &ctx.app); break;
        }
        ui_render_end_frame();

        FlushBatchDraw();
        sound_update();
        ui_frame_wait_next();
    }

    page_game_stop(&ctx.game, &ctx.app);
    page_menu_cleanup(&ctx.menu);
    avatar_gui_shutdown();
    settings_store_save(&ctx.app.settings);
    sound_shutdown();
    ui_frame_shutdown();
    ui_render_shutdown();
    EndBatchDraw();
    closegraph();
    return 0;
}
