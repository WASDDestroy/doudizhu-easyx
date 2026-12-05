#include "page_menu.h"
#include "widgets/widget_card.h"
#include "avatar_gui.h"
#include "res_gui.h"
#include "res_store.h"
#include "settings_store.h"
#include "sound.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum {
    ID_MENU_SINGLE   = 101,
    ID_MENU_LAN      = 102,
    ID_MENU_SETTINGS = 103,
    ID_MENU_CREDITS  = 104,
    ID_MENU_EXIT     = 105,
    ID_MENU_TV_NICK  = 106,
    ID_MENU_TV_HINT  = 107
};

typedef struct {
    PageMenu* pm;
    AppState* app;
} MenuRightCtx;

static IMAGE g_hero_img;

static void refresh_nick_label(PageMenu* pm, const AppState* app)
{
    wchar_t wnick[DDZ_NICK_LEN];
    wchar_t wuid[DDZ_SETTINGS_USER_ID_CAP];
    wchar_t line[128];
    ui_utf8_to_wide(app->lan.nick, wnick, DDZ_NICK_LEN);
    ui_utf8_to_wide(app->settings.user_id, wuid, DDZ_SETTINGS_USER_ID_CAP);
    if (wuid[0] != L'\0') {
        swprintf(line, 128, L"玩家: %ls (%ls)", wnick[0] ? wnick : L"玩家", wuid);
    } else {
        swprintf(line, 128, L"当前玩家昵称: %ls", wnick[0] ? wnick : L"玩家");
    }
    widget_textview_set_text(&pm->tv_nick, line);
}

static void refresh_lan_labels(PageMenu* pm, const AppState* app)
{
    wchar_t wbuf[64];
    swprintf(wbuf, 64, L"补位机器人: %d 个", app->lan.host_bot_count);
    widget_button_set_label(&pm->btn_bot_cycle, wbuf);
    swprintf(wbuf, 64, L"资源策略: %ls", res_gui_policy_label_zh(app->settings.res_policy));
    widget_button_set_label(&pm->btn_res_policy, wbuf);
    pm->has_res_dir = (app->settings.res_dir[0] != '\0') ? 1 : 0;
}

static void sync_join_controls(PageMenu* pm)
{
    int lock;
    if (!pm) return;
    lock = pm->join_pending ? 1 : 0;

    pm->btn_edit_nick.enabled = !lock;
    pm->btn_edit_uid.enabled = !lock;
    pm->btn_pick_avatar.enabled = !lock;
    pm->btn_clear_avatar.enabled = (!lock && avatar_gui_has_local_custom()) ? 1 : 0;
    pm->btn_bot_cycle.enabled = !lock;
    pm->btn_host_port.enabled = !lock;
    pm->btn_res_policy.enabled = !lock;
    pm->btn_res_dir_pick.enabled = !lock;
    pm->btn_res_dir_clear.enabled = (!lock && pm->has_res_dir) ? 1 : 0;
    pm->btn_host_start.enabled = !lock;
    pm->btn_join_ip.enabled = !lock;
    pm->btn_join_port.enabled = !lock;
    pm->btn_lan_scan.enabled = !lock;
    pm->btn_lan_close.enabled = 1;
    pm->btn_join_start.enabled = 1;

    if (lock) {
        wchar_t wbuf[64];
        int elapsed = (int)(GetTickCount() - pm->join_start_tick);
        int rem_s = (pm->join_timeout_ms - elapsed + 999) / 1000;
        if (rem_s < 0) rem_s = 0;
        pm->btn_join_start.primary = 0;
        if (rem_s > 0) {
            swprintf(wbuf, 64, L"取消连接 (%ds)", rem_s);
        } else {
            wcscpy(wbuf, L"取消连接");
        }
        widget_button_set_label(&pm->btn_join_start, wbuf);
    } else {
        pm->btn_join_start.primary = 1;
        widget_button_set_label(&pm->btn_join_start, L"连接并加入房间");
    }
}

