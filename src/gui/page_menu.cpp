#include "page_menu.h"
#include "widgets/widget_card.h"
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
    wchar_t line[96];
    ui_utf8_to_wide(app->lan.nick, wnick, DDZ_NICK_LEN);
    swprintf(line, 96, L"当前玩家昵称: %ls", wnick[0] ? wnick : L"玩家");
    widget_textview_set_text(&pm->tv_nick, line);
}

static void refresh_lan_labels(PageMenu* pm, const AppState* app)
{
    wchar_t wbuf[64];
    swprintf(wbuf, 64, L"补位机器人: %d 个", app->lan.host_bot_count);
    widget_button_set_label(&pm->btn_bot_cycle, wbuf);
}

static void sync_join_controls(PageMenu* pm)
{
    int lock;
    if (!pm) return;
    lock = pm->join_pending ? 1 : 0;

    pm->btn_edit_nick.enabled = !lock;
    pm->btn_bot_cycle.enabled = !lock;
    pm->btn_host_port.enabled = !lock;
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
    int pad = 28;
    int col_w = (r->w - pad * 3) / 2;
    int card_top = r->y + 132;
    int card_h = r->h - 196;

    if (card_h < 220) card_h = 220;

    widget_button_init(&pm->btn_lan_close,
                       ui_rect_make(r->x + r->w - 134, r->y + 22, 108, 36),
                       L"返回主视觉", 0);
    widget_button_init(&pm->btn_edit_nick,
                       ui_rect_make(r->x + pad, r->y + 74, 150, 36),
                       L"修改我的昵称", 0);

    /* Left card: Host room */
    {
        int lx = r->x + pad;
        wchar_t bot_lbl[64];
        wcsncpy(bot_lbl, pm->btn_bot_cycle.label, 63);
        bot_lbl[63] = L'\0';
        widget_button_init(&pm->btn_bot_cycle,
                           ui_rect_make(lx + 18, card_top + 114, col_w - 36, 40),
                           bot_lbl, 0);
        widget_button_init(&pm->btn_host_port,
                           ui_rect_make(lx + 18, card_top + 166, col_w - 36, 40),
                           L"修改监听端口", 0);
        widget_button_init(&pm->btn_host_start,
                           ui_rect_make(lx + 18, card_top + card_h - 60, col_w - 36, 46),
                           L"创建并进入房间", 1);
    }

    /* Right card: Join room + LAN scanner */
    {
        int rx = r->x + pad * 2 + col_w;
        int inner_w = col_w - 36;
        int half_w = (inner_w - 10) / 2;
        int list_h = card_h - 184 - 72;
        wchar_t scan_lbl[64];

        if (list_h < 84) list_h = 84;
        wcsncpy(scan_lbl, pm->btn_lan_scan.label, 63);
        scan_lbl[63] = L'\0';

        widget_button_init(&pm->btn_join_ip,
                           ui_rect_make(rx + 18, card_top + 96, half_w, 36),
                           L"输入主机 IP", 0);
        widget_button_init(&pm->btn_join_port,
                           ui_rect_make(rx + 18 + half_w + 10, card_top + 96,
                                        inner_w - half_w - 10, 36),
                           L"修改端口", 0);
        widget_button_init(&pm->btn_lan_scan,
                           ui_rect_make(rx + 18, card_top + 140, inner_w, 36),
                           scan_lbl[0] ? scan_lbl : L"扫描局域网游戏 (9527)", 0);
        pm->scan_list_rect = ui_rect_make(rx + 18, card_top + 184, inner_w, list_h);
        widget_button_init(&pm->btn_join_start,
                           ui_rect_make(rx + 18, card_top + card_h - 60, inner_w, 46),
                           L"连接并加入房间", 1);
    }
    sync_join_controls(pm);
}

