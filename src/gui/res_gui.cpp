#include "res_gui.h"
#include "res_store.h"
#include "sound.h"
#include "scaffold_game.h"
#include "widgets/widget_card.h"

#include <shlobj.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* ----------------------------------------------------------- Key parsing */

static int parse_card_id_strict(const char* s, int* out_id)
{
    int val = 0;
    int i;
    if (!s || !s[0] || !out_id) return 0;
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        val = val * 10 + (s[i] - '0');
        if (val >= DDZ_NUM_CARDS) return 0;
    }
    if (val < 0 || val >= DDZ_NUM_CARDS) return 0;
    *out_id = val;
    return 1;
}

/* ------------------------------------------------- Session resource apply */

static void apply_single_visual_audio_key(const char* key, const char* path)
{
    wchar_t wpath[DDZ_RES_PATH_MAX];
    int card_id = -1;

    if (!key || key[0] == '\0' || !path || path[0] == '\0') return;
    wpath[0] = L'\0';
    ui_utf8_to_wide(path, wpath, DDZ_RES_PATH_MAX);
    if (wpath[0] == L'\0') return;

    if (strcmp(key, "audio.bgm") == 0) {
        sound_load_override_bgm_file(wpath);
    } else if (strncmp(key, "audio.sfx.", 10) == 0) {
        SoundId sid = SND_CLICK;
        if (sound_id_from_sfx_name(key + 10, &sid)) {
            sound_load_override_sfx_file(sid, wpath);
        }
    } else if (strcmp(key, "table.bg") == 0) {
        game_scaffold_set_bg_image(wpath);
    } else if (strcmp(key, "cards.back") == 0 ||
               strcmp(key, "card.back") == 0) {
        widget_card_set_back_image(wpath);
    } else if (strncmp(key, "cards.", 6) == 0 &&
               parse_card_id_strict(key + 6, &card_id)) {
        widget_card_set_face_image(card_id, wpath);
    } else if (strncmp(key, "card.face.", 10) == 0 &&
               parse_card_id_strict(key + 10, &card_id)) {
        widget_card_set_face_image(card_id, wpath);
    }
}

static void apply_local_packs_layer(const AppSettings* settings)
{
    const char* dirs[DDZ_SETTINGS_MAX_RES_PACKS];
    int dir_n = 0;
    int i;
    DdzResLocalItem* items;
    int item_count = 0;

    if (!settings || settings->res_pack_count <= 0) return;

    for (i = 0; i < settings->res_pack_count && i < DDZ_SETTINGS_MAX_RES_PACKS; ++i) {
        if (settings->res_packs[i][0] != '\0') {
            dirs[dir_n++] = settings->res_packs[i];
        }
    }
    if (dir_n <= 0) return;

    items = (DdzResLocalItem*)calloc(DDZ_RES_MAX_ITEMS, sizeof(DdzResLocalItem));
    if (!items) return;

    if (ddz_res_resolve_local_dirs(dirs, dir_n, items, DDZ_RES_MAX_ITEMS, &item_count) == 0) {
        for (i = 0; i < item_count; ++i) {
            apply_single_visual_audio_key(items[i].key, items[i].path);
        }
    }
    free(items);
}

void res_gui_reset_defaults(void)
{
    sound_clear_overrides();
    widget_card_clear_custom_images();
    game_scaffold_clear_bg_image();
}

void res_gui_apply_local_packs(const AppSettings* settings)
{
    res_gui_reset_defaults();
    apply_local_packs_layer(settings);
}

void res_gui_apply_session(DdzClient* cli,
                           const AppSettings* settings,
                           int allow_local_fallback)
{
    int n;
    int i;

    res_gui_reset_defaults();
    if (allow_local_fallback && settings) {
        apply_local_packs_layer(settings);
    }
    if (!cli) return;

    n = ddz_client_res_count(cli);
    for (i = 0; i < n; ++i) {
        char key[DDZ_RES_KEY_LEN];
        char path[DDZ_RES_PATH_MAX];

        key[0] = '\0';
        path[0] = '\0';
        if (!ddz_client_res_key_at(cli, i, key, (int)sizeof(key),
                                   path, (int)sizeof(path))) {
            continue;
        }
        apply_single_visual_audio_key(key, path);
    }
}

