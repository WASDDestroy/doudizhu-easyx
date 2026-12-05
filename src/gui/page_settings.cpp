#include "page_settings.h"
#include "sound.h"
#include "settings_store.h"
#include "avatar_gui.h"
#include "res_gui.h"
#include "res_store.h"
#include "widget_glow.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum {
    ID_SET_MUSIC      = 201,
    ID_SET_SFX        = 202,
    ID_SET_MUTE       = 203,
    ID_SET_ANIM       = 204,
    ID_SET_QUICK_MSG  = 205,
    ID_SET_FPS_LIMIT  = 206,
    ID_SET_SCREEN     = 207,
    ID_SET_MONITOR    = 208,
    ID_SET_RESOLUTION = 209,
    ID_SET_UI_SCALE   = 210,
    ID_SET_AVATAR_PICK = 211,
    ID_SET_AVATAR_CLR  = 212,
    ID_SET_RES_PACKS   = 213,
    ID_SET_CACHE_INFO  = 214,
    ID_SET_CACHE_CLR   = 215,
    ID_SET_BACK_MENU   = 216,
    ID_SET_BACK_GAME   = 217
};

static const wchar_t* k_screen_opts[3] = {
    L"窗口化",
    L"无边框全屏",
    L"全屏"
};

static const wchar_t* k_monitor_auto_opt = L"自动 (跟随当前窗口)";