static void draw_hero_artwork(const UiRect* r, const PageMenu* pm)
{
    int cx = r->x + r->w / 2;
    int cy = r->y + r->h / 2;
    UiRect inner = ui_rect_make(r->x + 22, r->y + 22, r->w - 44, r->h - 44);
    UiRect title_r, sub_r, desc_r;

    if (pm->has_hero_img) {
        putimage(inner.x, inner.y, &g_hero_img);
        return;
    }

    /* Rich procedural hero illustration */
    ui_draw_panel_box(&inner, RGB(20, 48, 36), RGB(62, 118, 86), 14);

    /* Decorative radial frame */
    setlinecolor(RGB(44, 102, 72));
    setlinestyle(PS_SOLID, 2);
    roundrect(inner.x + 14, inner.y + 14,
              inner.x + inner.w - 14, inner.y + inner.h - 14, 12, 12);

    /* Gold crown emblem */
    {
        POINT crown[7];
        int ex = cx;
        int ey = inner.y + 82;
        crown[0].x = ex - 38; crown[0].y = ey + 24;
        crown[1].x = ex - 44; crown[1].y = ey - 10;
        crown[2].x = ex - 20; crown[2].y = ey + 8;
        crown[3].x = ex;      crown[3].y = ey - 22;
        crown[4].x = ex + 20; crown[4].y = ey + 8;
        crown[5].x = ex + 44; crown[5].y = ey - 10;
        crown[6].x = ex + 38; crown[6].y = ey + 24;
        setfillcolor(UI_COL_ACCENT);
        setlinecolor(RGB(255, 232, 150));
        setlinestyle(PS_SOLID, 2);
        fillpolygon(crown, 7);
    }

    title_r = ui_rect_make(inner.x + 20, inner.y + 122, inner.w - 40, 56);
    sub_r = ui_rect_make(inner.x + 20, inner.y + 180, inner.w - 40, 32);
    ui_draw_text_rect(&title_r, L"欢乐三人斗地主", UI_COL_ACCENT_HOVER, 46, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    ui_draw_text_rect(&sub_r, L"本地双机器人对战 · 局域网联机（支持补位）",
                      UI_COL_TEXT, 20, 0, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Fanned showcase cards (using widget_card_draw) */
    {
        int showcase[5] = { 10, 24, 51, 52, 53 }; /* K♣, A♦, 2♠, 小王, 大王 */
        int cw = 86;
        int ch = 122;
        int gap = 58;
        int sx = cx - (cw + gap * 4) / 2;
        int sy = cy - 10;
        int i;
        for (i = 0; i < 5; ++i) {
            int offset_y = (i == 2) ? -14 : ((i == 1 || i == 3) ? -6 : 6);
            int vis = (i >= 3) ? CARD_VIS_BOMB_HIGHLIGHT : CARD_VIS_NORMAL;
            widget_card_draw(showcase[i], sx + i * gap, sy + offset_y, cw, ch, vis);
        }
    }

    desc_r = ui_rect_make(inner.x + 40, inner.y + inner.h - 96, inner.w - 80, 68);
    ui_draw_panel_box(&desc_r, RGB(18, 36, 28), RGB(54, 98, 74), 10);
    ui_draw_text_rect(&desc_r,
                      L"操作说明: 点击手牌选中(普通牌压暗, 炸弹/王炸彩色高亮) · 支持一键理牌与提示",
                      RGB(205, 224, 212), 16, 0,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static int scan_visible_rows(const UiRect* list_r)
{
    int avail = list_r->h - 32;
    int vis = (avail > 0) ? (avail / 44) : 1;
    return (vis >= 1) ? vis : 1;
}

static int scan_row_at(const PageMenu* pm, int px, int py)
{
    int row_y = pm->scan_list_rect.y + 30;
    int row_h = 40;
    int step = 44;
    int vis = scan_visible_rows(&pm->scan_list_rect);
    int i;

    if (!ui_rect_contains(&pm->scan_list_rect, px, py)) return -1;
    if (px < pm->scan_list_rect.x + 8 || px > pm->scan_list_rect.x + pm->scan_list_rect.w - 8) {
        return -1;
    }

    for (i = 0; i < vis; ++i) {
        int idx = pm->scan_scroll + i;
        int y = row_y + i * step;
        if (idx >= pm->scan_room_count) break;
        if (y + row_h > pm->scan_list_rect.y + pm->scan_list_rect.h - 4) break;
        if (py >= y && py < y + row_h) return idx;
    }
    return -1;
}

static void draw_scan_list(const PageMenu* pm)
{
    const UiRect* lr = &pm->scan_list_rect;
    UiRect hdr_r = ui_rect_make(lr->x + 10, lr->y + 4, lr->w - 20, 22);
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
        int y = lr->y + 30 + i * 44;
        UiRect row_r, name_r, ip_r, badge_r;
        const DdzLanRoom* rm;
        COLORREF fill, border, badge_col;
        wchar_t wnick[DDZ_NICK_LEN];
        wchar_t wip[64];
        wchar_t line1[96];
        wchar_t line2[80];
        wchar_t badge[48];

        if (idx >= pm->scan_room_count) break;
        if (y + 40 > lr->y + lr->h - 4) break;

        rm = &pm->scan_rooms[idx];
        row_r = ui_rect_make(lr->x + 8, y, lr->w - 16, 40);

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

        name_r = ui_rect_make(row_r.x + 10, row_r.y + 3, row_r.w - 126, 18);
        ip_r = ui_rect_make(row_r.x + 10, row_r.y + 21, row_r.w - 126, 16);
        badge_r = ui_rect_make(row_r.x + row_r.w - 116, row_r.y + 4, 106, 32);

        ui_draw_text_rect(&name_r, line1, UI_COL_TEXT, 14, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&ip_r, line2, UI_COL_TEXT_MUTED, 12, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&badge_r, badge, badge_col, 13, 1,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
}

static void draw_lan_right_panel(const UiRect* r, PageMenu* pm, const AppState* app)
{
    int pad = 28;
    int col_w = (r->w - pad * 3) / 2;
    int card_top = r->y + 132;
    int card_h = r->h - 196;
    UiRect hdr_r = ui_rect_make(r->x + pad, r->y + 20, r->w - 180, 38);
    UiRect nick_r = ui_rect_make(r->x + pad + 166, r->y + 74, r->w - pad * 2 - 170, 36);
    UiRect host_card, join_card, err_r;
    wchar_t wbuf[128];
    wchar_t wip[64];
    wchar_t wnick[DDZ_NICK_LEN];

    if (card_h < 220) card_h = 220;

    ui_draw_text_rect(&hdr_r, L"局域网联机大厅", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ui_utf8_to_wide(app->lan.nick, wnick, DDZ_NICK_LEN);
    swprintf(wbuf, 128, L"当前昵称: %ls", wnick[0] ? wnick : L"玩家");
    ui_draw_text_rect(&nick_r, wbuf, UI_COL_TEXT, 18, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    host_card = ui_rect_make(r->x + pad, card_top, col_w, card_h);
    join_card = ui_rect_make(r->x + pad * 2 + col_w, card_top, col_w, card_h);
    ui_draw_panel_box(&host_card, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    ui_draw_panel_box(&join_card, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);

    /* Host Card text */
    {
        UiRect ht = ui_rect_make(host_card.x + 18, host_card.y + 16, host_card.w - 36, 30);
        UiRect hi = ui_rect_make(host_card.x + 18, host_card.y + 52, host_card.w - 36, 52);
        ui_draw_text_rect(&ht, L"创建局域网房间 (本机开服)", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_utf8_to_wide(pm->local_ip, wip, 64);
        swprintf(wbuf, 128, L"本机局域网 IP: %ls\n监听端口: %d (房间内仍可随时机器人补位)",
                 wip[0] ? wip : L"127.0.0.1", app->lan.port);
        ui_draw_text_rect(&hi, wbuf, UI_COL_TEXT_MUTED, 15, 0, DT_LEFT | DT_TOP);
    }

    /* Join Card text */
    {
        UiRect jt = ui_rect_make(join_card.x + 18, join_card.y + 14, join_card.w - 36, 28);
        UiRect ji = ui_rect_make(join_card.x + 18, join_card.y + 46, join_card.w - 36, 44);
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
    widget_button_draw(&pm->btn_bot_cycle);
    widget_button_draw(&pm->btn_host_port);
    widget_button_draw(&pm->btn_host_start);
    widget_button_draw(&pm->btn_join_ip);
    widget_button_draw(&pm->btn_join_port);
    widget_button_draw(&pm->btn_lan_scan);
    widget_button_draw(&pm->btn_join_start);

    err_r = ui_rect_make(r->x + pad, r->y + r->h - 46, r->w - pad * 2, 30);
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
    if (widget_button_handle(&pm->btn_bot_cycle, msg)) {
        app->lan.host_bot_count = (app->lan.host_bot_count + 1) % 3;
        refresh_lan_labels(pm, app);
        return;
    }
    if (widget_button_handle(&pm->btn_host_port, msg)) {
        edit_port_with_inputbox(&app->lan.port);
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

    menu_scaffold_init(&pm->sc, L"斗地主", L"EasyX 面向过程版客户端");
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
            if (!pm->show_lan_panel) {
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