void res_gui_apply_from_client(DdzClient* cli)
{
    res_gui_apply_session(cli, NULL, 0);
}

/* ----------------------------------------------------- Win32 folder picker */

int res_gui_pick_dir_dialog(const wchar_t* title, wchar_t* out_path, int out_cap)
{
    BROWSEINFOW bi;
    wchar_t disp[MAX_PATH];
    wchar_t chosen[MAX_PATH];
    PIDLIST_ABSOLUTE pidl;
    HRESULT hr;
    int com_init = 0;
    int ok = 0;

    if (!out_path || out_cap <= 0) return 0;
    out_path[0] = L'\0';

    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        com_init = 1;
    }

    memset(&bi, 0, sizeof(bi));
    memset(disp, 0, sizeof(disp));
    memset(chosen, 0, sizeof(chosen));

    bi.hwndOwner = GetHWnd();
    bi.pszDisplayName = disp;
    bi.lpszTitle = (title && title[0]) ? title : L"选择资源目录";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;

    pidl = SHBrowseForFolderW(&bi);
    if (pidl != NULL) {
        if (SHGetPathFromIDListW(pidl, chosen) && chosen[0] != L'\0') {
            wcsncpy(out_path, chosen, (size_t)(out_cap - 1));
            out_path[out_cap - 1] = L'\0';
            ok = 1;
        }
        CoTaskMemFree(pidl);
    }

    if (com_init) {
        CoUninitialize();
    }

    flushmessage(EX_MOUSE | EX_KEY);
    return ok;
}

/* ---------------------------------------------------- Formatting utilities */

void res_gui_format_bytes(uint64_t bytes, wchar_t* out, int cap)
{
    if (!out || cap <= 0) return;
    if (bytes < 1024ULL) {
        swprintf(out, (size_t)cap, L"%llu B", (unsigned long long)bytes);
    } else if (bytes < 1024ULL * 1024ULL) {
        double kb = (double)bytes / 1024.0;
        swprintf(out, (size_t)cap, L"%.1f KB", kb);
    } else {
        double mb = (double)bytes / (1024.0 * 1024.0);
        swprintf(out, (size_t)cap, L"%.2f MB", mb);
    }
    out[cap - 1] = L'\0';
}

const wchar_t* res_gui_policy_label_zh(int policy)
{
    switch (policy) {
    case DDZ_RES_POLICY_REQUIRED: return L"强制下载";
    case DDZ_RES_POLICY_OPTIONAL: return L"可选下载";
    default:                      return L"无需下载";
    }
}

static const wchar_t* res_stage_label_zh(int stage)
{
    switch (stage) {
    case DDZ_RES_STAGE_CONNECTING:  return L"连接中";
    case DDZ_RES_STAGE_MANIFEST:    return L"获取清单";
    case DDZ_RES_STAGE_DOWNLOADING: return L"下载资源";
    case DDZ_RES_STAGE_VERIFYING:   return L"校验中";
    case DDZ_RES_STAGE_DONE:        return L"同步完成，正在入座";
    case DDZ_RES_STAGE_FAILED:      return L"同步失败";
    default:                        return L"连接中";
    }
}

static void format_speed_zh(uint64_t bps, wchar_t* out, int cap)
{
    if (!out || cap <= 0) return;
    if (bps == 0ULL) {
        wcsncpy(out, L"速度: --", (size_t)(cap - 1));
    } else if (bps < 1024ULL) {
        swprintf(out, (size_t)cap, L"速度: %llu B/s", (unsigned long long)bps);
    } else if (bps < 1024ULL * 1024ULL) {
        swprintf(out, (size_t)cap, L"速度: %.1f KB/s", (double)bps / 1024.0);
    } else {
        swprintf(out, (size_t)cap, L"速度: %.2f MB/s", (double)bps / (1024.0 * 1024.0));
    }
    out[cap - 1] = L'\0';
}

/* ------------------------------------------- Modal Download Progress Overlay */