static void layout_lan_right_panel(PageMenu* pm, const UiRect* r)
{
    int compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    int pad = ui_dp(28);
    int col_w = (r->w - pad * 3) / 2;
    int card_top = r->y + ui_dp(compact ? 106 : 132);
    int card_h = r->h - ui_dp(compact ? 156 : 196);
    int min_ch = ui_dp(210);
    int pad18 = ui_dp(18);
    int start_h = ui_dp(compact ? 40 : 46);
    int start_off = ui_dp(compact ? 48 : 60);

    if (card_h < min_ch) card_h = min_ch;

    widget_button_init(&pm->btn_lan_close,
                       ui_rect_make(r->x + r->w - ui_dp(134), r->y + ui_dp(compact ? 16 : 22),
                                    ui_dp(108), ui_dp(36)),
                       L"返回主视觉", 0);
    {
        int row_y = r->y + ui_dp(compact ? 58 : 72);
        int av_sz = ui_dp(compact ? 36 : 40);
        int nick_w = ui_dp(88);
        int uid_w = ui_dp(76);
        int clr_w = ui_dp(84);
        int pick_w = ui_dp(88);
        int gap6 = ui_dp(6);
        pm->avatar_preview_rect = ui_rect_make(r->x + pad, row_y, av_sz, av_sz);
        widget_button_init(&pm->btn_edit_nick,
                           ui_rect_make(r->x + pad + av_sz + gap6, row_y,
                                        nick_w, av_sz),
                           L"修改昵称", 0);
        widget_button_init(&pm->btn_edit_uid,
                           ui_rect_make(pm->btn_edit_nick.rect.x + nick_w + gap6, row_y,
                                        uid_w, av_sz),
                           L"修改 ID", 0);
        widget_button_init(&pm->btn_clear_avatar,
                           ui_rect_make(r->x + r->w - pad - clr_w, row_y,
                                        clr_w, av_sz),
                           L"清除头像", 0);
        widget_button_init(&pm->btn_pick_avatar,
                           ui_rect_make(pm->btn_clear_avatar.rect.x - gap6 - pick_w, row_y,
                                        pick_w, av_sz),
                           L"选择头像", 0);
    }

    /* Left card: Host room */
    {
        int lx = r->x + pad;
        int inner_w = col_w - pad18 * 2;
        int gap8 = ui_dp(8);
        int half_w = (inner_w - gap8) / 2;
        int hbtn_h = ui_dp(compact ? 34 : 36);
        int y_row1 = card_top + ui_dp(compact ? 78 : 96);
        int y_row2 = y_row1 + hbtn_h + gap8;
        int y_row3 = y_row2 + hbtn_h + gap8;
        int y_dir  = y_row3 + hbtn_h + gap8;
        int dir_h  = (card_top + card_h - start_off - ui_dp(8)) - y_dir;
        int pick_w = (inner_w - gap8) * 66 / 100;
        wchar_t bot_lbl[64];
        wchar_t pol_lbl[64];

        if (dir_h < ui_dp(28)) dir_h = ui_dp(28);
        wcsncpy(bot_lbl, pm->btn_bot_cycle.label, 63);
        bot_lbl[63] = L'\0';
        wcsncpy(pol_lbl, pm->btn_res_policy.label, 63);
        pol_lbl[63] = L'\0';

        widget_button_init(&pm->btn_bot_cycle,
                           ui_rect_make(lx + pad18, y_row1, half_w, hbtn_h),
                           bot_lbl[0] ? bot_lbl : L"补位机器人: 0 个", 0);
        widget_button_init(&pm->btn_host_port,
                           ui_rect_make(lx + pad18 + half_w + gap8, y_row1,
                                        inner_w - half_w - gap8, hbtn_h),
                           L"修改监听端口", 0);
        widget_button_init(&pm->btn_res_policy,
                           ui_rect_make(lx + pad18, y_row2, inner_w, hbtn_h),
                           pol_lbl[0] ? pol_lbl : L"资源策略: 无需下载", 0);
        widget_button_init(&pm->btn_res_dir_pick,
                           ui_rect_make(lx + pad18, y_row3, pick_w, hbtn_h),
                           L"选择资源目录", 0);
        widget_button_init(&pm->btn_res_dir_clear,
                           ui_rect_make(lx + pad18 + pick_w + gap8, y_row3,
                                        inner_w - pick_w - gap8, hbtn_h),
                           L"清除目录", 0);
        pm->host_res_dir_rect = ui_rect_make(lx + pad18, y_dir, inner_w, dir_h);
        widget_button_init(&pm->btn_host_start,
                           ui_rect_make(lx + pad18, card_top + card_h - start_off,
                                        inner_w, start_h),
                           L"创建并进入房间", 1);
    }

    /* Right card: Join room + LAN scanner */
    {
        int rx = r->x + pad * 2 + col_w;
        int inner_w = col_w - pad18 * 2;
        int gap10 = ui_dp(10);
        int half_w = (inner_w - gap10) / 2;
        int y_ip = card_top + ui_dp(compact ? 78 : 96);
        int jbtn_h = ui_dp(compact ? 34 : 36);
        int y_scan = card_top + ui_dp(compact ? 118 : 140);
        int y_list = card_top + ui_dp(compact ? 158 : 184);
        int list_h = (card_top + card_h - start_off - ui_dp(8)) - y_list;
        int min_lh = ui_dp(60);
        wchar_t scan_lbl[64];

        if (list_h < min_lh) list_h = min_lh;
        wcsncpy(scan_lbl, pm->btn_lan_scan.label, 63);
        scan_lbl[63] = L'\0';

        widget_button_init(&pm->btn_join_ip,
                           ui_rect_make(rx + pad18, y_ip, half_w, jbtn_h),
                           L"输入主机 IP", 0);
        widget_button_init(&pm->btn_join_port,
                           ui_rect_make(rx + pad18 + half_w + gap10, y_ip,
                                        inner_w - half_w - gap10, jbtn_h),
                           L"修改端口", 0);
        widget_button_init(&pm->btn_lan_scan,
                           ui_rect_make(rx + pad18, y_scan, inner_w, jbtn_h),
                           scan_lbl[0] ? scan_lbl : L"扫描局域网游戏 (9527)", 0);
        pm->scan_list_rect = ui_rect_make(rx + pad18, y_list, inner_w, list_h);
        widget_button_init(&pm->btn_join_start,
                           ui_rect_make(rx + pad18, card_top + card_h - start_off,
                                        inner_w, start_h),
                           L"连接并加入房间", 1);
    }
    sync_join_controls(pm);
}

