#include "page_settings.h"
#include "sound.h"
#include "settings_store.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum {
    ID_SET_MUSIC      = 201,
    ID_SET_SFX        = 202,
    ID_SET_MUTE       = 203,
    ID_SET_ANIM       = 204,
    ID_SET_SCREEN     = 205,
    ID_SET_RESOLUTION = 206,
    ID_SET_BACK       = 207
};

static const wchar_t* k_screen_opts[3] = {
    L"窗口化",
    L"无边框全屏",
    L"全屏"
};

typedef struct {
    const AppState* app;
} SettingsRightCtx;

static int clamp_range(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void apply_audio_from_settings(const AppState* app)
{
    if (!app) return;
    sound_apply_settings(app->settings.music_volume,
                         app->settings.sfx_volume,
                         app->settings.muted);
}

static void trigger_sfx_preview(PageSettings* ps, const AppState* app, int force)
{
    DWORD now;
    if (!ps || !app) return;
    if (app->settings.muted || app->settings.sfx_volume <= 0) {
        ps->sfx_preview_dirty = 0;
        return;
    }
    now = GetTickCount();
    if (force || (DWORD)(now - ps->last_sfx_preview_ms) >= 140) {
        sound_play(SND_SELECT);
        ps->last_sfx_preview_ms = now;
        ps->sfx_preview_dirty = 0;
    } else {
        ps->sfx_preview_dirty = 1;
    }
}

static void draw_meter_bar(int x, int y, int w, int h, const wchar_t* label, int val, int muted)
{
    UiRect lbl_r = ui_rect_make(x, y, 110, h);
    UiRect bar_r = ui_rect_make(x + 116, y + 6, w - 180, h - 12);
    UiRect val_r = ui_rect_make(x + w - 58, y, 54, h);
    wchar_t vbuf[32];
    int fill_w;

    ui_draw_text_rect(&lbl_r, label, UI_COL_TEXT, 16, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui_draw_panel_box(&bar_r, RGB(42, 52, 70), UI_COL_BORDER, 4);

    fill_w = (muted ? 0 : val) * bar_r.w / 100;
    if (fill_w > 4) {
        UiRect fill_r = ui_rect_make(bar_r.x + 1, bar_r.y + 1, fill_w - 2, bar_r.h - 2);
        ui_draw_panel_box(&fill_r, UI_COL_PRIMARY_BTN, UI_COL_PRIMARY_HOVER, 3);
    }

    swprintf(vbuf, 32, muted ? L"静音" : L"%d%%", val);
    ui_draw_text_rect(&val_r, vbuf, muted ? UI_COL_DANGER : UI_COL_ACCENT,
                      15, 1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static void settings_right_draw(const UiRect* r, void* user)
{
    SettingsRightCtx* ctx = (SettingsRightCtx*)user;
    const AppState* app;
    UiRect hdr_r, audio_box, video_box;
    wchar_t buf[256];

    if (!ctx || !ctx->app) return;
    app = ctx->app;

    hdr_r = ui_rect_make(r->x + 28, r->y + 22, r->w - 56, 36);
    ui_draw_text_rect(&hdr_r, L"实时参数预览", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Audio preview card */
    audio_box = ui_rect_make(r->x + 28, r->y + 78, r->w - 56, 148);
    ui_draw_panel_box(&audio_box, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect title_r = ui_rect_make(audio_box.x + 18, audio_box.y + 12, audio_box.w - 36, 26);
        ui_draw_text_rect(&title_r, L"音频通道状态", UI_COL_ACCENT, 18, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw_meter_bar(audio_box.x + 18, audio_box.y + 48, audio_box.w - 36, 30,
                       L"背景音乐:", app->settings.music_volume, app->settings.muted);
        draw_meter_bar(audio_box.x + 18, audio_box.y + 88, audio_box.w - 36, 30,
                       L"牌局音效:", app->settings.sfx_volume, app->settings.muted);
    }

    /* Display preview card */
    video_box = ui_rect_make(r->x + 28, r->y + 244, r->w - 56, r->h - 272);
    if (video_box.h < 180) video_box.h = 180;
    ui_draw_panel_box(&video_box, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect title_r = ui_rect_make(video_box.x + 18, video_box.y + 14, video_box.w - 36, 28);
        UiRect info_r = ui_rect_make(video_box.x + 18, video_box.y + 50, video_box.w - 36, 110);
        UiRect mon_r = ui_rect_make(video_box.x + video_box.w / 2 - 110,
                                    video_box.y + video_box.h - 126, 220, 108);
        UiRect win_r;
        UiRenderState rs;
        int sm = app->settings.screen_mode;
        int ae = app->settings.anim_enabled ? 1 : 0;

        ui_render_get_state(&rs);
        ui_draw_text_rect(&title_r, L"画面与显示配置", UI_COL_ACCENT, 18, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        swprintf(buf, 256,
                 L"当前屏幕模式: %ls (切换即刻生效)\n"
                 L"渲染分辨率: %d x %d (%ls)\n"
                 L"窗口输出尺寸: %d x %d%ls\n"
                 L"界面动画开关: %ls",
                 (sm >= 0 && sm < 3) ? k_screen_opts[sm] : L"窗口化",
                 rs.render_w, rs.render_h,
                 rs.scaled ? L"离屏缩放" : L"1:1 原生",
                 rs.display_w, rs.display_h,
                 (rs.scaled && (rs.viewport_x > 0 || rs.viewport_y > 0)) ? L" (等比黑边)" : L"",
                 ae ? L"开启" : L"关闭");
        ui_draw_text_rect(&info_r, buf, UI_COL_TEXT, 16, 0, DT_LEFT | DT_TOP);

        /* Schematic monitor preview */
        ui_draw_panel_box(&mon_r, RGB(18, 24, 34), UI_COL_BORDER, 8);
        if (sm == UI_SCREEN_WINDOWED) {
            win_r = ui_rect_make(mon_r.x + 28, mon_r.y + 18, mon_r.w - 56, mon_r.h - 36);
            ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT, 4);
            ui_draw_text_rect(&win_r, L"窗口模式", UI_COL_TEXT, 14, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (sm == UI_SCREEN_BORDERLESS) {
            win_r = ui_rect_make(mon_r.x + 4, mon_r.y + 4, mon_r.w - 8, mon_r.h - 8);
            ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, RGB(92, 206, 160), 2);
            ui_draw_text_rect(&win_r, L"无边框全屏", UI_COL_TEXT, 15, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            win_r = ui_rect_make(mon_r.x + 2, mon_r.y + 2, mon_r.w - 4, mon_r.h - 4);
            ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT_HOVER, 0);
            ui_draw_text_rect(&win_r, L"独占式全屏", UI_COL_ACCENT_HOVER, 15, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void page_settings_init(PageSettings* ps, AppState* app)
{
    UiRect zero = ui_rect_make(0, 0, 100, 40);
    const wchar_t* res_opts[UI_RESOLUTION_COUNT];
    int i;
    if (!ps || !app) return;
    memset(ps, 0, sizeof(*ps));

    for (i = 0; i < UI_RESOLUTION_COUNT; ++i) {
        res_opts[i] = ui_resolution_label(i);
    }

    menu_scaffold_init(&ps->sc, L"游戏设置", L"音频、动画、屏幕模式与渲染分辨率");

    widget_slider_init(&ps->sld_music, zero, L"音乐音量", 0, 100, app->settings.music_volume);
    widget_slider_init(&ps->sld_sfx, zero, L"音效音量", 0, 100, app->settings.sfx_volume);
    widget_checkbox_init(&ps->chk_mute, zero, L"全部静音", app->settings.muted);
    widget_checkbox_init(&ps->chk_anim, zero, L"开启界面动画",
                         app->settings.anim_enabled);
    widget_dropdown_init(&ps->dd_screen_mode, zero, L"屏幕模式",
                         k_screen_opts, 3, app->settings.screen_mode);
    widget_dropdown_init(&ps->dd_resolution, zero, L"渲染分辨率",
                         res_opts, UI_RESOLUTION_COUNT, app->settings.resolution_idx);
    widget_button_init(&ps->btn_back, zero, L"返回主菜单", 0);

    menu_scaffold_add_slider(&ps->sc, ID_SET_MUSIC, &ps->sld_music, 48, 10);
    menu_scaffold_add_slider(&ps->sc, ID_SET_SFX, &ps->sld_sfx, 48, 10);
    menu_scaffold_add_checkbox(&ps->sc, ID_SET_MUTE, &ps->chk_mute, 36, 12);
    menu_scaffold_add_checkbox(&ps->sc, ID_SET_ANIM, &ps->chk_anim, 36, 12);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_SCREEN, &ps->dd_screen_mode, 56, 12);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_RESOLUTION, &ps->dd_resolution, 56, 20);
    menu_scaffold_add_button(&ps->sc, ID_SET_BACK, &ps->btn_back, 46, 0);

    page_settings_layout(ps, app->win_w, app->win_h);
}

void page_settings_sync(PageSettings* ps, const AppState* app)
{
    if (!ps || !app) return;
    ps->sld_music.value = clamp_range(app->settings.music_volume, 0, 100);
    ps->sld_sfx.value = clamp_range(app->settings.sfx_volume, 0, 100);
    ps->chk_mute.checked = app->settings.muted ? 1 : 0;
    ps->chk_anim.checked = app->settings.anim_enabled ? 1 : 0;
    ps->dd_screen_mode.selected = clamp_range(app->settings.screen_mode, 0, 2);
    ps->dd_resolution.selected = clamp_range(app->settings.resolution_idx, 0, UI_RESOLUTION_COUNT - 1);
    ps->sld_music.dragging = 0;
    ps->sld_sfx.dragging = 0;
    ps->sfx_preview_dirty = 0;
    ps->settings_dirty = 0;
}

void page_settings_layout(PageSettings* ps, int win_w, int win_h)
{
    if (!ps) return;
    menu_scaffold_layout(&ps->sc, win_w, win_h);
}

SettingsAction page_settings_handle(PageSettings* ps, AppState* app, const ExMessage* msg)
{
    SettingsRightCtx ctx;
    int id = 0;

    if (!ps || !app || !msg) return SETTINGS_ACT_NONE;
    ctx.app = app;
    menu_scaffold_set_right(&ps->sc, settings_right_draw, NULL, &ctx);

    if (menu_scaffold_handle(&ps->sc, msg, &id)) {
        switch (id) {
        case ID_SET_MUSIC:
            app->settings.music_volume = ps->sld_music.value;
            apply_audio_from_settings(app);
            ps->settings_dirty = 1;
            break;
        case ID_SET_SFX:
            app->settings.sfx_volume = ps->sld_sfx.value;
            apply_audio_from_settings(app);
            ps->settings_dirty = 1;
            trigger_sfx_preview(ps, app, 0);
            break;
        case ID_SET_MUTE:
            app->settings.muted = ps->chk_mute.checked;
            apply_audio_from_settings(app);
            if (!app->settings.muted) {
                sound_play(SND_CLICK);
            }
            settings_store_save(&app->settings);
            ps->settings_dirty = 0;
            break;
        case ID_SET_ANIM:
            app->settings.anim_enabled = ps->chk_anim.checked ? 1 : 0;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            break;
        case ID_SET_SCREEN: {
            int rw = 1280, rh = 720;
            app->settings.screen_mode = ps->dd_screen_mode.selected;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            ui_resolution_get(app->settings.resolution_idx, &rw, &rh);
            ui_apply_screen_mode(app->settings.screen_mode, rw, rh,
                                 &app->win_w, &app->win_h);
            return SETTINGS_ACT_RESIZED;
        }
        case ID_SET_RESOLUTION: {
            int rw = 1280, rh = 720;
            app->settings.resolution_idx = ps->dd_resolution.selected;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            ui_resolution_get(app->settings.resolution_idx, &rw, &rh);
            ui_apply_screen_mode(app->settings.screen_mode, rw, rh,
                                 &app->win_w, &app->win_h);
            return SETTINGS_ACT_RESIZED;
        }
        case ID_SET_BACK:
            if (ps->settings_dirty) {
                settings_store_save(&app->settings);
                ps->settings_dirty = 0;
            }
            ps->sfx_preview_dirty = 0;
            sound_play(SND_CLICK);
            menu_scaffold_collapse_dropdowns(&ps->sc);
            return SETTINGS_ACT_BACK;
        default:
            break;
        }
    }

    if (msg->message == WM_LBUTTONUP) {
        if (ps->sfx_preview_dirty) {
            trigger_sfx_preview(ps, app, 1);
        }
        if (ps->settings_dirty) {
            settings_store_save(&app->settings);
            ps->settings_dirty = 0;
        }
    }

    return SETTINGS_ACT_NONE;
}

void page_settings_draw(const PageSettings* ps, const AppState* app)
{
    SettingsRightCtx ctx;
    if (!ps || !app) return;
    ctx.app = app;
    ((PageSettings*)ps)->sc.right_draw = settings_right_draw;
    ((PageSettings*)ps)->sc.right_user = &ctx;
    menu_scaffold_draw(&ps->sc);
}