void res_modal_layout(ResDownloadModal* m, int win_w, int win_h)
{
    int pw = ui_dp(540);
    int ph = ui_dp(334);
    int max_pw = win_w - ui_dp(32);
    int max_ph = win_h - ui_dp(32);
    int px, py;
    int btn_w = ui_dp(156);
    int btn_h = ui_dp(42);

    if (!m) return;
    if (pw > max_pw) pw = max_pw;
    if (ph > max_ph) ph = max_ph;
    if (pw < ui_dp(340)) pw = ui_dp(340);
    if (ph < ui_dp(260)) ph = ui_dp(260);

    px = (win_w - pw) / 2;
    py = (win_h - ph) / 2;
    m->panel_rect = ui_rect_make(px, py, pw, ph);
    m->btn_cancel.rect = ui_rect_make(px + (pw - btn_w) / 2,
                                      py + ph - btn_h - ui_dp(20),
                                      btn_w, btn_h);
}

void res_modal_init(ResDownloadModal* m, int win_w, int win_h)
{
    if (!m) return;
    memset(m, 0, sizeof(*m));
    widget_button_init(&m->btn_cancel, ui_rect_make(0, 0, 156, 42),
                       L"取消", WIDGET_BTN_STYLE_DANGER);
    res_modal_layout(m, win_w, win_h);
}

void res_modal_reset(ResDownloadModal* m, const char* host, int port)
{
    if (!m) return;
    memset(&m->progress, 0, sizeof(m->progress));
    m->progress.stage = DDZ_RES_STAGE_CONNECTING;
    m->progress.policy = DDZ_RES_POLICY_NONE;
    m->has_progress = 0;
    m->target_host[0] = L'\0';
    if (host && host[0]) {
        ui_utf8_to_wide(host, m->target_host, 96);
    }
    m->target_port = port;
    m->open_tick = GetTickCount();
    m->btn_cancel.pressed = 0;
    m->btn_cancel.enabled = 1;
    widget_hover_reset(&m->btn_cancel.hover);
}

void res_modal_update(ResDownloadModal* m, DdzClient* cli)
{
    DdzResProgress rp;
    if (!m || !cli) return;
    memset(&rp, 0, sizeof(rp));
    if (ddz_client_res_progress(cli, &rp) == 0) {
        m->progress = rp;
        m->has_progress = 1;
    }
}

int res_modal_handle(ResDownloadModal* m, const ExMessage* msg)
{
    if (!m || !msg) return 0;
    if (msg->message == WM_KEYDOWN && msg->vkcode == VK_ESCAPE) {
        return 1;
    }
    if (widget_button_handle(&m->btn_cancel, msg)) {
        return 1;
    }
    return 0;
}

static void draw_progress_bar(const UiRect* r, double ratio, int indeterminate,
                              DWORD elapsed_ms, COLORREF fill_col)
{
    int pad = ui_dp_min1(2);
    int inner_w = r->w - pad * 2;
    int inner_h = r->h - pad * 2;

    ui_draw_panel_box(r, RGB(20, 27, 40), UI_COL_BORDER, 6);
    if (inner_w <= 2 || inner_h <= 2) return;

    if (indeterminate) {
        int seg_w = inner_w / 3;
        int travel = inner_w + seg_w;
        int pos = (int)((elapsed_ms / 14U) % (DWORD)(travel > 0 ? travel : 1)) - seg_w;
        int x0 = pos;
        int x1 = pos + seg_w;
        if (x0 < 0) x0 = 0;
        if (x1 > inner_w) x1 = inner_w;
        if (x1 > x0 + 2) {
            UiRect fill_r = ui_rect_make(r->x + pad + x0, r->y + pad, x1 - x0, inner_h);
            ui_draw_panel_box(&fill_r, fill_col, fill_col, 4);
        }
    } else {
        int fw;
        if (ratio < 0.0) ratio = 0.0;
        if (ratio > 1.0) ratio = 1.0;
        fw = (int)((double)inner_w * ratio + 0.5);
        if (fw > inner_w) fw = inner_w;
        if (fw > 2) {
            UiRect fill_r = ui_rect_make(r->x + pad, r->y + pad, fw, inner_h);
            ui_draw_panel_box(&fill_r, fill_col, fill_col, 4);
        }
    }
}