static void draw_hero_artwork(const UiRect* r, const PageMenu* pm)
{
    int cx = r->x + r->w / 2;
    int cy = r->y + r->h / 2;
    int pad22 = ui_dp(22);
    UiRect inner = ui_rect_make(r->x + pad22, r->y + pad22,
                                r->w - pad22 * 2, r->h - pad22 * 2);
    int compact = (ui_px_to_dp(inner.h) < 460) ? 1 : 0;
    UiRect title_r, sub_r;

    if (pm->has_hero_img) {
        HDC dst_dc = GetImageHDC(GetWorkingImage());
        HDC src_dc = GetImageHDC((IMAGE*)&g_hero_img);
        int sw = ((IMAGE*)&g_hero_img)->getwidth();
        int sh = ((IMAGE*)&g_hero_img)->getheight();
        if (dst_dc && src_dc && sw > 0 && sh > 0) {
            SetStretchBltMode(dst_dc, HALFTONE);
            SetBrushOrgEx(dst_dc, 0, 0, NULL);
            StretchBlt(dst_dc, inner.x, inner.y, inner.w, inner.h,
                       src_dc, 0, 0, sw, sh, SRCCOPY);
        } else {
            putimage(inner.x, inner.y, &g_hero_img);
        }
        return;
    }

    /* Rich procedural hero illustration */
    ui_draw_panel_box(&inner, RGB(20, 48, 36), RGB(62, 118, 86), 14);

    /* Decorative radial frame */
    {
        int p14 = ui_dp(14);
        int r12 = ui_dp(12);
        setlinecolor(RGB(44, 102, 72));
        setlinestyle(PS_SOLID, ui_dp_min1(2));
        roundrect(inner.x + p14, inner.y + p14,
                  inner.x + inner.w - p14, inner.y + inner.h - p14, r12, r12);
    }

    /* Gold crown emblem */
    {
        POINT crown[7];
        int ex = cx;
        int ey = inner.y + ui_dp(compact ? 56 : 82);
        crown[0].x = ex - ui_dp(38); crown[0].y = ey + ui_dp(24);
        crown[1].x = ex - ui_dp(44); crown[1].y = ey - ui_dp(10);
        crown[2].x = ex - ui_dp(20); crown[2].y = ey + ui_dp(8);
        crown[3].x = ex;             crown[3].y = ey - ui_dp(22);
        crown[4].x = ex + ui_dp(20); crown[4].y = ey + ui_dp(8);
        crown[5].x = ex + ui_dp(44); crown[5].y = ey - ui_dp(10);
        crown[6].x = ex + ui_dp(38); crown[6].y = ey + ui_dp(24);
        setfillcolor(UI_COL_ACCENT);
        setlinecolor(RGB(255, 232, 150));
        setlinestyle(PS_SOLID, ui_dp_min1(2));
        fillpolygon(crown, 7);
    }

    {
        int pad20 = ui_dp(20);
        title_r = ui_rect_make(inner.x + pad20, inner.y + ui_dp(compact ? 92 : 122),
                               inner.w - pad20 * 2, ui_dp(52));
        sub_r = ui_rect_make(inner.x + pad20, inner.y + ui_dp(compact ? 146 : 180),
                             inner.w - pad20 * 2, ui_dp(32));
        ui_draw_text_rect(&title_r, L"欢乐三人斗地主", UI_COL_ACCENT_HOVER,
                          compact ? 40 : 46, 1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&sub_r, L"本地双机器人对战 · 局域网联机（支持补位）",
                          UI_COL_TEXT, compact ? 18 : 20, 0,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Fanned showcase cards (using widget_card_draw) */
    {
        int showcase[5] = { 10, 24, 51, 52, 53 }; /* K♣, A♦, 2♠, 小王, 大王 */
        int cw = ui_dp(86);
        int ch = ui_dp(122);
        int gap = ui_dp(58);
        int sx = cx - (cw + gap * 4) / 2;
        int sy = cy - ui_dp(compact ? -14 : 10);
        int i;
        if (sy + ch + ui_dp(24) > inner.y + inner.h) {
            sy = inner.y + inner.h - ch - ui_dp(24);
        }
        for (i = 0; i < 5; ++i) {
            int offset_y = (i == 2) ? -ui_dp(14) : ((i == 1 || i == 3) ? -ui_dp(6) : ui_dp(6));
            int vis = (i >= 3) ? CARD_VIS_BOMB_HIGHLIGHT : CARD_VIS_NORMAL;
            widget_card_draw(showcase[i], sx + i * gap, sy + offset_y, cw, ch, vis);
        }
    }
}

static int scan_visible_rows(const UiRect* list_r)
{
    int avail = list_r->h - ui_dp(32);
    int step = ui_dp_min1(44);
    int vis = (avail > 0) ? (avail / step) : 1;
    return (vis >= 1) ? vis : 1;
}

static int scan_row_at(const PageMenu* pm, int px, int py)
{
    int row_y = pm->scan_list_rect.y + ui_dp(30);
    int row_h = ui_dp(40);
    int step = ui_dp(44);
    int pad8 = ui_dp(8);
    int pad4 = ui_dp(4);
    int vis = scan_visible_rows(&pm->scan_list_rect);
    int i;

    if (!ui_rect_contains(&pm->scan_list_rect, px, py)) return -1;
    if (px < pm->scan_list_rect.x + pad8 || px > pm->scan_list_rect.x + pm->scan_list_rect.w - pad8) {
        return -1;
    }

    for (i = 0; i < vis; ++i) {
        int idx = pm->scan_scroll + i;
        int y = row_y + i * step;
        if (idx >= pm->scan_room_count) break;
        if (y + row_h > pm->scan_list_rect.y + pm->scan_list_rect.h - pad4) break;
        if (py >= y && py < y + row_h) return idx;
    }
    return -1;
}

static void draw_scan_list(const PageMenu* pm)
{
    const UiRect* lr = &pm->scan_list_rect;
    int pad10 = ui_dp(10);
    int pad8 = ui_dp(8);
    int pad4 = ui_dp(4);
    int row_h = ui_dp(40);
    int step = ui_dp(44);
    UiRect hdr_r = ui_rect_make(lr->x + pad10, lr->y + pad4, lr->w - pad10 * 2, ui_dp(22));
    wchar_t hdr_buf[96];
    COLORREF hdr_col = UI_COL_TEXT_MUTED;
    int vis = scan_visible_rows(lr);
    int i;

    ui_draw_panel_box(lr, RGB(22, 30, 44), UI_COL_BORDER, 8);

    if (pm->scan_running) {
        int rem_s = (DDZ_LAN_SCAN_TIMEOUT_MS - pm->scan_elapsed_ms + 999) / 1000;
        if (rem_s < 0) rem_s = 0;
        if (rem_s > 10) rem_s = 10;
        swprintf(hdr_buf, 96, L"正在扫描 9527 端口... 剩余 %ds (发现 %d)",
                 rem_s, pm->scan_room_count);
        hdr_col = UI_COL_ACCENT;
    } else if (pm->scan_done && pm->scan_room_count == 0) {
        swprintf(hdr_buf, 96, L"扫描完成 (%.1fs)，未发现 9527 端口房间",
                 pm->scan_elapsed_ms / 1000.0);
    } else if (pm->scan_room_count > 0) {
        if (pm->scan_room_count > vis) {
            int end_i = pm->scan_scroll + vis;
            if (end_i > pm->scan_room_count) end_i = pm->scan_room_count;
            swprintf(hdr_buf, 96, L"发现 %d 个房间 (%d-%d, 滚轮翻页/双击加入)",
                     pm->scan_room_count, pm->scan_scroll + 1, end_i);
        } else {
            swprintf(hdr_buf, 96, L"已发现 %d 个房间 (单击选中，双击加入)",
                     pm->scan_room_count);
        }
        hdr_col = UI_COL_SUCCESS;
    } else {
        wcscpy(hdr_buf, L"点击上方按钮扫描局域网 9527 端口游戏");
    }
    ui_draw_text_rect(&hdr_r, hdr_buf, hdr_col, 13, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    for (i = 0; i < vis; ++i) {
        int idx = pm->scan_scroll + i;
        int y = lr->y + ui_dp(30) + i * step;
        UiRect row_r, name_r, ip_r, badge_r, pol_r;
        const DdzLanRoom* rm;
        COLORREF fill, border, badge_col, pol_col;
        wchar_t wnick[DDZ_NICK_LEN];
        wchar_t wip[64];
        wchar_t line1[96];
        wchar_t line2[80];
        wchar_t badge[48];
        const wchar_t* pol_txt;

        if (idx >= pm->scan_room_count) break;
        if (y + row_h > lr->y + lr->h - pad4) break;

        rm = &pm->scan_rooms[idx];
        row_r = ui_rect_make(lr->x + pad8, y, lr->w - pad8 * 2, row_h);

        if (idx == pm->scan_selected) {
            fill = RGB(44, 72, 62);
            border = UI_COL_ACCENT;
        } else if (idx == pm->scan_hovered) {
            fill = RGB(42, 54, 76);
            border = RGB(96, 122, 160);
        } else {
            fill = RGB(30, 40, 56);
            border = RGB(52, 68, 92);
        }
        ui_draw_panel_box(&row_r, fill, border, 6);

        ui_utf8_to_wide(rm->host_nick, wnick, DDZ_NICK_LEN);
        ui_utf8_to_wide(rm->ip, wip, 64);

        swprintf(line1, 96, L"%ls%ls",
                 wnick[0] ? wnick : L"局域网房间",
                 rm->is_local ? L" (本机)" : L"");
        swprintf(line2, 80, L"%ls:%d", wip, rm->port);

        if (rm->phase != DDZ_PHASE_WAITING) {
            swprintf(badge, 48, L"游戏中 %d/%d", rm->occupied, rm->max_seats);
            badge_col = UI_COL_WARN;
        } else if (rm->occupied >= rm->max_seats) {
            swprintf(badge, 48, L"已满 %d/%d", rm->occupied, rm->max_seats);
            badge_col = UI_COL_DANGER;
        } else if (rm->bots > 0) {
            swprintf(badge, 48, L"等待 %d/%d (%dAI)", rm->occupied, rm->max_seats, rm->bots);
            badge_col = UI_COL_SUCCESS;
        } else {
            swprintf(badge, 48, L"等待 %d/%d", rm->occupied, rm->max_seats);
            badge_col = UI_COL_SUCCESS;
        }

        if (rm->res_policy == DDZ_RES_POLICY_REQUIRED) {
            pol_txt = L"[强制资源]";
            pol_col = UI_COL_WARN;
        } else if (rm->res_policy == DDZ_RES_POLICY_OPTIONAL) {
            pol_txt = L"[可选资源]";
            pol_col = RGB(110, 186, 248);
        } else {
            pol_txt = L"[标准]";
            pol_col = UI_COL_TEXT_MUTED;
        }

        {
            int badge_w = ui_dp(110);
            int right_res = ui_dp(128);
            name_r = ui_rect_make(row_r.x + pad10, row_r.y + ui_dp(3),
                                  row_r.w - right_res, ui_dp(18));
            ip_r = ui_rect_make(row_r.x + pad10, row_r.y + ui_dp(21),
                                row_r.w - right_res, ui_dp(16));
            badge_r = ui_rect_make(row_r.x + row_r.w - badge_w - pad10, row_r.y + ui_dp(3),
                                   badge_w, ui_dp(18));
            pol_r = ui_rect_make(row_r.x + row_r.w - badge_w - pad10, row_r.y + ui_dp(21),
                                 badge_w, ui_dp(16));
        }

        ui_draw_text_rect(&name_r, line1, UI_COL_TEXT, 14, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        ui_draw_text_rect(&ip_r, line2, UI_COL_TEXT_MUTED, 12, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        ui_draw_text_rect(&badge_r, badge, badge_col, 13, 1,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&pol_r, pol_txt, pol_col, 11,
                          (rm->res_policy != DDZ_RES_POLICY_NONE) ? 1 : 0,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

static void draw_lan_right_panel(const UiRect* r, PageMenu* pm, const AppState* app)
{
    int compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    int pad = ui_dp(28);
    int pad18 = ui_dp(18);
    int col_w = (r->w - pad * 3) / 2;
    int card_top = r->y + ui_dp(compact ? 106 : 132);
    int card_h = r->h - ui_dp(compact ? 156 : 196);
    int min_ch = ui_dp(210);
    UiRect hdr_r = ui_rect_make(r->x + pad, r->y + ui_dp(compact ? 14 : 20),
                                r->w - ui_dp(180), ui_dp(38));
    UiRect nick_r, uid_r;
    UiRect host_card, join_card, err_r;
    wchar_t wbuf[128];
    wchar_t wip[64];
    wchar_t wnick[DDZ_NICK_LEN];
    wchar_t wuid[DDZ_SETTINGS_USER_ID_CAP];

    if (card_h < min_ch) card_h = min_ch;

    {
        int nx = pm->btn_edit_uid.rect.x + pm->btn_edit_uid.rect.w + ui_dp(10);
        int nw = pm->btn_pick_avatar.rect.x - ui_dp(8) - nx;
        int half_h = pm->btn_edit_nick.rect.h / 2;
        if (nw < ui_dp(60)) nw = ui_dp(60);
        nick_r = ui_rect_make(nx, pm->btn_edit_nick.rect.y, nw, half_h);
        uid_r  = ui_rect_make(nx, pm->btn_edit_nick.rect.y + half_h, nw,
                              pm->btn_edit_nick.rect.h - half_h);
    }

    ui_draw_text_rect(&hdr_r, L"局域网联机大厅", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ui_utf8_to_wide(app->lan.nick, wnick, DDZ_NICK_LEN);
    ui_utf8_to_wide(app->settings.user_id, wuid, DDZ_SETTINGS_USER_ID_CAP);
    avatar_gui_draw_preview_box(AVATAR_SLOT_LOCAL, &pm->avatar_preview_rect,
                                wnick[0] ? wnick : L"玩家", 1, UI_COL_ACCENT, 8);
    swprintf(wbuf, 128, L"昵称: %ls", wnick[0] ? wnick : L"玩家");
    ui_draw_text_rect(&nick_r, wbuf, UI_COL_TEXT, 14, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    swprintf(wbuf, 128, L"ID: %ls", wuid[0] ? wuid : L"-");
    ui_draw_text_rect(&uid_r, wbuf, UI_COL_TEXT_MUTED, 12, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    host_card = ui_rect_make(r->x + pad, card_top, col_w, card_h);
    join_card = ui_rect_make(r->x + pad * 2 + col_w, card_top, col_w, card_h);
    ui_draw_panel_box(&host_card, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    ui_draw_panel_box(&join_card, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);

    /* Host Card text & resource directory info box */
    {
        UiRect ht = ui_rect_make(host_card.x + pad18, host_card.y + ui_dp(compact ? 10 : 14),
                                 host_card.w - pad18 * 2, ui_dp(28));
        UiRect hi = ui_rect_make(host_card.x + pad18, host_card.y + ui_dp(compact ? 38 : 46),
                                 host_card.w - pad18 * 2, ui_dp(44));
        ui_draw_text_rect(&ht, L"创建局域网房间 (本机开服)", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_utf8_to_wide(pm->local_ip, wip, 64);
        swprintf(wbuf, 128, L"本机 IP: %ls  ·  监听端口: %d\n房间内仍可随时一键机器人补位",
                 wip[0] ? wip : L"127.0.0.1", app->lan.port);
        ui_draw_text_rect(&hi, wbuf, UI_COL_TEXT_MUTED, 14, 0, DT_LEFT | DT_TOP);

        {
            int res_dir_inactive = (app->settings.res_dir[0] != '\0' &&
                                    app->settings.res_policy == DDZ_RES_POLICY_NONE) ? 1 : 0;
            int pad8 = ui_dp(8);
            int tall_box = (pm->host_res_dir_rect.h >= ui_dp(64)) ? 1 : 0;
            UiRect dr_lbl = ui_rect_make(pm->host_res_dir_rect.x + pad8,
                                         pm->host_res_dir_rect.y + ui_dp(4),
                                         pm->host_res_dir_rect.w - pad8 * 2,
                                         ui_dp(18));
            int val_h = (res_dir_inactive && tall_box)
                      ? ui_dp(18)
                      : (pm->host_res_dir_rect.h - ui_dp(26));
            UiRect dr_val = ui_rect_make(pm->host_res_dir_rect.x + pad8,
                                         pm->host_res_dir_rect.y + ui_dp(22),
                                         pm->host_res_dir_rect.w - pad8 * 2,
                                         val_h);
            wchar_t wdir[DDZ_SETTINGS_RES_DIR_CAP];
            const wchar_t* disp = L"未选择 (使用内置默认资源)";
            COLORREF val_col = UI_COL_TEXT_MUTED;

            ui_draw_panel_box(&pm->host_res_dir_rect, RGB(22, 30, 44),
                              res_dir_inactive ? UI_COL_WARN : UI_COL_BORDER, 8);
            wdir[0] = L'\0';
            if (app->settings.res_dir[0] != '\0') {
                ui_utf8_to_wide(app->settings.res_dir, wdir, DDZ_SETTINGS_RES_DIR_CAP);
                if (wdir[0] != L'\0') {
                    disp = wdir;
                    val_col = res_dir_inactive ? UI_COL_TEXT_MUTED : UI_COL_TEXT;
                }
            }
            ui_draw_text_rect(&dr_lbl,
                              res_dir_inactive ? L"房间主题资源目录 (未生效: 无需下载):" : L"房间主题资源目录:",
                              res_dir_inactive ? UI_COL_WARN : UI_COL_ACCENT, 12, 1,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            ui_draw_text_rect(&dr_val, disp, val_col, 12, 0,
                              DT_LEFT | DT_TOP | DT_PATH_ELLIPSIS | DT_SINGLELINE);
            if (res_dir_inactive && tall_box) {
                UiRect dr_hint = ui_rect_make(pm->host_res_dir_rect.x + pad8,
                                              pm->host_res_dir_rect.y + ui_dp(42),
                                              pm->host_res_dir_rect.w - pad8 * 2,
                                              pm->host_res_dir_rect.h - ui_dp(46));
                ui_draw_text_rect(&dr_hint,
                                  L"当前策略为「无需下载」，请切换为「可选下载」或「强制下载」以启用资源包",
                                  UI_COL_WARN, 12, 0, DT_LEFT | DT_TOP | DT_WORDBREAK);
            }
        }
    }

    /* Join Card text */
    {
        UiRect jt = ui_rect_make(join_card.x + pad18, join_card.y + ui_dp(compact ? 10 : 14),
                                 join_card.w - pad18 * 2, ui_dp(28));
        UiRect ji = ui_rect_make(join_card.x + pad18, join_card.y + ui_dp(compact ? 38 : 46),
                                 join_card.w - pad18 * 2, ui_dp(44));
        ui_draw_text_rect(&jt, L"加入他人房间 (连接局域网)", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_utf8_to_wide(app->lan.host_ip, wip, 64);
        swprintf(wbuf, 128, L"目标服务器 IP: %ls\n目标端口: %d",
                 wip[0] ? wip : L"127.0.0.1", app->lan.port);
        ui_draw_text_rect(&ji, wbuf, UI_COL_TEXT_MUTED, 14, 0, DT_LEFT | DT_TOP);
    }

    draw_scan_list(pm);

    widget_button_draw(&pm->btn_lan_close);
    widget_button_draw(&pm->btn_edit_nick);
    widget_button_draw(&pm->btn_edit_uid);
    widget_button_draw(&pm->btn_pick_avatar);
    widget_button_draw(&pm->btn_clear_avatar);
    widget_button_draw(&pm->btn_bot_cycle);
    widget_button_draw(&pm->btn_host_port);
    widget_button_draw(&pm->btn_res_policy);
    widget_button_draw(&pm->btn_res_dir_pick);
    widget_button_draw(&pm->btn_res_dir_clear);
    widget_button_draw(&pm->btn_host_start);
    widget_button_draw(&pm->btn_join_ip);
    widget_button_draw(&pm->btn_join_port);
    widget_button_draw(&pm->btn_lan_scan);
    widget_button_draw(&pm->btn_join_start);

    err_r = ui_rect_make(r->x + pad, r->y + r->h - ui_dp(compact ? 42 : 46),
                         r->w - pad * 2, ui_dp(30));
    if (pm->join_pending) {
        int elapsed = (int)(GetTickCount() - pm->join_start_tick);
        int rem_s = (pm->join_timeout_ms - elapsed + 999) / 1000;
        if (rem_s < 0) rem_s = 0;
        ui_utf8_to_wide(app->lan.host_ip, wip, 64);
        swprintf(wbuf, 128, L"正在连接 %ls:%d... (剩余 %ds，点击取消可中止)",
                 wip[0] ? wip : L"", app->lan.port, rem_s);
        ui_draw_text_rect(&err_r, wbuf, UI_COL_ACCENT, 16, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else if (pm->lan_error[0] != L'\0') {
        ui_draw_text_rect(&err_r, pm->lan_error, UI_COL_DANGER, 16, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else if (app->settings.res_dir[0] != '\0' &&
               app->settings.res_policy == DDZ_RES_POLICY_NONE) {
        ui_draw_text_rect(&err_r,
                          L"注意: 已选择资源目录但资源策略为「无需下载」，开房后不会加载或分发该资源包。",
                          UI_COL_WARN, 14, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        ui_draw_text_rect(&err_r,
                          L"提示: 若局域网队友连不上，请检查 Windows 防火墙放行或确认同一局域网网段。",
                          UI_COL_TEXT_MUTED, 14, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

static void menu_right_draw(const UiRect* r, void* user)
{
    MenuRightCtx* ctx = (MenuRightCtx*)user;
    if (!ctx || !ctx->pm || !ctx->app) return;
    if (ctx->pm->show_lan_panel) {
        draw_lan_right_panel(r, ctx->pm, ctx->app);
    } else {
        draw_hero_artwork(r, ctx->pm);
    }
}

static void edit_text_with_inputbox(const wchar_t* prompt, const wchar_t* title,
                                    char* utf8_buf, int cap, int is_nick)
{
    wchar_t wcur[128];
    wchar_t wdef[128];
    int i;

    ui_utf8_to_wide(utf8_buf, wdef, 128);
    wcscpy(wcur, wdef);
    if (InputBox(wcur, 120, prompt, title, wdef, 360, 0, false)) {
        /* Strip whitespace for nick or host */
        wchar_t cleaned[128];
        int n = 0;
        for (i = 0; wcur[i] != L'\0' && n < 120; ++i) {
            if (wcur[i] == L' ' || wcur[i] == L'\t' || wcur[i] == L'\r' || wcur[i] == L'\n') {
                if (is_nick) continue;
                else continue;
            }
            cleaned[n++] = wcur[i];
        }
        cleaned[n] = L'\0';
        if (cleaned[0] != L'\0') {
            ui_wide_to_utf8(cleaned, utf8_buf, cap);
        }
    }
    flushmessage(EX_MOUSE | EX_KEY);
}

static void edit_port_with_inputbox(int* port)
{
    wchar_t wdef[32];
    wchar_t wcur[32];
    int v;

    swprintf(wdef, 32, L"%d", *port);
    wcscpy(wcur, wdef);
    if (InputBox(wcur, 30, L"请输入端口号 (1024 ~ 65535):", L"端口设置", wdef, 320, 0, false)) {
        v = _wtoi(wcur);
        if (v >= 1024 && v <= 65535) {
            *port = v;
        }
    }
    flushmessage(EX_MOUSE | EX_KEY);
}

static void menu_right_event(const UiRect* r, const ExMessage* msg, void* user)
{
    MenuRightCtx* ctx = (MenuRightCtx*)user;
    PageMenu* pm;
    AppState* app;
    (void)r;

    if (!ctx || !ctx->pm || !ctx->app || !ctx->pm->show_lan_panel) return;
    pm = ctx->pm;
    app = ctx->app;

    if (widget_button_handle(&pm->btn_lan_close, msg)) {
        page_menu_stop_scan(pm);
        pm->show_lan_panel = 0;
        pm->lan_error[0] = L'\0';
        if (pm->join_pending) {
            pm->pending_action = MENU_ACT_CANCEL_JOIN;
        }
        return;
    }
    if (widget_button_handle(&pm->btn_edit_nick, msg)) {
        edit_text_with_inputbox(L"请输入玩家昵称 (不含空格):", L"修改昵称",
                                app->lan.nick, DDZ_NICK_LEN, 1);
        refresh_nick_label(pm, app);
        return;
    }
    if (widget_button_handle(&pm->btn_edit_uid, msg)) {
        wchar_t wdef[DDZ_SETTINGS_USER_ID_CAP];
        wchar_t wcur[DDZ_SETTINGS_USER_ID_CAP];
        char cand[DDZ_SETTINGS_USER_ID_CAP];
        ui_utf8_to_wide(app->settings.user_id, wdef, DDZ_SETTINGS_USER_ID_CAP);
        wcscpy(wcur, wdef);
        if (InputBox(wcur, DDZ_SETTINGS_USER_ID_CAP - 1,
                     L"请输入玩家 ID (1~31 位 ASCII 字母/数字/._-，不含空格):",
                     L"修改玩家 ID", wdef, 380, 0, false)) {
            ui_wide_to_utf8(wcur, cand, DDZ_SETTINGS_USER_ID_CAP);
            if (cand[0] != '\0' && ddz_user_id_is_valid(cand)) {
                strncpy(app->settings.user_id, cand, DDZ_SETTINGS_USER_ID_CAP - 1);
                app->settings.user_id[DDZ_SETTINGS_USER_ID_CAP - 1] = '\0';
                settings_store_save(&app->settings);
                refresh_nick_label(pm, app);
                page_menu_set_error(pm, L"");
            } else {
                sound_play(SND_ERROR);
                page_menu_set_error(pm, L"玩家 ID 非法: 仅限 1~31 位 ASCII 字母/数字/._- 且不能含空格");
            }
        }
        flushmessage(EX_MOUSE | EX_KEY);
        return;
    }
    if (widget_button_handle(&pm->btn_pick_avatar, msg)) {
        wchar_t wpath[DDZ_SETTINGS_AVATAR_PATH_CAP];
        wchar_t err_w[96];
        err_w[0] = L'\0';
        if (avatar_gui_pick_file_dialog(wpath, DDZ_SETTINGS_AVATAR_PATH_CAP)) {
            if (avatar_gui_load_local_file(wpath, err_w, 96)) {
                ui_wide_to_utf8(wpath, app->settings.avatar_path,
                                DDZ_SETTINGS_AVATAR_PATH_CAP);
                settings_store_save(&app->settings);
                page_menu_set_error(pm, L"");
            } else {
                page_menu_set_error(pm, err_w[0] ? err_w : L"头像加载失败");
            }
            sync_join_controls(pm);
        }
        return;
    }
    if (widget_button_handle(&pm->btn_clear_avatar, msg)) {
        avatar_gui_clear_local();
        app->settings.avatar_path[0] = '\0';
        settings_store_save(&app->settings);
        page_menu_set_error(pm, L"");
        sync_join_controls(pm);
        return;
    }
    if (widget_button_handle(&pm->btn_bot_cycle, msg)) {
        app->lan.host_bot_count = (app->lan.host_bot_count + 1) % 3;
        refresh_lan_labels(pm, app);
        return;
    }
    if (widget_button_handle(&pm->btn_host_port, msg)) {
        edit_port_with_inputbox(&app->lan.port);
        return;
    }
    if (widget_button_handle(&pm->btn_res_policy, msg)) {
        sound_play(SND_CLICK);
        app->settings.res_policy = (app->settings.res_policy + 1) % 3;
        settings_store_save(&app->settings);
        refresh_lan_labels(pm, app);
        page_menu_set_error(pm, L"");
        return;
    }
    if (widget_button_handle(&pm->btn_res_dir_pick, msg)) {
        wchar_t wdir[DDZ_SETTINGS_RES_DIR_CAP];
        sound_play(SND_CLICK);
        if (res_gui_pick_dir_dialog(L"选择房间主题资源目录", wdir, DDZ_SETTINGS_RES_DIR_CAP)) {
            ui_wide_to_utf8(wdir, app->settings.res_dir, DDZ_SETTINGS_RES_DIR_CAP);
            settings_store_save(&app->settings);
            refresh_lan_labels(pm, app);
            sync_join_controls(pm);
            page_menu_set_error(pm, L"");
        }
        return;
    }
    if (widget_button_handle(&pm->btn_res_dir_clear, msg)) {
        sound_play(SND_CLICK);
        app->settings.res_dir[0] = '\0';
        settings_store_save(&app->settings);
        refresh_lan_labels(pm, app);
        sync_join_controls(pm);
        page_menu_set_error(pm, L"");
        return;
    }
    if (widget_button_handle(&pm->btn_join_ip, msg)) {
        edit_text_with_inputbox(L"请输入房主局域网 IP (如 192.168.1.10):", L"输入主机 IP",
                                app->lan.host_ip, sizeof(app->lan.host_ip), 0);
        return;
    }
    if (widget_button_handle(&pm->btn_join_port, msg)) {
        edit_port_with_inputbox(&app->lan.port);
        return;
    }
    if (widget_button_handle(&pm->btn_lan_scan, msg)) {
        if (pm->scan_running) {
            page_menu_stop_scan(pm);
            pm->scan_done = 1;
            widget_button_set_label(&pm->btn_lan_scan, L"重新扫描局域网 (9527)");
        } else {
            page_menu_set_error(pm, L"");
            memset(pm->scan_rooms, 0, sizeof(pm->scan_rooms));
            pm->scan_room_count = 0;
            pm->scan_selected = -1;
            pm->scan_hovered = -1;
            pm->scan_scroll = 0;
            pm->scan_done = 0;
            pm->scan_elapsed_ms = 0;
            pm->scan_last_click_idx = -1;
            if (pm->scanner &&
                ddz_lan_scanner_start(pm->scanner, DDZ_DEFAULT_PORT,
                                      DDZ_LAN_SCAN_TIMEOUT_MS) == 0) {
                pm->scan_running = 1;
                widget_button_set_label(&pm->btn_lan_scan, L"停止扫描 (10s)");
            } else {
                page_menu_set_error(pm, L"无法启动局域网扫描线程");
            }
        }
        return;
    }
    if (widget_button_handle(&pm->btn_host_start, msg)) {
        pm->pending_action = MENU_ACT_HOST_LAN;
        return;
    }
    if (widget_button_handle(&pm->btn_join_start, msg)) {
        pm->pending_action = pm->join_pending ? MENU_ACT_CANCEL_JOIN : MENU_ACT_JOIN_LAN;
        return;
    }

    if (msg->message == WM_MOUSEMOVE) {
        pm->scan_hovered = scan_row_at(pm, msg->x, msg->y);
    } else if (msg->message == WM_MOUSEWHEEL) {
        if (ui_rect_contains(&pm->scan_list_rect, msg->x, msg->y)) {
            int vis = scan_visible_rows(&pm->scan_list_rect);
            int max_scroll = pm->scan_room_count - vis;
            if (max_scroll < 0) max_scroll = 0;
            if (msg->wheel > 0) --pm->scan_scroll;
            else if (msg->wheel < 0) ++pm->scan_scroll;
            if (pm->scan_scroll < 0) pm->scan_scroll = 0;
            if (pm->scan_scroll > max_scroll) pm->scan_scroll = max_scroll;
        }
    } else if (msg->message == WM_LBUTTONDOWN && !pm->join_pending) {
        int idx = scan_row_at(pm, msg->x, msg->y);
        if (idx >= 0 && idx < pm->scan_room_count) {
            DWORD now = GetTickCount();
            pm->scan_selected = idx;
            strncpy(app->lan.host_ip, pm->scan_rooms[idx].ip,
                    sizeof(app->lan.host_ip) - 1);
            app->lan.host_ip[sizeof(app->lan.host_ip) - 1] = '\0';
            app->lan.port = DDZ_DEFAULT_PORT;
            page_menu_set_error(pm, L"");

            if (pm->scan_last_click_idx == idx &&
                (DWORD)(now - pm->scan_last_click_tick) <= 450u) {
                page_menu_stop_scan(pm);
                pm->pending_action = MENU_ACT_JOIN_LAN;
            }
            pm->scan_last_click_tick = now;
            pm->scan_last_click_idx = idx;
        }
    }
}

void page_menu_init(PageMenu* pm, AppState* app)
{
    UiRect zero = ui_rect_make(0, 0, 100, 40);
    if (!pm || !app) return;
    memset(pm, 0, sizeof(*pm));
    pm->scan_selected = -1;
    pm->scan_hovered = -1;
    pm->scan_last_click_idx = -1;
    pm->scanner = ddz_lan_scanner_new();

    menu_scaffold_init(&pm->sc, L"主菜单", L"MAIN MENU");
    widget_button_init(&pm->btn_lan_scan, zero, L"扫描局域网游戏 (9527)", 0);

    widget_button_init(&pm->btn_single, zero, L"单人游戏", 1);
    widget_button_init(&pm->btn_lan, zero, L"局域网联机", 0);
    widget_button_init(&pm->btn_settings, zero, L"设置", 0);
    widget_button_init(&pm->btn_credits, zero, L"制作人员列表", 0);
    widget_button_init(&pm->btn_exit, zero, L"退出", 0);
    widget_textview_init(&pm->tv_nick, zero, L"", 15, 0, UI_COL_TEXT_MUTED,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    widget_textview_init(&pm->tv_hint, zero, L"", 14, 0, UI_COL_DANGER,
                         DT_LEFT | DT_TOP | DT_WORDBREAK);

    menu_scaffold_add_button(&pm->sc, ID_MENU_SINGLE, &pm->btn_single, 48, 12);
    menu_scaffold_add_button(&pm->sc, ID_MENU_LAN, &pm->btn_lan, 48, 12);
    menu_scaffold_add_button(&pm->sc, ID_MENU_SETTINGS, &pm->btn_settings, 48, 12);
    menu_scaffold_add_button(&pm->sc, ID_MENU_CREDITS, &pm->btn_credits, 48, 12);
    menu_scaffold_add_button(&pm->sc, ID_MENU_EXIT, &pm->btn_exit, 48, 22);
    menu_scaffold_add_textview(&pm->sc, ID_MENU_TV_NICK, &pm->tv_nick, 26, 6);
    menu_scaffold_add_textview(&pm->sc, ID_MENU_TV_HINT, &pm->tv_hint, 54, 0);

    refresh_nick_label(pm, app);
    refresh_lan_labels(pm, app);

    net_init();
    net_local_ip(pm->local_ip, sizeof(pm->local_ip));
    net_shutdown();

    if (GetFileAttributesW(L"assets\\hero.png") != INVALID_FILE_ATTRIBUTES) {
        if (loadimage(&g_hero_img, L"assets\\hero.png") == 0) {
            pm->has_hero_img = 1;
        }
    }

    page_menu_layout(pm, app->win_w, app->win_h);
}

void page_menu_layout(PageMenu* pm, int win_w, int win_h)
{
    if (!pm) return;
    menu_scaffold_layout(&pm->sc, win_w, win_h);
    layout_lan_right_panel(pm, &pm->sc.right_panel);
}

void page_menu_set_error(PageMenu* pm, const wchar_t* err_msg)
{
    if (!pm) return;
    if (err_msg) {
        wcsncpy(pm->lan_error, err_msg, 127);
        pm->lan_error[127] = L'\0';
        widget_textview_set_text(&pm->tv_hint, err_msg);
    } else {
        pm->lan_error[0] = L'\0';
        widget_textview_set_text(&pm->tv_hint, L"");
    }
}

void page_menu_set_joining(PageMenu* pm, int joining, int timeout_ms)
{
    if (!pm) return;
    pm->join_pending = joining ? 1 : 0;
    if (pm->join_pending) {
        pm->join_start_tick = GetTickCount();
        pm->join_timeout_ms = (timeout_ms > 0) ? timeout_ms : DDZ_CONNECT_TIMEOUT_MS;
        page_menu_set_error(pm, L"");
    } else {
        pm->join_start_tick = 0;
        pm->join_timeout_ms = 0;
    }
    sync_join_controls(pm);
}

void page_menu_stop_scan(PageMenu* pm)
{
    if (!pm) return;
    if (pm->scanner) {
        ddz_lan_scanner_stop(pm->scanner);
    }
    pm->scan_running = 0;
    widget_button_set_label(&pm->btn_lan_scan, L"扫描局域网游戏 (9527)");
}

void page_menu_cleanup(PageMenu* pm)
{
    if (!pm) return;
    page_menu_stop_scan(pm);
    if (pm->scanner) {
        ddz_lan_scanner_free(pm->scanner);
        pm->scanner = NULL;
    }
}

void page_menu_update(PageMenu* pm, AppState* app)
{
    int running;
    int vis;
    int max_scroll;
    (void)app;

    if (!pm) return;
    if (pm->join_pending) {
        sync_join_controls(pm);
    }
    if (!pm->scanner) return;
    running = ddz_lan_scanner_running(pm->scanner);
    if (!pm->scan_running && !running) return;

    pm->scan_elapsed_ms = ddz_lan_scanner_elapsed_ms(pm->scanner);
    pm->scan_room_count = ddz_lan_scanner_results(pm->scanner, pm->scan_rooms,
                                                  DDZ_LAN_SCAN_MAX_ROOMS);

    if (pm->scan_selected >= pm->scan_room_count) {
        pm->scan_selected = (pm->scan_room_count > 0) ? (pm->scan_room_count - 1) : -1;
    }
    vis = scan_visible_rows(&pm->scan_list_rect);
    max_scroll = pm->scan_room_count - vis;
    if (max_scroll < 0) max_scroll = 0;
    if (pm->scan_scroll > max_scroll) pm->scan_scroll = max_scroll;
    if (pm->scan_scroll < 0) pm->scan_scroll = 0;

    if (running) {
        wchar_t wbuf[64];
        int rem_s = (DDZ_LAN_SCAN_TIMEOUT_MS - pm->scan_elapsed_ms + 999) / 1000;
        if (rem_s < 0) rem_s = 0;
        if (rem_s > 10) rem_s = 10;
        swprintf(wbuf, 64, L"停止扫描 (%ds)", rem_s);
        widget_button_set_label(&pm->btn_lan_scan, wbuf);
    } else {
        pm->scan_running = 0;
        pm->scan_done = 1;
        widget_button_set_label(&pm->btn_lan_scan, L"重新扫描局域网 (9527)");
    }
}

MenuAction page_menu_handle(PageMenu* pm, AppState* app, const ExMessage* msg)
{
    MenuRightCtx ctx;
    int clicked_id = 0;

    if (!pm || !app || !msg) return MENU_ACT_NONE;

    ctx.pm = pm;
    ctx.app = app;
    pm->pending_action = MENU_ACT_NONE;
    menu_scaffold_set_right(&pm->sc, menu_right_draw, menu_right_event, &ctx);

    if (menu_scaffold_handle(&pm->sc, msg, &clicked_id)) {
        switch (clicked_id) {
        case ID_MENU_SINGLE:
            page_menu_set_error(pm, L"");
            return MENU_ACT_START_SINGLE;
        case ID_MENU_LAN:
            if (pm->join_pending) {
                pm->show_lan_panel = 0;
                page_menu_stop_scan(pm);
                page_menu_set_error(pm, L"");
                return MENU_ACT_CANCEL_JOIN;
            }
            pm->show_lan_panel = !pm->show_lan_panel;
            if (pm->show_lan_panel) {
                sync_join_controls(pm);
            } else {
                page_menu_stop_scan(pm);
            }
            page_menu_set_error(pm, L"");
            return MENU_ACT_NONE;
        case ID_MENU_SETTINGS:
            return MENU_ACT_GO_SETTINGS;
        case ID_MENU_CREDITS:
            return MENU_ACT_GO_CREDITS;
        case ID_MENU_EXIT:
            return MENU_ACT_EXIT;
        default:
            break;
        }
    }

    if (pm->pending_action != MENU_ACT_NONE) {
        MenuAction act = pm->pending_action;
        pm->pending_action = MENU_ACT_NONE;
        return act;
    }

    return MENU_ACT_NONE;
}

void page_menu_draw(const PageMenu* pm, const AppState* app)
{
    MenuRightCtx ctx;
    if (!pm || !app) return;
    ctx.pm = (PageMenu*)pm;
    ctx.app = (AppState*)app;
    ((PageMenu*)pm)->sc.right_draw = menu_right_draw;
    ((PageMenu*)pm)->sc.right_user = &ctx;
    menu_scaffold_draw(&pm->sc);
}