typedef struct {
    AppState*     app;
    PageSettings* ps;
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
    int lbl_w = ui_dp(90);
    int bar_x = x + ui_dp(94);
    int val_w = ui_dp(48);
    int bar_w = w - ui_dp(148);
    int pad6 = ui_dp(6);
    int pad4 = ui_dp(4);
    UiRect lbl_r;
    UiRect bar_r;
    UiRect val_r;
    wchar_t vbuf[32];
    int fill_w;

    if (bar_w < ui_dp(40)) bar_w = ui_dp(40);
    lbl_r = ui_rect_make(x, y, lbl_w, h);
    bar_r = ui_rect_make(bar_x, y + pad6, bar_w, h - pad6 * 2);
    val_r = ui_rect_make(x + w - val_w, y, val_w, h);

    ui_draw_text_rect(&lbl_r, label, UI_COL_TEXT, 16, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui_draw_panel_box(&bar_r, RGB(42, 52, 70), UI_COL_BORDER, 4);

    fill_w = (muted ? 0 : val) * bar_r.w / 100;
    if (fill_w > pad4) {
        int o1 = ui_dp_min1(1);
        UiRect fill_r = ui_rect_make(bar_r.x + o1, bar_r.y + o1,
                                     fill_w - o1 * 2, bar_r.h - o1 * 2);
        ui_draw_panel_box(&fill_r, UI_COL_PRIMARY_BTN, UI_COL_PRIMARY_HOVER, 3);
    }

    swprintf(vbuf, 32, muted ? L"静音" : L"%d%%", val);
    ui_draw_text_rect(&val_r, vbuf, muted ? UI_COL_DANGER : UI_COL_ACCENT,
                      15, 1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

static void refresh_res_cache_stats(PageSettings* ps)
{
    char dir[DDZ_RES_PATH_MAX];
    uint64_t bytes = 0ULL;
    int files = 0;
    wchar_t sz_buf[48];
    wchar_t line[96];

    if (!ps) return;
    dir[0] = '\0';
    if (ddz_res_default_cache_dir(dir, (int)sizeof(dir)) > 0) {
        ddz_res_cache_stats(dir, &bytes, &files);
    } else {
        ddz_res_cache_stats(NULL, &bytes, &files);
    }
    ps->cache_bytes = bytes;
    ps->cache_files = files;

    res_gui_format_bytes(bytes, sz_buf, 48);
    if (files > 0) {
        swprintf(line, 96, L"资源缓存: %d 个文件 (%ls)", files, sz_buf);
    } else {
        swprintf(line, 96, L"资源缓存: 空 (%ls)", sz_buf);
    }
    widget_textview_set_text(&ps->tv_res_cache, line);
}

static void extract_pack_basename_w(const char* utf8_path, wchar_t* out, int cap)
{
    wchar_t wfull[DDZ_SETTINGS_RES_DIR_CAP];
    const wchar_t* base;
    int i;
    if (!out || cap <= 0) return;
    out[0] = L'\0';
    if (!utf8_path || !utf8_path[0]) return;

    ui_utf8_to_wide(utf8_path, wfull, DDZ_SETTINGS_RES_DIR_CAP);
    base = wfull;
    for (i = 0; wfull[i] != L'\0'; ++i) {
        if ((wfull[i] == L'\\' || wfull[i] == L'/') && wfull[i + 1] != L'\0') {
            base = &wfull[i + 1];
        }
    }
    wcsncpy(out, base, (size_t)(cap - 1));
    out[cap - 1] = L'\0';
}

static int path_equal_ci_utf8(const char* a, const char* b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (ca != cb) return 0;
        ++a;
        ++b;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static void refresh_res_packs_ui(PageSettings* ps, const AppState* app)
{
    WidgetPackItem items[WIDGET_PACK_LIST_MAX];
    int n = 0;
    int i;
    wchar_t lbl[64];

    if (!ps || !app) return;
    memset(items, 0, sizeof(items));

    n = app->settings.res_pack_count;
    if (n < 0) n = 0;
    if (n > WIDGET_PACK_LIST_MAX) n = WIDGET_PACK_LIST_MAX;

    for (i = 0; i < n; ++i) {
        int item_cnt = 0;
        uint64_t total_bytes = 0u;
        char probe_err[128];

        extract_pack_basename_w(app->settings.res_packs[i], items[i].name, 96);
        ui_utf8_to_wide(app->settings.res_packs[i], items[i].path, 512);
        probe_err[0] = '\0';
        if (ddz_res_store_probe_dir(app->settings.res_packs[i],
                                    &item_cnt, &total_bytes,
                                    probe_err, (int)sizeof(probe_err)) == 0) {
            wchar_t sz_buf[32];
            res_gui_format_bytes(total_bytes, sz_buf, 32);
            swprintf(items[i].meta, 64, L"%d 项 · %ls", item_cnt, sz_buf);
            items[i].valid = 1;
        } else {
            wcsncpy(items[i].meta, L"目录无效或校验失败", 63);
            items[i].meta[63] = L'\0';
            items[i].valid = 0;
        }
    }

    widget_pack_list_set_items(&ps->pack_list, items, n);
    widget_pack_list_set_enabled(&ps->pack_list, (ps->return_page != PAGE_GAME) ? 1 : 0);

    swprintf(lbl, 64, L"资源包管理 (%d)", n);
    widget_button_set_label(&ps->btn_res_packs, lbl);
    widget_button_set_style(&ps->btn_res_packs,
                            ps->right_mode ? WIDGET_BTN_STYLE_PRIMARY : WIDGET_BTN_STYLE_NEUTRAL);
}

static void layout_pack_manager_right(PageSettings* ps)
{
    const UiRect* r;
    int compact;
    int pad;
    int top_y;
    int hdr_h;
    int list_y;
    int list_h;
    int btn_w;

    if (!ps) return;
    r = &ps->sc.right_panel;
    compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    pad = ui_dp(28);
    top_y = r->y + ui_dp(compact ? 16 : 22);
    hdr_h = ui_dp(36);
    btn_w = ui_dp(136);

    ps->btn_packs_back_preview.rect = ui_rect_make(r->x + r->w - pad - btn_w, top_y, btn_w, hdr_h);

    list_y = top_y + ui_dp(compact ? 64 : 74);
    list_h = (r->y + r->h - ui_dp(compact ? 18 : 24)) - list_y;
    if (list_h < ui_dp(180)) list_h = ui_dp(180);
    widget_pack_list_layout(&ps->pack_list,
                            ui_rect_make(r->x + pad, list_y, r->w - pad * 2, list_h));
}

static void refresh_monitor_dropdown(PageSettings* ps, const AppState* app)
{
    int i;
    int count;
    int sel = 0;

    if (!ps || !app) return;

    display_monitor_enumerate(&ps->monitors);
    ps->dd_monitor.options[0] = k_monitor_auto_opt;
    count = 1;
    for (i = 0; i < ps->monitors.count && count < WIDGET_DROPDOWN_MAX_OPTS; ++i) {
        ps->dd_monitor.options[count++] = ps->monitors.items[i].label;
    }
    ps->dd_monitor.option_count = count;

    if (app->settings.monitor_idx >= 0 || app->settings.monitor_device[0] != '\0') {
        int found = display_monitor_find_by_device(&ps->monitors, app->settings.monitor_device);
        if (found >= 0 && (1 + found) < count) {
            sel = 1 + found;
        } else if (app->settings.monitor_idx >= 0 &&
                   app->settings.monitor_idx < ps->monitors.count &&
                   (1 + app->settings.monitor_idx) < count) {
            sel = 1 + app->settings.monitor_idx;
        }
    }

    ps->dd_monitor.selected = sel;
    ps->dd_monitor.expanded = 0;
    ps->dd_monitor.hover_idx = -1;
    ps->dd_monitor.scroll_offset = 0;
}

static void draw_multi_monitor_schematic(const UiRect* area_r,
                                         const DisplayMonitorList* list,
                                         int active_idx,
                                         int screen_mode)
{
    int min_l, min_t, max_r, max_b;
    int virt_w, virt_h;
    int draw_w, draw_h, ox, oy;
    int i;

    if (!area_r || !list || list->count <= 0) return;

    min_l = list->items[0].monitor_rect.left;
    min_t = list->items[0].monitor_rect.top;
    max_r = list->items[0].monitor_rect.right;
    max_b = list->items[0].monitor_rect.bottom;
    for (i = 1; i < list->count; ++i) {
        const DisplayRect* mr = &list->items[i].monitor_rect;
        if (mr->left < min_l) min_l = mr->left;
        if (mr->top < min_t) min_t = mr->top;
        if (mr->right > max_r) max_r = mr->right;
        if (mr->bottom > max_b) max_b = mr->bottom;
    }

    virt_w = max_r - min_l;
    virt_h = max_b - min_t;
    if (virt_w <= 0) virt_w = 1920;
    if (virt_h <= 0) virt_h = 1080;

    if ((int64_t)virt_w * area_r->h >= (int64_t)area_r->w * virt_h) {
        draw_w = area_r->w;
        draw_h = (int)((int64_t)area_r->w * virt_h / virt_w);
    } else {
        draw_h = area_r->h;
        draw_w = (int)((int64_t)area_r->h * virt_w / virt_h);
    }
    {
        int min_d = ui_dp(20);
        if (draw_w < min_d) draw_w = min_d;
        if (draw_h < min_d) draw_h = min_d;
    }
    ox = area_r->x + (area_r->w - draw_w) / 2;
    oy = area_r->y + (area_r->h - draw_h) / 2;

    for (i = 0; i < list->count; ++i) {
        const DisplayRect* mr = &list->items[i].monitor_rect;
        int mx = ox + (int)((int64_t)(mr->left - min_l) * draw_w / virt_w);
        int my = oy + (int)((int64_t)(mr->top - min_t) * draw_h / virt_h);
        int mr_x = ox + (int)((int64_t)(mr->right - min_l) * draw_w / virt_w);
        int mb_y = oy + (int)((int64_t)(mr->bottom - min_t) * draw_h / virt_h);
        int mw = mr_x - mx - ui_dp(4);
        int mh = mb_y - my - ui_dp(2);
        int min_mw = ui_dp(24);
        int min_mh = ui_dp(20);
        UiRect mon_box;
        wchar_t num_buf[16];
        int is_active = (i == active_idx) ? 1 : 0;

        if (mw < min_mw) mw = min_mw;
        if (mh < min_mh) mh = min_mh;
        mon_box = ui_rect_make(mx + ui_dp_min1(2), my + ui_dp_min1(1), mw, mh);

        ui_draw_panel_box(&mon_box, RGB(18, 24, 34),
                          is_active ? UI_COL_ACCENT : UI_COL_BORDER, 4);

        if (is_active) {
            UiRect win_r;
            if (screen_mode == UI_SCREEN_WINDOWED) {
                int min_p = ui_dp(4);
                int pad_x = mw / 5;
                int pad_y = mh / 5;
                if (pad_x < min_p) pad_x = min_p;
                if (pad_y < min_p) pad_y = min_p;
                win_r = ui_rect_make(mon_box.x + pad_x, mon_box.y + pad_y,
                                     mw - pad_x * 2, mh - pad_y * 2);
                ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT, 2);
            } else if (screen_mode == UI_SCREEN_BORDERLESS) {
                int p2 = ui_dp_min1(2);
                win_r = ui_rect_make(mon_box.x + p2, mon_box.y + p2, mw - p2 * 2, mh - p2 * 2);
                ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, RGB(92, 206, 160), 1);
            } else {
                int p1 = ui_dp_min1(1);
                win_r = ui_rect_make(mon_box.x + p1, mon_box.y + p1, mw - p1 * 2, mh - p1 * 2);
                ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT_HOVER, 0);
            }
        }

        if (list->items[i].is_primary) {
            swprintf(num_buf, 16, L"%d*", i + 1);
        } else {
            swprintf(num_buf, 16, L"%d", i + 1);
        }
        ui_draw_text_rect(&mon_box, num_buf,
                          is_active ? UI_COL_ACCENT_HOVER : UI_COL_TEXT_MUTED,
                          14, is_active, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

static void draw_pack_manager_right(const UiRect* r,
                                    const PageSettings* ps,
                                    const AppState* app)
{
    int compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    int pad = ui_dp(28);
    int top_y = r->y + ui_dp(compact ? 16 : 22);
    UiRect hdr_r = ui_rect_make(r->x + pad, top_y,
                                r->w - pad * 2 - ui_dp(148), ui_dp(36));
    UiRect sub_r = ui_rect_make(r->x + pad, top_y + ui_dp(38),
                                r->w - pad * 2, ui_dp(22));
    (void)app;

    ui_draw_text_rect(&hdr_r, L"资源包管理", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui_draw_text_rect(&sub_r,
                      L"单人模式自动加载；联机模式可在联机大厅勾选使用。上方优先级更高。",
                      UI_COL_TEXT_MUTED, 14, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    widget_button_draw(&ps->btn_packs_back_preview);
    widget_pack_list_draw(&ps->pack_list);
}

static void settings_right_draw(const UiRect* r, void* user)
{
    SettingsRightCtx* ctx = (SettingsRightCtx*)user;
    const AppState* app;
    const PageSettings* ps;
    UiRect hdr_r, audio_box, video_box;
    int pad28 = ui_dp(28);
    int pad18 = ui_dp(18);
    int compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    int audio_y;
    int audio_h;
    int video_y;
    int video_h;
    wchar_t buf[640];

    if (!ctx || !ctx->app) return;
    app = ctx->app;
    ps = ctx->ps;

    if (ps && ps->right_mode == 1) {
        draw_pack_manager_right(r, ps, app);
        return;
    }

    hdr_r = ui_rect_make(r->x + pad28, r->y + ui_dp(compact ? 16 : 22),
                         r->w - pad28 * 2, ui_dp(36));
    ui_draw_text_rect(&hdr_r, L"实时参数预览", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* Audio & avatar preview row */
    audio_y = r->y + ui_dp(compact ? 58 : 78);
    audio_h = ui_dp(compact ? 124 : 148);
    {
        int full_w = r->w - pad28 * 2;
        int gap14 = ui_dp(14);
        int audio_w = (full_w - gap14) * 56 / 100;
        int av_w = full_w - gap14 - audio_w;
        UiRect av_box = ui_rect_make(r->x + pad28 + audio_w + gap14, audio_y, av_w, audio_h);
        audio_box = ui_rect_make(r->x + pad28, audio_y, audio_w, audio_h);
        ui_draw_panel_box(&audio_box, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
        {
            int row_h = ui_dp(compact ? 26 : 30);
            int row1_y = audio_box.y + ui_dp(compact ? 40 : 48);
            int row2_y = audio_box.y + ui_dp(compact ? 74 : 88);
            UiRect title_r = ui_rect_make(audio_box.x + pad18, audio_box.y + ui_dp(10),
                                          audio_box.w - pad18 * 2, ui_dp(26));
            ui_draw_text_rect(&title_r, L"音频通道状态", UI_COL_ACCENT, 18, 1,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            draw_meter_bar(audio_box.x + pad18, row1_y, audio_box.w - pad18 * 2, row_h,
                           L"背景音乐:", app->settings.music_volume, app->settings.muted);
            draw_meter_bar(audio_box.x + pad18, row2_y, audio_box.w - pad18 * 2, row_h,
                           L"牌局音效:", app->settings.sfx_volume, app->settings.muted);
        }

        ui_draw_panel_box(&av_box, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
        {
            UiRect av_title = ui_rect_make(av_box.x + pad18, av_box.y + ui_dp(10),
                                           av_box.w - pad18 * 2, ui_dp(24));
            int av_sz = ui_dp(compact ? 64 : 76);
            UiRect av_pic = ui_rect_make(av_box.x + pad18,
                                         av_box.y + ui_dp(compact ? 42 : 46),
                                         av_sz, av_sz);
            UiRect av_txt = ui_rect_make(av_pic.x + av_sz + ui_dp(12),
                                         av_pic.y,
                                         av_box.w - pad18 * 2 - av_sz - ui_dp(12),
                                         av_sz);
            wchar_t wnick[DDZ_NICK_LEN];
            const wchar_t* status_line;
            wchar_t av_info[128];
            ui_utf8_to_wide(app->lan.nick, wnick, DDZ_NICK_LEN);
            ui_draw_text_rect(&av_title, L"玩家头像预览", UI_COL_ACCENT, 18, 1,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            avatar_gui_draw_preview_box(AVATAR_SLOT_LOCAL, &av_pic,
                                        wnick[0] ? wnick : L"玩家", 1,
                                        UI_COL_ACCENT, 10);
            if (ps && ps->avatar_status[0] != L'\0') {
                status_line = ps->avatar_status;
            } else if (avatar_gui_has_local_custom()) {
                status_line = L"自定义位图 (256x256)";
            } else {
                status_line = L"默认文本头像 (魔数回落)";
            }
            swprintf(av_info, 128, L"状态: %ls\n规格: 256x256 BMP\n传输: BASE64 分片同步",
                     status_line);
            ui_draw_text_rect(&av_txt, av_info, UI_COL_TEXT_MUTED, 13, 0,
                              DT_LEFT | DT_VCENTER | DT_WORDBREAK);
        }
    }

    /* Display preview card */
    video_y = audio_box.y + audio_box.h + ui_dp(compact ? 12 : 18);
    video_h = (r->y + r->h - ui_dp(compact ? 18 : 28)) - video_y;
    if (video_h < ui_dp(180)) video_h = ui_dp(180);
    video_box = ui_rect_make(r->x + pad28, video_y, r->w - pad28 * 2, video_h);
    ui_draw_panel_box(&video_box, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect title_r = ui_rect_make(video_box.x + pad18, video_box.y + ui_dp(12),
                                      video_box.w - pad18 * 2, ui_dp(28));
        int info_y = video_box.y + ui_dp(44);
        int info_h = ui_dp(190);
        UiRect info_r = ui_rect_make(video_box.x + pad18, info_y,
                                     video_box.w - pad18 * 2, info_h);
        UiRenderState rs;
        int sm = app->settings.screen_mode;
        int ae = app->settings.anim_enabled ? 1 : 0;
        int fps_idx = clamp_range(app->settings.fps_limit_idx, 0, UI_FPS_LIMIT_COUNT - 1);
        int res_idx = clamp_range(app->settings.resolution_idx, 0, UI_RESOLUTION_COUNT - 1);
        int target_hz = ui_frame_get_target_hz();
        int mon_count = 1;
        int active_idx = 0;
        int is_auto;
        int dpi_pct;
        int eff_pct;
        int schem_top;
        int schem_avail_h;
        wchar_t mon_text[128];
        wchar_t fps_text[64];
        wchar_t scale_pending[48];
        wchar_t cache_sz[48];
        wchar_t packs_line[128];

        ui_render_get_state(&rs);
        res_gui_format_bytes(ps ? ps->cache_bytes : 0ULL, cache_sz, 48);
        if (app->settings.res_pack_count > 0) {
            wchar_t top_name[64];
            extract_pack_basename_w(app->settings.res_packs[0], top_name, 64);
            swprintf(packs_line, 128, L"%d 个 (最高优先: %ls)",
                     app->settings.res_pack_count,
                     top_name[0] ? top_name : L"-");
        } else {
            wcscpy(packs_line, L"0 个 (使用内置默认资源)");
        }
        dpi_pct = (rs.monitor_dpi * 100 + 48) / 96;
        eff_pct = (int)(rs.ui_scale * 100.0f + 0.5f);
        if (ps && ps->ui_scale_pending_apply) {
            swprintf(scale_pending, 48, L" -> 待应用 %d%% (松开生效)",
                     display_ui_scale_sanitize_pct(ps->sld_ui_scale.value));
        } else {
            scale_pending[0] = L'\0';
        }
        is_auto = (app->settings.monitor_idx < 0 &&
                   app->settings.monitor_device[0] == '\0') ? 1 : 0;
        if (ps && ps->monitors.count > 0) {
            int cur_win_idx = display_monitor_find_by_hwnd(&ps->monitors, GetHWnd());
            if (cur_win_idx < 0) cur_win_idx = rs.monitor_index;
            active_idx = display_monitor_resolve_index(&ps->monitors,
                                                       app->settings.monitor_idx,
                                                       app->settings.monitor_device,
                                                       cur_win_idx);
            if (active_idx < 0 || active_idx >= ps->monitors.count) active_idx = 0;
            mon_count = ps->monitors.count;
            if (is_auto) {
                swprintf(mon_text, 128, L"自动 -> %ls", ps->monitors.items[active_idx].label);
            } else {
                swprintf(mon_text, 128, L"%ls", ps->monitors.items[active_idx].label);
            }
        } else {
            swprintf(mon_text, 128, L"显示器 1 (主)");
        }

        if (fps_idx == UI_FPS_MONITOR) {
            swprintf(fps_text, 64, L"跟随显示器 (%d Hz)", target_hz);
        } else {
            swprintf(fps_text, 64, L"%ls", ui_fps_limit_label(fps_idx));
        }

        ui_draw_text_rect(&title_r, L"画面与显示配置", UI_COL_ACCENT, 18, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        swprintf(buf, 640,
                 L"当前屏幕模式: %ls (切换即刻生效)\n"
                 L"目标显示器: %ls (共 %d 台)\n"
                 L"渲染分辨率: %d x %d (%ls · %ls)\n"
                 L"窗口输出尺寸: %d x %d%ls\n"
                 L"界面缩放: %d%% (系统 DPI %d%% × 用户 %d%%%ls · 逻辑 %dx%d dp)%ls\n"
                 L"帧率上限: %ls\n"
                 L"界面动画开关: %ls   ·   对局短消息: %ls\n"
                 L"已加载资源包: %ls\n"
                 L"本地资源缓存: %d 个文件 (%ls)",
                 (sm >= 0 && sm < 3) ? k_screen_opts[sm] : L"窗口化",
                 mon_text,
                 mon_count,
                 rs.render_w, rs.render_h,
                 ui_resolution_aspect(res_idx),
                 rs.scaled ? L"离屏缩放" : L"1:1 原生",
                 rs.display_w, rs.display_h,
                 (rs.scaled && (rs.viewport_x > 0 || rs.viewport_y > 0)) ? L" (等比黑边)" : L"",
                 eff_pct,
                 dpi_pct,
                 rs.ui_scale_user_pct,
                 rs.ui_scale_clamped ? L" · 已安全钳位" : L"",
                 rs.logical_w,
                 rs.logical_h,
                 scale_pending,
                 fps_text,
                 ae ? L"开启" : L"关闭",
                 app->settings.show_quick_messages ? L"开启" : L"关闭",
                 packs_line,
                 ps ? ps->cache_files : 0,
                 cache_sz);
        ui_draw_text_rect(&info_r, buf, UI_COL_TEXT, 15, 0, DT_LEFT | DT_TOP);

        /* Schematic monitor preview */
        schem_top = info_r.y + info_r.h + ui_dp(8);
        schem_avail_h = (video_box.y + video_box.h - ui_dp(12)) - schem_top;
        if (schem_avail_h >= ui_dp(52)) {
            int schem_h = ui_dp(104);
            int schem_y;
            if (schem_h > schem_avail_h) schem_h = schem_avail_h;
            schem_y = schem_top + (schem_avail_h - schem_h) / 2;

            if (ps && ps->monitors.count >= 2) {
                int area_w = video_box.w - ui_dp(56);
                int max_aw = ui_dp(380);
                int min_aw = ui_dp(160);
                UiRect area_r;
                if (area_w > max_aw) area_w = max_aw;
                if (area_w < min_aw) area_w = min_aw;
                area_r = ui_rect_make(video_box.x + (video_box.w - area_w) / 2,
                                      schem_y, area_w, schem_h);
                draw_multi_monitor_schematic(&area_r, &ps->monitors, active_idx, sm);
            } else {
                int mw = ui_dp(220);
                UiRect mon_r = ui_rect_make(video_box.x + (video_box.w - mw) / 2,
                                            schem_y, mw, schem_h);
                UiRect win_r;
                ui_draw_panel_box(&mon_r, RGB(18, 24, 34), UI_COL_BORDER, 8);
                if (sm == UI_SCREEN_WINDOWED) {
                    int px = ui_dp(28), py = ui_dp(18);
                    if (py * 2 >= mon_r.h - ui_dp(16)) py = mon_r.h / 5;
                    win_r = ui_rect_make(mon_r.x + px, mon_r.y + py,
                                         mon_r.w - px * 2, mon_r.h - py * 2);
                    ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT, 4);
                    ui_draw_text_rect(&win_r, L"窗口模式", UI_COL_TEXT, 14, 1,
                                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else if (sm == UI_SCREEN_BORDERLESS) {
                    int p4 = ui_dp_min1(4);
                    win_r = ui_rect_make(mon_r.x + p4, mon_r.y + p4,
                                         mon_r.w - p4 * 2, mon_r.h - p4 * 2);
                    ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, RGB(92, 206, 160), 2);
                    ui_draw_text_rect(&win_r, L"无边框全屏", UI_COL_TEXT, 15, 1,
                                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                } else {
                    int p2 = ui_dp_min1(2);
                    win_r = ui_rect_make(mon_r.x + p2, mon_r.y + p2,
                                         mon_r.w - p2 * 2, mon_r.h - p2 * 2);
                    ui_draw_panel_box(&win_r, UI_COL_TABLE_FELT, UI_COL_ACCENT_HOVER, 0);
                    ui_draw_text_rect(&win_r, L"独占式全屏", UI_COL_ACCENT_HOVER, 15, 1,
                                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
        }
    }
}

void page_settings_init(PageSettings* ps, AppState* app)
{
    UiRect zero = ui_rect_make(0, 0, 100, 40);
    const wchar_t* res_opts[UI_RESOLUTION_COUNT];
    const wchar_t* fps_opts[UI_FPS_LIMIT_COUNT];
    int i;
    if (!ps || !app) return;
    memset(ps, 0, sizeof(*ps));

    for (i = 0; i < UI_RESOLUTION_COUNT; ++i) {
        res_opts[i] = ui_resolution_label(i);
    }
    for (i = 0; i < UI_FPS_LIMIT_COUNT; ++i) {
        fps_opts[i] = ui_fps_limit_label(i);
    }

    menu_scaffold_init(&ps->sc, L"游戏设置", L"音频、动画、显示器与画面设置");

    widget_slider_init(&ps->sld_music, zero, L"音乐音量", 0, 100, app->settings.music_volume);
    widget_slider_init(&ps->sld_sfx, zero, L"音效音量", 0, 100, app->settings.sfx_volume);
    widget_checkbox_init(&ps->chk_mute, zero, L"全部静音", app->settings.muted);
    widget_checkbox_init(&ps->chk_anim, zero, L"开启界面动画",
                         app->settings.anim_enabled);
    widget_checkbox_init(&ps->chk_quick_msg, zero, L"显示对局短消息",
                         app->settings.show_quick_messages);
    widget_dropdown_init(&ps->dd_fps_limit, zero, L"帧率上限",
                         fps_opts, UI_FPS_LIMIT_COUNT, app->settings.fps_limit_idx);
    widget_dropdown_init(&ps->dd_screen_mode, zero, L"屏幕模式",
                         k_screen_opts, 3, app->settings.screen_mode);
    widget_dropdown_init(&ps->dd_monitor, zero, L"目标显示器",
                         &k_monitor_auto_opt, 1, 0);
    refresh_monitor_dropdown(ps, app);
    widget_dropdown_init(&ps->dd_resolution, zero, L"渲染分辨率",
                         res_opts, UI_RESOLUTION_COUNT, app->settings.resolution_idx);
    widget_slider_init(&ps->sld_ui_scale, zero, L"界面缩放比例",
                       DISPLAY_UI_SCALE_MIN_PCT, DISPLAY_UI_SCALE_MAX_PCT,
                       app->settings.ui_scale_pct);
    widget_slider_set_step(&ps->sld_ui_scale, DISPLAY_UI_SCALE_STEP_PCT);
    widget_slider_set_suffix(&ps->sld_ui_scale, L"%");
    widget_button_init(&ps->btn_avatar_pick, zero, L"选择位图头像 (256x256)", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&ps->btn_avatar_clear, zero, L"恢复默认文本头像", WIDGET_BTN_STYLE_NEUTRAL);
    ps->btn_avatar_clear.enabled = avatar_gui_has_local_custom();
    widget_button_init(&ps->btn_res_packs, zero, L"资源包管理 (0)", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&ps->btn_packs_back_preview, zero, L"返回参数预览", WIDGET_BTN_STYLE_NEUTRAL);
    widget_pack_list_init(&ps->pack_list, ui_rect_make(0, 0, 500, 400));
    widget_textview_init(&ps->tv_res_cache, zero, L"资源缓存: 0 个文件 (0 B)", 14, 0,
                         UI_COL_TEXT_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    widget_button_init(&ps->btn_res_cache_clear, zero, L"清理资源缓存", WIDGET_BTN_STYLE_NEUTRAL);
    refresh_res_cache_stats(ps);
    widget_button_init(&ps->btn_back_menu, zero, L"返回主菜单", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&ps->btn_back_game, zero, L"返回游戏", WIDGET_BTN_STYLE_PRIMARY);

    menu_scaffold_add_slider(&ps->sc, ID_SET_MUSIC, &ps->sld_music, 44, 6);
    menu_scaffold_add_slider(&ps->sc, ID_SET_SFX, &ps->sld_sfx, 44, 6);
    menu_scaffold_add_checkbox(&ps->sc, ID_SET_MUTE, &ps->chk_mute, 30, 6);
    menu_scaffold_add_checkbox(&ps->sc, ID_SET_ANIM, &ps->chk_anim, 30, 6);
    menu_scaffold_add_checkbox(&ps->sc, ID_SET_QUICK_MSG, &ps->chk_quick_msg, 30, 8);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_FPS_LIMIT, &ps->dd_fps_limit, 50, 8);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_SCREEN, &ps->dd_screen_mode, 50, 8);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_MONITOR, &ps->dd_monitor, 50, 8);
    menu_scaffold_add_dropdown(&ps->sc, ID_SET_RESOLUTION, &ps->dd_resolution, 50, 8);
    menu_scaffold_add_slider(&ps->sc, ID_SET_UI_SCALE, &ps->sld_ui_scale, 44, 10);
    menu_scaffold_add_button(&ps->sc, ID_SET_AVATAR_PICK, &ps->btn_avatar_pick, 38, 8);
    menu_scaffold_add_button(&ps->sc, ID_SET_AVATAR_CLR, &ps->btn_avatar_clear, 38, 10);
    menu_scaffold_add_button(&ps->sc, ID_SET_RES_PACKS, &ps->btn_res_packs, 38, 10);
    menu_scaffold_add_textview(&ps->sc, ID_SET_CACHE_INFO, &ps->tv_res_cache, 24, 4);
    menu_scaffold_add_button(&ps->sc, ID_SET_CACHE_CLR, &ps->btn_res_cache_clear, 38, 10);

    ps->right_mode = 0;
    refresh_res_packs_ui(ps, app);
    page_settings_set_return_page(ps, PAGE_MENU, app->win_w, app->win_h);
}

void page_settings_set_return_page(PageSettings* ps, PageId return_page,
                                   int win_w, int win_h)
{
    if (!ps) return;
    menu_scaffold_remove_item(&ps->sc, ID_SET_BACK_MENU);
    menu_scaffold_remove_item(&ps->sc, ID_SET_BACK_GAME);
    ps->btn_back_menu.pressed = 0;
    widget_hover_reset(&ps->btn_back_menu.hover);
    ps->btn_back_game.pressed = 0;
    widget_hover_reset(&ps->btn_back_game.hover);
    menu_scaffold_collapse_dropdowns(&ps->sc);

    ps->return_page = return_page;
    widget_pack_list_set_enabled(&ps->pack_list, (return_page != PAGE_GAME) ? 1 : 0);
    if (return_page == PAGE_GAME) {
        wcsncpy(ps->sc.subtitle, L"对局进行中 · 设置即时生效", 95);
        ps->sc.subtitle[95] = L'\0';
        menu_scaffold_add_button(&ps->sc, ID_SET_BACK_GAME, &ps->btn_back_game, 42, 0);
    } else {
        wcsncpy(ps->sc.subtitle, L"音频、动画、显示器与画面设置", 95);
        ps->sc.subtitle[95] = L'\0';
        menu_scaffold_add_button(&ps->sc, ID_SET_BACK_MENU, &ps->btn_back_menu, 42, 0);
    }
    page_settings_layout(ps, win_w, win_h);
}

void page_settings_sync(PageSettings* ps, const AppState* app)
{
    if (!ps || !app) return;
    ps->sld_music.value = clamp_range(app->settings.music_volume, 0, 100);
    ps->sld_sfx.value = clamp_range(app->settings.sfx_volume, 0, 100);
    ps->chk_mute.checked = app->settings.muted ? 1 : 0;
    ps->chk_anim.checked = app->settings.anim_enabled ? 1 : 0;
    ps->chk_quick_msg.checked = app->settings.show_quick_messages ? 1 : 0;
    widget_anim_set_enabled(app->settings.anim_enabled);
    ps->dd_fps_limit.selected = clamp_range(app->settings.fps_limit_idx, 0, UI_FPS_LIMIT_COUNT - 1);
    ps->dd_fps_limit.expanded = 0;
    ps->dd_fps_limit.hover_idx = -1;
    ps->dd_fps_limit.scroll_offset = 0;
    ps->dd_screen_mode.selected = clamp_range(app->settings.screen_mode, 0, 2);
    ps->dd_screen_mode.expanded = 0;
    ps->dd_screen_mode.hover_idx = -1;
    ps->dd_screen_mode.scroll_offset = 0;
    refresh_monitor_dropdown(ps, app);
    ps->dd_resolution.selected = clamp_range(app->settings.resolution_idx, 0, UI_RESOLUTION_COUNT - 1);
    ps->dd_resolution.expanded = 0;
    ps->dd_resolution.hover_idx = -1;
    ps->dd_resolution.scroll_offset = 0;
    ps->sld_ui_scale.value = display_ui_scale_sanitize_pct(app->settings.ui_scale_pct);
    ps->sld_ui_scale.dragging = 0;
    ps->sld_music.dragging = 0;
    ps->sld_sfx.dragging = 0;
    ps->btn_back_menu.pressed = 0;
    widget_hover_reset(&ps->btn_back_menu.hover);
    ps->btn_back_game.pressed = 0;
    widget_hover_reset(&ps->btn_back_game.hover);
    ps->btn_packs_back_preview.pressed = 0;
    widget_hover_reset(&ps->btn_packs_back_preview.hover);
    ps->sfx_preview_dirty = 0;
    ps->settings_dirty = 0;
    ps->ui_scale_pending_apply = 0;
    ps->btn_avatar_clear.enabled = avatar_gui_has_local_custom();
    ps->avatar_status[0] = L'\0';
    refresh_res_cache_stats(ps);
    widget_pack_list_set_status(&ps->pack_list, NULL, 0);
    refresh_res_packs_ui(ps, app);
}

static void settings_right_event(const UiRect* r, const ExMessage* msg, void* user)
{
    SettingsRightCtx* ctx = (SettingsRightCtx*)user;
    PageSettings* ps;
    AppState* app;
    int idx_a = -1;
    int idx_b = -1;
    WidgetPackAction pact;
    (void)r;

    if (!ctx || !ctx->ps || !ctx->app || ctx->ps->right_mode != 1) return;
    ps = ctx->ps;
    app = ctx->app;

    if (widget_button_handle(&ps->btn_packs_back_preview, msg)) {
        sound_play(SND_CLICK);
        ps->right_mode = 0;
        widget_button_set_style(&ps->btn_res_packs, WIDGET_BTN_STYLE_NEUTRAL);
        return;
    }

    pact = widget_pack_list_handle(&ps->pack_list, msg, &idx_a, &idx_b);
    if (pact == WIDGET_PACK_ACT_NONE) return;
    if (ps->return_page == PAGE_GAME) return;

    if (pact == WIDGET_PACK_ACT_ADD) {
        wchar_t wdir[DDZ_SETTINGS_RES_DIR_CAP];
        char utf8_dir[DDZ_SETTINGS_RES_DIR_CAP];
        int i;
        int item_cnt = 0;
        uint64_t total_bytes = 0u;
        char probe_err[192];

        sound_play(SND_CLICK);
        if (app->settings.res_pack_count >= DDZ_SETTINGS_MAX_RES_PACKS) {
            sound_play(SND_ERROR);
            widget_pack_list_set_status(&ps->pack_list, L"已达到资源包数量上限 (16 个)", 1);
            return;
        }
        if (!res_gui_pick_dir_dialog(L"选择要添加的资源包目录", wdir, DDZ_SETTINGS_RES_DIR_CAP)) {
            return;
        }
        utf8_dir[0] = '\0';
        ui_wide_to_utf8(wdir, utf8_dir, DDZ_SETTINGS_RES_DIR_CAP);
        if (utf8_dir[0] == '\0') return;

        for (i = 0; i < app->settings.res_pack_count; ++i) {
            if (path_equal_ci_utf8(app->settings.res_packs[i], utf8_dir)) {
                sound_play(SND_ERROR);
                widget_pack_list_set_status(&ps->pack_list, L"该资源包已在列表中，可直接调整优先级", 1);
                return;
            }
        }

        probe_err[0] = '\0';
        if (ddz_res_store_probe_dir(utf8_dir, &item_cnt, &total_bytes,
                                    probe_err, (int)sizeof(probe_err)) != 0) {
            wchar_t werr[96];
            wchar_t msg_buf[128];
            sound_play(SND_ERROR);
            ui_utf8_to_wide(probe_err, werr, 96);
            swprintf(msg_buf, 128, L"资源包校验失败: %ls",
                     werr[0] ? werr : L"目录内容不合法");
            widget_pack_list_set_status(&ps->pack_list, msg_buf, 1);
            return;
        }

        snprintf(app->settings.res_packs[app->settings.res_pack_count],
                 DDZ_SETTINGS_RES_DIR_CAP, "%s", utf8_dir);
        app->settings.res_pack_count++;
        settings_store_save(&app->settings);
        ps->pack_list.selected = app->settings.res_pack_count - 1;
        refresh_res_packs_ui(ps, app);
        res_gui_apply_local_packs(&app->settings);
        {
            wchar_t ok_msg[128];
            wchar_t sz_buf[32];
            res_gui_format_bytes(total_bytes, sz_buf, 32);
            swprintf(ok_msg, 128, L"已添加资源包 (%d 项, %ls) 并立即生效", item_cnt, sz_buf);
            widget_pack_list_set_status(&ps->pack_list, ok_msg, 0);
        }
    } else if (pact == WIDGET_PACK_ACT_REMOVE) {
        int i;
        if (idx_a < 0 || idx_a >= app->settings.res_pack_count) return;
        sound_play(SND_CLICK);
        for (i = idx_a + 1; i < app->settings.res_pack_count; ++i) {
            snprintf(app->settings.res_packs[i - 1], DDZ_SETTINGS_RES_DIR_CAP,
                     "%s", app->settings.res_packs[i]);
        }
        app->settings.res_pack_count--;
        app->settings.res_packs[app->settings.res_pack_count][0] = '\0';
        settings_store_save(&app->settings);
        if (ps->pack_list.selected >= app->settings.res_pack_count) {
            ps->pack_list.selected = app->settings.res_pack_count - 1;
        }
        refresh_res_packs_ui(ps, app);
        res_gui_apply_local_packs(&app->settings);
        widget_pack_list_set_status(&ps->pack_list, L"已移除选中的资源包", 0);
    } else if (pact == WIDGET_PACK_ACT_MOVE) {
        char moved[DDZ_SETTINGS_RES_DIR_CAP];
        int i;
        if (idx_a < 0 || idx_a >= app->settings.res_pack_count ||
            idx_b < 0 || idx_b >= app->settings.res_pack_count ||
            idx_a == idx_b) {
            return;
        }
        sound_play(SND_CLICK);
        snprintf(moved, sizeof(moved), "%s", app->settings.res_packs[idx_a]);
        if (idx_a < idx_b) {
            for (i = idx_a; i < idx_b; ++i) {
                snprintf(app->settings.res_packs[i], DDZ_SETTINGS_RES_DIR_CAP,
                         "%s", app->settings.res_packs[i + 1]);
            }
        } else {
            for (i = idx_a; i > idx_b; --i) {
                snprintf(app->settings.res_packs[i], DDZ_SETTINGS_RES_DIR_CAP,
                         "%s", app->settings.res_packs[i - 1]);
            }
        }
        snprintf(app->settings.res_packs[idx_b], DDZ_SETTINGS_RES_DIR_CAP, "%s", moved);
        settings_store_save(&app->settings);
        ps->pack_list.selected = idx_b;
        refresh_res_packs_ui(ps, app);
        res_gui_apply_local_packs(&app->settings);
        {
            wchar_t mv_msg[128];
            swprintf(mv_msg, 128, L"已调整至优先级 #%d 并立即生效", idx_b + 1);
            widget_pack_list_set_status(&ps->pack_list, mv_msg, 0);
        }
    } else if (pact == WIDGET_PACK_ACT_CLEAR) {
        if (app->settings.res_pack_count <= 0) return;
        sound_play(SND_CLICK);
        memset(app->settings.res_packs, 0, sizeof(app->settings.res_packs));
        app->settings.res_pack_count = 0;
        settings_store_save(&app->settings);
        ps->pack_list.selected = -1;
        refresh_res_packs_ui(ps, app);
        res_gui_apply_local_packs(&app->settings);
        widget_pack_list_set_status(&ps->pack_list, L"已清空所有资源包，恢复内置默认资源", 0);
    }
}

static SettingsAction leave_settings_action(PageSettings* ps, AppState* app,
                                            SettingsAction act)
{
    if (ps->ui_scale_pending_apply) {
        ps->ui_scale_pending_apply = 0;
        ps->sld_ui_scale.dragging = 0;
        app->settings.ui_scale_pct = display_ui_scale_sanitize_pct(ps->sld_ui_scale.value);
        ui_apply_ui_scale(app->settings.ui_scale_pct);
        ps->settings_dirty = 1;
    }
    if (ps->settings_dirty) {
        settings_store_save(&app->settings);
        ps->settings_dirty = 0;
    }
    ps->sfx_preview_dirty = 0;
    sound_play(SND_CLICK);
    menu_scaffold_collapse_dropdowns(&ps->sc);
    return act;
}

void page_settings_layout(PageSettings* ps, int win_w, int win_h)
{
    if (!ps) return;
    menu_scaffold_layout(&ps->sc, win_w, win_h);
    layout_pack_manager_right(ps);
}

SettingsAction page_settings_handle(PageSettings* ps, AppState* app, const ExMessage* msg)
{
    SettingsRightCtx ctx;
    int id = 0;

    if (!ps || !app || !msg) return SETTINGS_ACT_NONE;
    if (msg->message == WM_KEYDOWN && msg->vkcode == VK_ESCAPE) {
        if (ps->dd_fps_limit.expanded || ps->dd_screen_mode.expanded ||
            ps->dd_monitor.expanded || ps->dd_resolution.expanded) {
            menu_scaffold_collapse_dropdowns(&ps->sc);
            return SETTINGS_ACT_NONE;
        }
        if (ps->right_mode == 1) {
            sound_play(SND_CLICK);
            ps->right_mode = 0;
            widget_button_set_style(&ps->btn_res_packs, WIDGET_BTN_STYLE_NEUTRAL);
            return SETTINGS_ACT_NONE;
        }
        return leave_settings_action(ps, app,
                                     (ps->return_page == PAGE_GAME)
                                         ? SETTINGS_ACT_BACK_GAME
                                         : SETTINGS_ACT_BACK);
    }

    ctx.app = app;
    ctx.ps = ps;
    menu_scaffold_set_right(&ps->sc, settings_right_draw, settings_right_event, &ctx);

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
            widget_anim_set_enabled(app->settings.anim_enabled);
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            break;
        case ID_SET_QUICK_MSG:
            app->settings.show_quick_messages = ps->chk_quick_msg.checked ? 1 : 0;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            break;
        case ID_SET_FPS_LIMIT:
            app->settings.fps_limit_idx = ps->dd_fps_limit.selected;
            ui_frame_set_fps_limit(app->settings.fps_limit_idx);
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
                                 app->settings.monitor_idx,
                                 app->settings.monitor_device,
                                 &app->win_w, &app->win_h);
            refresh_monitor_dropdown(ps, app);
            return SETTINGS_ACT_RESIZED;
        }
        case ID_SET_MONITOR: {
            int rw = 1280, rh = 720;
            if (ps->dd_monitor.selected <= 0) {
                app->settings.monitor_idx = -1;
                app->settings.monitor_device[0] = '\0';
            } else {
                int idx = ps->dd_monitor.selected - 1;
                if (idx >= 0 && idx < ps->monitors.count) {
                    app->settings.monitor_idx = ps->monitors.items[idx].index;
                    strncpy(app->settings.monitor_device,
                            ps->monitors.items[idx].device_name,
                            DDZ_SETTINGS_MONITOR_DEV_CAP - 1);
                    app->settings.monitor_device[DDZ_SETTINGS_MONITOR_DEV_CAP - 1] = '\0';
                }
            }
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            ui_resolution_get(app->settings.resolution_idx, &rw, &rh);
            ui_apply_screen_mode(app->settings.screen_mode, rw, rh,
                                 app->settings.monitor_idx,
                                 app->settings.monitor_device,
                                 &app->win_w, &app->win_h);
            refresh_monitor_dropdown(ps, app);
            return SETTINGS_ACT_RESIZED;
        }
        case ID_SET_RESOLUTION: {
            int rw = 1280, rh = 720;
            app->settings.resolution_idx = ps->dd_resolution.selected;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            ui_resolution_get(app->settings.resolution_idx, &rw, &rh);
            ui_apply_screen_mode(app->settings.screen_mode, rw, rh,
                                 app->settings.monitor_idx,
                                 app->settings.monitor_device,
                                 &app->win_w, &app->win_h);
            refresh_monitor_dropdown(ps, app);
            return SETTINGS_ACT_RESIZED;
        }
        case ID_SET_UI_SCALE:
            ps->ui_scale_pending_apply = 1;
            break;
        case ID_SET_AVATAR_PICK: {
            wchar_t wpath[DDZ_SETTINGS_AVATAR_PATH_CAP];
            wchar_t err_w[96];
            err_w[0] = L'\0';
            sound_play(SND_CLICK);
            if (avatar_gui_pick_file_dialog(wpath, DDZ_SETTINGS_AVATAR_PATH_CAP)) {
                if (avatar_gui_load_local_file(wpath, err_w, 96)) {
                    ui_wide_to_utf8(wpath, app->settings.avatar_path,
                                    DDZ_SETTINGS_AVATAR_PATH_CAP);
                    settings_store_save(&app->settings);
                    ps->btn_avatar_clear.enabled = 1;
                    wcsncpy(ps->avatar_status, L"已载入 256x256 位图", 95);
                    ps->avatar_status[95] = L'\0';
                    if (app->client && ddz_client_connected(app->client)) {
                        ddz_client_set_avatar_b64(app->client, avatar_gui_local_b64());
                    }
                } else {
                    sound_play(SND_ERROR);
                    wcsncpy(ps->avatar_status, err_w[0] ? err_w : L"头像加载失败", 95);
                    ps->avatar_status[95] = L'\0';
                }
            }
            break;
        }
        case ID_SET_AVATAR_CLR:
            sound_play(SND_CLICK);
            avatar_gui_clear_local();
            app->settings.avatar_path[0] = '\0';
            settings_store_save(&app->settings);
            ps->btn_avatar_clear.enabled = 0;
            wcsncpy(ps->avatar_status, L"已恢复默认文本头像", 95);
            ps->avatar_status[95] = L'\0';
            if (app->client && ddz_client_connected(app->client)) {
                ddz_client_set_avatar_b64(app->client, avatar_gui_local_b64());
            }
            break;
        case ID_SET_RES_PACKS:
            sound_play(SND_CLICK);
            ps->right_mode = !ps->right_mode;
            if (ps->right_mode) {
                refresh_res_packs_ui(ps, app);
                layout_pack_manager_right(ps);
                widget_pack_list_set_status(&ps->pack_list, NULL, 0);
            } else {
                widget_button_set_style(&ps->btn_res_packs, WIDGET_BTN_STYLE_NEUTRAL);
            }
            break;
        case ID_SET_CACHE_CLR: {
            char dir[DDZ_RES_PATH_MAX];
            sound_play(SND_CLICK);
            dir[0] = '\0';
            if (ddz_res_default_cache_dir(dir, (int)sizeof(dir)) > 0) {
                ddz_res_cache_clear(dir);
            } else {
                ddz_res_cache_clear(NULL);
            }
            refresh_res_cache_stats(ps);
            break;
        }
        case ID_SET_BACK_MENU:
            return leave_settings_action(ps, app, SETTINGS_ACT_BACK);
        case ID_SET_BACK_GAME:
            return leave_settings_action(ps, app, SETTINGS_ACT_BACK_GAME);
        default:
            break;
        }
    }

    if (msg->message == WM_LBUTTONUP) {
        if (ps->sfx_preview_dirty) {
            trigger_sfx_preview(ps, app, 1);
        }
        if (ps->settings_dirty && !ps->ui_scale_pending_apply) {
            settings_store_save(&app->settings);
            ps->settings_dirty = 0;
        }
    }

    if (ps->ui_scale_pending_apply && !ps->sld_ui_scale.dragging) {
        ps->ui_scale_pending_apply = 0;
        app->settings.ui_scale_pct = display_ui_scale_sanitize_pct(ps->sld_ui_scale.value);
        ui_apply_ui_scale(app->settings.ui_scale_pct);
        settings_store_save(&app->settings);
        ps->settings_dirty = 0;
        sound_play(SND_CLICK);
        return SETTINGS_ACT_RESIZED;
    }

    return SETTINGS_ACT_NONE;
}

void page_settings_draw(const PageSettings* ps, const AppState* app)
{
    SettingsRightCtx ctx;
    if (!ps || !app) return;
    ctx.app = (AppState*)app;
    ctx.ps = (PageSettings*)ps;
    ((PageSettings*)ps)->sc.right_draw = settings_right_draw;
    ((PageSettings*)ps)->sc.right_user = &ctx;
    menu_scaffold_draw(&ps->sc);
}