void res_modal_draw(const ResDownloadModal* m)
{
    const DdzResProgress* p;
    UiRect pr;
    int pad = ui_dp(26);
    int inner_w;
    int y;
    DWORD elapsed;
    const wchar_t* policy_txt;
    COLORREF policy_bg, policy_bdr, policy_fg;
    wchar_t buf[160];
    wchar_t b1[48], b2[48];
    double overall_ratio = 0.0;
    double cur_ratio = 0.0;
    int overall_indet = 0;
    int cur_indet = 0;

    if (!m) return;
    p = &m->progress;
    pr = m->panel_rect;
    inner_w = pr.w - pad * 2;
    elapsed = GetTickCount() - m->open_tick;

    ui_draw_dim_overlay(170);
    ui_draw_panel_box(&pr, UI_COL_PANEL, UI_COL_ACCENT, 14);

    /* Title + Policy badge */
    y = pr.y + ui_dp(20);
    {
        int badge_w = ui_dp(98);
        int badge_h = ui_dp(28);
        UiRect title_r = ui_rect_make(pr.x + pad, y, inner_w - badge_w - ui_dp(12), ui_dp(30));
        UiRect badge_r = ui_rect_make(pr.x + pr.w - pad - badge_w, y + ui_dp(1), badge_w, badge_h);

        ui_draw_text_rect(&title_r, L"正在同步服务器资源", UI_COL_ACCENT_HOVER, 22, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (p->policy == DDZ_RES_POLICY_REQUIRED) {
            policy_txt = L"强制下载";
            policy_bg = RGB(74, 48, 22);
            policy_bdr = UI_COL_WARN;
            policy_fg = UI_COL_ACCENT_HOVER;
        } else if (p->policy == DDZ_RES_POLICY_OPTIONAL) {
            policy_txt = L"可选下载";
            policy_bg = RGB(24, 52, 82);
            policy_bdr = RGB(84, 158, 232);
            policy_fg = RGB(166, 214, 255);
        } else {
            policy_txt = L"标准房间";
            policy_bg = RGB(34, 48, 66);
            policy_bdr = UI_COL_BORDER;
            policy_fg = UI_COL_TEXT_MUTED;
        }
        ui_draw_panel_box(&badge_r, policy_bg, policy_bdr, 8);
        ui_draw_text_rect(&badge_r, policy_txt, policy_fg, 13, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Target & Stage line */
    y += ui_dp(38);
    {
        UiRect stage_r = ui_rect_make(pr.x + pad, y, inner_w, ui_dp(24));
        swprintf(buf, 160, L"目标: %ls:%d   ·   阶段: %ls",
                 m->target_host[0] ? m->target_host : L"127.0.0.1",
                 m->target_port,
                 res_stage_label_zh(p->stage));
        ui_draw_text_rect(&stage_r, buf, UI_COL_TEXT, 14, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    /* Separator */
    y += ui_dp(30);
    setlinecolor(UI_COL_BORDER);
    setlinestyle(PS_SOLID, ui_dp_min1(1));
    line(pr.x + pad, y, pr.x + pr.w - pad, y);

    /* Overall progress */
    y += ui_dp(12);
    {
        UiRect lbl_l = ui_rect_make(pr.x + pad, y, inner_w / 2, ui_dp(22));
        UiRect lbl_r = ui_rect_make(pr.x + pad + inner_w / 2, y, inner_w - inner_w / 2, ui_dp(22));
        UiRect bar_r = ui_rect_make(pr.x + pad, y + ui_dp(26), inner_w, ui_dp(18));

        if (p->total_items > 0) {
            swprintf(buf, 160, L"已完成 %d / %d 项", p->done_items, p->total_items);
            ui_draw_text_rect(&lbl_l, buf, UI_COL_TEXT, 14, 1,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            res_gui_format_bytes(p->done_bytes, b1, 48);
            res_gui_format_bytes(p->total_bytes, b2, 48);
            swprintf(buf, 160, L"已下载 %ls / %ls", b1, b2);
            ui_draw_text_rect(&lbl_r, buf, UI_COL_TEXT_MUTED, 13, 0,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            if (p->total_bytes > 0ULL) {
                overall_ratio = (double)p->done_bytes / (double)p->total_bytes;
            } else {
                overall_ratio = (double)p->done_items / (double)p->total_items;
            }
        } else {
            const wchar_t* wait_txt = (p->stage == DDZ_RES_STAGE_DONE)
                                    ? L"无需下载主题资源"
                                    : L"正在连接并获取资源清单...";
            ui_draw_text_rect(&lbl_l, wait_txt, UI_COL_TEXT, 14, 0,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ui_draw_text_rect(&lbl_r, L"已下载 0 B / 0 B", UI_COL_TEXT_MUTED, 13, 0,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            overall_indet = (p->stage != DDZ_RES_STAGE_DONE &&
                             p->stage != DDZ_RES_STAGE_FAILED) ? 1 : 0;
            overall_ratio = (p->stage == DDZ_RES_STAGE_DONE) ? 1.0 : 0.0;
        }
        draw_progress_bar(&bar_r, overall_ratio, overall_indet, elapsed, UI_COL_PRIMARY_BTN);
    }

    /* Current file progress */
    y += ui_dp(56);
    {
        UiRect lbl_l = ui_rect_make(pr.x + pad, y, inner_w * 62 / 100, ui_dp(22));
        UiRect lbl_r = ui_rect_make(pr.x + pad + inner_w * 62 / 100, y,
                                    inner_w - inner_w * 62 / 100, ui_dp(22));
        UiRect bar_r = ui_rect_make(pr.x + pad, y + ui_dp(26), inner_w, ui_dp(14));
        wchar_t wkey[DDZ_RES_KEY_LEN];

        wkey[0] = L'\0';
        if (p->cur_key[0] != '\0') {
            ui_utf8_to_wide(p->cur_key, wkey, DDZ_RES_KEY_LEN);
        }

        if (wkey[0] != L'\0') {
            swprintf(buf, 160, L"当前资源: %ls", wkey);
        } else {
            wcscpy(buf, L"当前资源: 等待中");
        }
        ui_draw_text_rect(&lbl_l, buf, UI_COL_TEXT, 13, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        if (p->cur_item_bytes > 0ULL) {
            res_gui_format_bytes(p->cur_item_done, b1, 48);
            res_gui_format_bytes(p->cur_item_bytes, b2, 48);
            swprintf(buf, 160, L"%ls / %ls", b1, b2);
            cur_ratio = (double)p->cur_item_done / (double)p->cur_item_bytes;
        } else {
            wcscpy(buf, L"--");
            cur_indet = (p->stage == DDZ_RES_STAGE_VERIFYING) ? 1 : 0;
            cur_ratio = 0.0;
        }
        ui_draw_text_rect(&lbl_r, buf, UI_COL_TEXT_MUTED, 13, 0,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        draw_progress_bar(&bar_r, cur_ratio, cur_indet, elapsed + 300U, UI_COL_ACCENT);
    }

    /* Speed + Retry / Failure status row */
    y += ui_dp(52);
    {
        UiRect spd_r = ui_rect_make(pr.x + pad, y, inner_w / 2, ui_dp(24));
        UiRect rty_r = ui_rect_make(pr.x + pad + inner_w / 2, y,
                                    inner_w - inner_w / 2, ui_dp(24));
        format_speed_zh(p->speed_bps, buf, 160);
        ui_draw_text_rect(&spd_r, buf, UI_COL_TEXT_MUTED, 13, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (p->retry_count > 0) {
            swprintf(buf, 160, L"校验重试第 %d/%d 次", p->retry_count, DDZ_RES_MAX_RETRIES);
            ui_draw_text_rect(&rty_r, buf, UI_COL_WARN, 13, 1,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else if (p->failed_items > 0) {
            swprintf(buf, 160, L"已跳过失败项: %d", p->failed_items);
            ui_draw_text_rect(&rty_r, buf, UI_COL_WARN, 13, 1,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else {
            ui_draw_text_rect(&rty_r, L"按 ESC 或点击取消可中止", UI_COL_TEXT_MUTED, 12, 0,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    /* Cancel button */
    widget_button_draw(&m->btn_cancel);
}
