#include "page_game.h"
#include "widgets/widget_card.h"
#include "tcp.h"
#include "sound.h"
#include "settings_store.h"
#include "avatar_gui.h"
#include "res_gui.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define PLAY_ANIM_DURATION_MS  260
#define PLAY_ANIM_STAGGER_STEP 14
#define PLAY_ANIM_STAGGER_MAX  70
#define PLAY_ANIM_HOLD_CLEARED 140

#define DEAL_ANIM_STEP_MS      18
#define DEAL_ANIM_FLIGHT_MS    200
#define DEAL_ANIM_SFX_MS       320
#define DEAL_DECK_CARD_W       60
#define DEAL_DECK_CARD_H       86
#define DEAL_OPP_CARD_W        38
#define DEAL_OPP_CARD_H        54

static int anim_round_f(float v)
{
    return (v >= 0.0f) ? (int)(v + 0.5f) : (int)(v - 0.5f);
}

static UiRect played_zone_pass_pill_rect(const UiRect* r)
{
    int pw = ui_dp(104);
    int ph = ui_dp(36);
    return ui_rect_make(r->x + (r->w - pw) / 2, r->y + (r->h - ph) / 2, pw, ph);
}

static void hover_rect_handle(WidgetHoverState* h, const UiRect* r,
                              int active, const ExMessage* msg)
{
    int inside;
    if (!h || !msg) return;
    if (!active || !r) {
        widget_hover_reset(h);
        return;
    }
    if (msg->message != WM_MOUSEMOVE &&
        msg->message != WM_LBUTTONDOWN &&
        msg->message != WM_LBUTTONUP) {
        return;
    }
    inside = ui_rect_contains(r, msg->x, msg->y);
    if (inside) {
        widget_hover_set_pos(h, msg->x, msg->y);
    }
    widget_hover_set(h, inside);
}

static void draw_glow_panel_box(const UiRect* r, COLORREF fill, COLORREF border,
                                int radius, const WidgetHoverState* hover)
{
    float glow_t;
    if (!r) return;
    ui_draw_panel_box(r, fill, border, radius);
    if (!hover) return;
    glow_t = widget_hover_eval(hover, 1, ui_time_now_ms());
    if (hover->has_hover_pos && glow_t > 0.001f) {
        WidgetGlowParams gp;
        widget_glow_params_init(&gp, glow_t * WIDGET_GLOW_ALPHA_DEFAULT);
        gp.corner_r = ui_dp(radius / 2);
        gp.inclusive_end = 1;
        gp.match_count = 2;
        gp.match_cols[0] = fill;
        gp.match_cols[1] = border;
        widget_glow_apply_rect(r, hover->hover_x, hover->hover_y, &gp);
    }
}

static void cancel_seat_play_anim(PageGame* pg, int seat)
{
    if (!pg || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    pg->seat_play_anim[seat].active = 0;
}

static void cancel_all_play_anims(PageGame* pg)
{
    int i;
    if (!pg) return;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        pg->seat_play_anim[i].active = 0;
    }
}

static void cancel_deal_anim(PageGame* pg)
{
    if (!pg) return;
    pg->deal_anim.active = 0;
    pg->deal_anim.deferred_bid_turn = 0;
    pg->btn_sort.enabled = 1;
}

static double deal_anim_total_ms(const DealAnim* a)
{
    int total_cards;
    if (!a || a->card_count <= 0) return 0.0;
    total_cards = a->card_count * DDZ_NUM_SEATS;
    return (double)(total_cards - 1) * (double)DEAL_ANIM_STEP_MS + (double)DEAL_ANIM_FLIGHT_MS;
}

static void start_deal_anim(PageGame* pg, const AppState* app)
{
    int n;
    int deferred;
    int i;
    double now;

    if (!pg || !app || !app->settings.anim_enabled) return;
    n = pg->hand.count;
    if (n <= 0) return;
    if (n > DDZ_MAX_HAND) n = DDZ_MAX_HAND;

    deferred = pg->deal_anim.deferred_bid_turn;
    now = ui_time_now_ms();

    pg->deal_anim.active = 1;
    pg->deal_anim.card_count = n;
    pg->deal_anim.start_ms = now;
    pg->deal_anim.last_sfx_ms = now;
    pg->deal_anim.deferred_bid_turn = deferred;

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        widget_hover_reset(&pg->pass_hover[i]);
    }
    pg->btn_sort.enabled = 0;
    widget_hand_clear_selection(&pg->hand);
    widget_timer_stop(&pg->timer);
    sound_play(SND_DEAL);
}

static int deal_anim_landed_count(const DealAnim* a, double now, int slot)
{
    double elapsed;
    int landed = 0;
    int r;

    if (!a || !a->active || a->card_count <= 0) return 0;
    elapsed = now - a->start_ms;
    if (elapsed < 0.0) elapsed = 0.0;

    for (r = 0; r < a->card_count; ++r) {
        int k = r * DDZ_NUM_SEATS + slot;
        double finish_ms = (double)k * (double)DEAL_ANIM_STEP_MS + (double)DEAL_ANIM_FLIGHT_MS;
        if (elapsed >= finish_ms) {
            ++landed;
        } else {
            break;
        }
    }
    return landed;
}

static void tick_deal_anim(PageGame* pg, const AppState* app)
{
    double now;
    double elapsed;
    double total_ms;
    double launch_end;

    if (!pg || !pg->deal_anim.active) return;

    if (app && !app->settings.anim_enabled) {
        int deferred = pg->deal_anim.deferred_bid_turn;
        cancel_deal_anim(pg);
        if (deferred && app->client && !pg->round_over && !pg->disconnected &&
            ddz_client_phase(app->client) == DDZ_PHASE_BIDDING) {
            widget_timer_start(&pg->timer, DDZ_BID_TIMEOUT_SEC);
            if (ddz_client_turn(app->client) == ddz_client_my_seat(app->client)) {
                sound_play(SND_TURN);
            }
        }
        return;
    }

    now = ui_time_now_ms();
    elapsed = now - pg->deal_anim.start_ms;
    if (elapsed < 0.0) elapsed = 0.0;
    total_ms = deal_anim_total_ms(&pg->deal_anim);
    launch_end = (pg->deal_anim.card_count > 0)
               ? (double)(pg->deal_anim.card_count * DDZ_NUM_SEATS - 1) * (double)DEAL_ANIM_STEP_MS
               : 0.0;

    if (elapsed < launch_end &&
        (now - pg->deal_anim.last_sfx_ms) >= (double)DEAL_ANIM_SFX_MS) {
        pg->deal_anim.last_sfx_ms = now;
        sound_play(SND_DEAL);
    }

    if (elapsed >= total_ms) {
        int deferred = pg->deal_anim.deferred_bid_turn;
        cancel_deal_anim(pg);
        if (deferred && app && app->client && !pg->round_over && !pg->disconnected &&
            ddz_client_phase(app->client) == DDZ_PHASE_BIDDING) {
            widget_timer_start(&pg->timer, DDZ_BID_TIMEOUT_SEC);
            if (ddz_client_turn(app->client) == ddz_client_my_seat(app->client)) {
                sound_play(SND_TURN);
            }
        }
    }
}

static void draw_deal_anim(const PageGame* pg, double now)
{
    int count;
    int total_cards;
    double elapsed;
    int deck_w = ui_dp(DEAL_DECK_CARD_W);
    int deck_h = ui_dp(DEAL_DECK_CARD_H);
    int opp_w = ui_dp(DEAL_OPP_CARD_W);
    int opp_h = ui_dp(DEAL_OPP_CARD_H);
    int layer_dx = ui_dp_min1(1);
    int layer_dy = ui_dp_min1(2);
    int deck_x;
    int deck_y;
    int launched;
    int remaining;
    int k;

    if (!pg || !pg->deal_anim.active || pg->deal_anim.card_count <= 0) return;

    count = pg->deal_anim.card_count;
    total_cards = count * DDZ_NUM_SEATS;
    elapsed = now - pg->deal_anim.start_ms;
    if (elapsed < 0.0) elapsed = 0.0;

    deck_x = pg->gs.win_w / 2 - deck_w / 2;
    deck_y = pg->gs.win_h / 2 - ui_dp(44) - deck_h / 2;

    launched = (int)(elapsed / (double)DEAL_ANIM_STEP_MS) + 1;
    if (launched > total_cards) launched = total_cards;
    remaining = total_cards - launched;

    if (remaining > 0) {
        int layers = (remaining + 6) / 7;
        int layer;
        int sh_x = ui_dp(4);
        int sh_y = ui_dp(6);
        int r7 = ui_dp(7);

        setfillcolor(RGB(14, 54, 34));
        setlinecolor(RGB(14, 54, 34));
        setlinestyle(PS_SOLID, ui_dp_min1(1));
        fillroundrect(deck_x + sh_x, deck_y + sh_y,
                      deck_x + deck_w + sh_x, deck_y + deck_h + sh_y, r7, r7);

        for (layer = 0; layer < layers; ++layer) {
            widget_card_draw(-1, deck_x - layer * layer_dx, deck_y - layer * layer_dy,
                             deck_w, deck_h, CARD_VIS_BACK);
        }
    }

    for (k = 0; k < total_cards; ++k) {
        double delay = (double)k * (double)DEAL_ANIM_STEP_MS;
        int round;
        int slot;
        int rem_at_launch;
        int top_layer;
        int src_x, src_y;
        UiRect dst_r;
        int card_id = -1;
        int vis = CARD_VIS_BACK;
        float arc_h = ui_dp_f(24.0f);
        float u, inv, ease, arc;
        int cur_x, cur_y, cur_w, cur_h;

        if (elapsed < delay || elapsed >= delay + (double)DEAL_ANIM_FLIGHT_MS) {
            continue;
        }

        round = k / DDZ_NUM_SEATS;
        slot  = k % DDZ_NUM_SEATS;

        rem_at_launch = total_cards - k;
        top_layer = (rem_at_launch > 0) ? ((rem_at_launch + 6) / 7 - 1) : 0;
        src_x = deck_x - top_layer * layer_dx;
        src_y = deck_y - top_layer * layer_dy;

        if (slot == 0) {
            if (round >= pg->hand.count ||
                !widget_hand_get_slot_rect(&pg->hand, round, &dst_r)) {
                continue;
            }
            card_id = pg->hand.cards[round];
            vis = CARD_VIS_NORMAL;
            arc_h = ui_dp_f(24.0f);
        } else if (slot == 1) {
            UiRect ar = pg->gs.right_avatar_rect;
            dst_r = ui_rect_make(ar.x + (ar.w - opp_w) / 2,
                                 ar.y + (ar.h - opp_h) / 2,
                                 opp_w, opp_h);
            card_id = -1;
            vis = CARD_VIS_BACK;
            arc_h = ui_dp_f(28.0f);
        } else {
            UiRect ar = pg->gs.left_avatar_rect;
            dst_r = ui_rect_make(ar.x + (ar.w - opp_w) / 2,
                                 ar.y + (ar.h - opp_h) / 2,
                                 opp_w, opp_h);
            card_id = -1;
            vis = CARD_VIS_BACK;
            arc_h = ui_dp_f(28.0f);
        }

        u    = (float)((elapsed - delay) / (double)DEAL_ANIM_FLIGHT_MS);
        inv  = 1.0f - u;
        ease = 1.0f - inv * inv * inv;
        arc  = 4.0f * u * (1.0f - u) * arc_h;

        cur_x = anim_round_f((float)src_x + ((float)dst_r.x - (float)src_x) * ease);
        cur_y = anim_round_f((float)src_y + ((float)dst_r.y - (float)src_y) * ease - arc);
        cur_w = anim_round_f((float)deck_w + ((float)dst_r.w - (float)deck_w) * ease);
        cur_h = anim_round_f((float)deck_h + ((float)dst_r.h - (float)deck_h) * ease);

        widget_card_draw(card_id, cur_x, cur_y, cur_w, cur_h, vis);
    }
}

static void start_seat_play_anim(PageGame* pg, const AppState* app, int seat,
                                 const int* cards, int ncards, int combo_type);
static void tick_play_anims(PageGame* pg, const AppState* app);

static const wchar_t* err_code_to_zh(int code)
{
    switch (code) {
    case DDZ_ERR_LINE_TOO_LONG:  return L"指令过长（连接已断开）";
    case DDZ_ERR_BAD_COMMAND:    return L"指令有误";
    case DDZ_ERR_NOT_JOINED:     return L"请先加入房间";
    case DDZ_ERR_NOT_YOUR_TURN:  return L"还没轮到你";
    case DDZ_ERR_BAD_PHASE:      return L"当前阶段不能这么做";
    case DDZ_ERR_ROOM_FULL:      return L"房间已满";
    case DDZ_ERR_BAD_SEAT:       return L"座位错误";
    case DDZ_ERR_ALREADY_JOINED: return L"你已经加入过了";
    case DDZ_ERR_RES_REQUIRED:   return L"服务器强制要求下载资源，加载失败无法加入";
    case DDZ_ERR_RES_NOT_FOUND:  return L"请求的服务器资源不存在";
    case DDZ_ERR_RES_INVALID:    return L"服务器资源校验失败或格式无效";
    case DDZ_ERR_RES_TOO_LARGE:  return L"资源体积超出服务器上限";
    case DDZ_ERR_BAD_COMBO:      return L"选中的牌型不合法";
    case DDZ_ERR_CARD_NOT_OWNED: return L"手牌校验失败";
    case DDZ_ERR_CANNOT_BEAT:    return L"压不过上家的牌";
    case DDZ_ERR_MUST_BEAT:      return L"首出时必须出牌";
    case DDZ_ERR_BAD_BID:        return L"叫分必须高于当前最高分";
    case DDZ_ERR_BAD_MSG_ID:     return L"预设短消息不存在";
    case DDZ_ERR_FORBIDDEN_SCOPE: return L"当前身份不能发送仅农民可见消息";
    default:                     return L"服务器内部错误";
    }
}

static void show_toast(PageGame* pg, const wchar_t* msg)
{
    if (!pg || !msg) return;
    wcsncpy(pg->toast_msg, msg, 127);
    pg->toast_msg[127] = L'\0';
    pg->toast_expire_tick = GetTickCount() + 2600;
}

static void clear_chat_bubbles(PageGame* pg)
{
    int i;
    if (!pg) return;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        pg->seat_chat[i].active = 0;
        pg->seat_chat[i].msg_id = 0;
        pg->seat_chat[i].scope = DDZ_MSG_SCOPE_GLOBAL;
        pg->seat_chat[i].text[0] = L'\0';
        pg->seat_chat[i].expire_tick = 0;
    }
}

static int can_use_farmer_scope(const AppState* app)
{
    int phase, ll, me;
    if (!app || !app->client) return 0;
    phase = ddz_client_phase(app->client);
    ll = ddz_client_landlord(app->client);
    me = ddz_client_my_seat(app->client);
    if (phase != DDZ_PHASE_PLAYING) return 0;
    if (ll < 0 || me < 0 || me == ll) return 0;
    return 1;
}

static int active_msg_count(const AppState* app)
{
    if (app && app->client) {
        return ddz_client_msg_count(app->client);
    }
    return ddz_messages_count();
}

static int active_msg_at(const AppState* app, int idx, int* id_out,
                         char* text_out, int text_cap)
{
    if (app && app->client) {
        return ddz_client_msg_at(app->client, idx, id_out, text_out, text_cap);
    }
    {
        const DdzPresetMessage* pm = ddz_messages_at(idx);
        if (!pm) return 0;
        if (id_out) *id_out = pm->id;
        if (text_out && text_cap > 0) {
            strncpy(text_out, pm->text ? pm->text : "", (size_t)(text_cap - 1));
            text_out[text_cap - 1] = '\0';
        }
        return 1;
    }
}

static int active_msg_text(const AppState* app, int msg_id, char* out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    if (app && app->client) {
        return ddz_client_msg_text(app->client, msg_id, out, cap);
    }
    {
        const char* s = ddz_messages_text(msg_id);
        if (!s || !s[0]) return 0;
        strncpy(out, s, (size_t)(cap - 1));
        out[cap - 1] = '\0';
        return (int)strlen(out);
    }
}

static void chat_list_metrics(const PageGame* pg, int total,
                              int* out_row_h, int* out_gap,
                              int* out_vis_rows, int* out_max_scroll)
{
    int row_h = ui_dp(34);
    int gap = ui_dp(4);
    int step = row_h + gap;
    int vis = 1;
    int max_sc;
    if (pg && pg->chat_list_rect.h > 0 && step > 0) {
        vis = (pg->chat_list_rect.h + gap) / step;
        if (vis < 1) vis = 1;
    }
    max_sc = total - vis;
    if (max_sc < 0) max_sc = 0;
    if (out_row_h) *out_row_h = row_h;
    if (out_gap) *out_gap = gap;
    if (out_vis_rows) *out_vis_rows = vis;
    if (out_max_scroll) *out_max_scroll = max_sc;
}

static UiRect chat_list_item_rect(const PageGame* pg, int vis_idx, int row_h, int gap)
{
    return ui_rect_make(pg->chat_list_rect.x,
                        pg->chat_list_rect.y + vis_idx * (row_h + gap),
                        pg->chat_list_rect.w,
                        row_h);
}

static void layout_res_warning_banner(PageGame* pg)
{
    int bw = ui_dp(660);
    int bh = ui_dp(38);
    int max_bw;
    int bx, by;
    int btn_sz = ui_dp(24);

    if (!pg) return;
    max_bw = pg->gs.win_w - ui_dp(40);
    if (bw > max_bw) bw = max_bw;
    if (bw < ui_dp(260)) bw = ui_dp(260);

    bx = (pg->gs.win_w - bw) / 2;
    by = pg->gs.center_banner_rect.y + pg->gs.center_banner_rect.h + ui_dp(6);
    pg->res_warning_rect = ui_rect_make(bx, by, bw, bh);
    pg->btn_res_warning_close.rect = ui_rect_make(bx + bw - btn_sz - ui_dp(8),
                                                  by + (bh - btn_sz) / 2,
                                                  btn_sz, btn_sz);
}

static void populate_res_warning_banner(PageGame* pg, DdzClient* cli)
{
    int cnt;
    char detail[128];
    wchar_t wdetail[128];

    if (!pg || !cli) return;
    cnt = ddz_client_res_warning_count(cli);
    if (cnt <= 0) return;

    detail[0] = '\0';
    wdetail[0] = L'\0';
    if (ddz_client_res_warning_text(cli, 0, detail, (int)sizeof(detail)) > 0 && detail[0] != '\0') {
        ui_utf8_to_wide(detail, wdetail, 128);
    }

    pg->res_warning_count = cnt;
    pg->res_warning_active = 1;
    if (wdetail[0] != L'\0') {
        swprintf(pg->res_warning_msg, 256,
                 L"资源告警: %d 项可选资源加载失败，已回落本地默认 (%ls)", cnt, wdetail);
    } else {
        swprintf(pg->res_warning_msg, 256,
                 L"资源告警: %d 项可选资源下载/校验失败，已自动回落为本地默认资源", cnt);
    }
    pg->res_warning_msg[255] = L'\0';
}

static void layout_chat_panel(PageGame* pg, int total_msgs)
{
    int pw = ui_dp(360);
    int max_pw;
    int px, py;
    int pad14 = ui_dp(14);
    int header_h = ui_dp(42);
    int scope_h = ui_dp(34);
    int hint_h = ui_dp(20);
    int bottom_h = ui_dp(34);
    int row_h = ui_dp(34);
    int gap = ui_dp(4);
    int want_rows;
    int list_h;
    int ph, max_ph;
    int btn_w;
    int max_sc = 0;

    if (!pg) return;
    if (total_msgs <= 0) total_msgs = ddz_messages_count();
    want_rows = (total_msgs < 7) ? total_msgs : 7;
    max_pw = pg->gs.win_w - ui_dp(24);
    if (pw > max_pw) pw = max_pw;
    if (pw < ui_dp(240)) pw = ui_dp(240);

    px = pg->gs.btn_chat_rect.x + pg->gs.btn_chat_rect.w - pw;
    if (px < ui_dp(12)) px = ui_dp(12);
    py = pg->gs.btn_chat_rect.y + pg->gs.btn_chat_rect.h + ui_dp(8);

    max_ph = pg->gs.win_h - py - ui_dp(16);
    if (want_rows < 1) want_rows = 1;
    list_h = want_rows * row_h + (want_rows - 1) * gap;
    ph = header_h + scope_h + hint_h + list_h + bottom_h + ui_dp(38);
    if (ph > max_ph) ph = max_ph;
    if (ph < ui_dp(220)) ph = ui_dp(220);

    pg->chat_panel_rect = ui_rect_make(px, py, pw, ph);
    pg->btn_chat_close.rect = ui_rect_make(px + pw - pad14 - ui_dp(28),
                                           py + ui_dp(8), ui_dp(28), ui_dp(28));

    btn_w = (pw - pad14 * 2 - ui_dp(10)) / 2;
    pg->btn_chat_scope_global.rect = ui_rect_make(px + pad14, py + header_h + ui_dp(4),
                                                  btn_w, scope_h);
    pg->btn_chat_scope_farmers.rect = ui_rect_make(px + pad14 + btn_w + ui_dp(10),
                                                   py + header_h + ui_dp(4),
                                                   btn_w, scope_h);

    {
        int list_y = py + header_h + ui_dp(4) + scope_h + ui_dp(4) + hint_h + ui_dp(4);
        int list_bot = py + ph - ui_dp(10) - bottom_h - ui_dp(6);
        int lh = list_bot - list_y;
        if (lh < row_h) lh = row_h;
        pg->chat_list_rect = ui_rect_make(px + pad14, list_y, pw - pad14 * 2, lh);
        pg->chk_chat_display.rect = ui_rect_make(px + pad14,
                                                 py + ph - ui_dp(10) - bottom_h,
                                                 pw - pad14 * 2, bottom_h);
    }

    chat_list_metrics(pg, total_msgs, NULL, NULL, NULL, &max_sc);
    if (pg->chat_scroll > max_sc) pg->chat_scroll = max_sc;
    if (pg->chat_scroll < 0) pg->chat_scroll = 0;
}

static void clear_rematch_requests(PageGame* pg)
{
    int i;
    if (!pg) return;
    pg->rematch_order_n = 0;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        pg->seat_rematch_req[i] = 0;
        pg->seat_rematch_nick[i][0] = L'\0';
        pg->rematch_order[i] = -1;
    }
}

static void remove_rematch_request_seat(PageGame* pg, int seat)
{
    int i;
    int write_idx = 0;
    if (!pg || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    pg->seat_rematch_req[seat] = 0;
    pg->seat_rematch_nick[seat][0] = L'\0';
    for (i = 0; i < pg->rematch_order_n && i < DDZ_NUM_SEATS; ++i) {
        if (pg->rematch_order[i] != seat) {
            pg->rematch_order[write_idx++] = pg->rematch_order[i];
        }
    }
    pg->rematch_order_n = write_idx;
    for (i = write_idx; i < DDZ_NUM_SEATS; ++i) {
        pg->rematch_order[i] = -1;
    }
}

static void format_rematch_banner_text(const PageGame* pg, wchar_t* out, int cap)
{
    int i;
    int pos = 0;
    int listed = 0;

    if (!out || cap <= 0) return;
    out[0] = L'\0';
    if (!pg || pg->rematch_order_n <= 0) return;

    for (i = 0; i < pg->rematch_order_n && i < DDZ_NUM_SEATS; ++i) {
        int s = pg->rematch_order[i];
        const wchar_t* name;
        int w;
        if (s < 0 || s >= DDZ_NUM_SEATS || !pg->seat_rematch_req[s]) continue;
        name = pg->seat_rematch_nick[s][0]
             ? pg->seat_rematch_nick[s]
             : (pg->seat_names[s][0] ? pg->seat_names[s] : L"玩家");
        if (listed > 0) {
            if (pos + 2 >= cap) break;
            w = swprintf(out + pos, (size_t)(cap - pos), L"、");
            if (w > 0) pos += w;
            else break;
        }
        if (pos + 2 >= cap) break;
        w = swprintf(out + pos, (size_t)(cap - pos), L"%ls", name);
        if (w > 0) pos += w;
        else break;
        ++listed;
    }

    if (listed == 0) {
        out[0] = L'\0';
        return;
    }
    if (pos < cap) {
        int w = swprintf(out + pos, (size_t)(cap - pos), L" 发起再来一局申请");
        if (w < 0) out[cap - 1] = L'\0';
    } else {
        out[cap - 1] = L'\0';
    }
}

static void toggle_mute(PageGame* pg, AppState* app)
{
    if (!pg || !app) return;
    app->settings.muted = app->settings.muted ? 0 : 1;
    sound_apply_settings(app->settings.music_volume, app->settings.sfx_volume,
                         app->settings.muted);
    settings_store_save(&app->settings);
    show_toast(pg, app->settings.muted ? L"已静音：音效与背景音乐" : L"已开启音效与背景音乐");
}

static void reset_button_interaction(WidgetButton* b)
{
    if (!b) return;
    b->pressed = 0;
    widget_hover_reset(&b->hover);
}

static void reset_pause_button_states(PageGame* pg)
{
    if (!pg) return;
    reset_button_interaction(&pg->btn_pause_resume);
    reset_button_interaction(&pg->btn_pause_settings);
    reset_button_interaction(&pg->btn_pause_quit);
    reset_button_interaction(&pg->btn_confirm_cancel);
    reset_button_interaction(&pg->btn_confirm_quit);
}

static void reset_table_interaction_states(PageGame* pg)
{
    int i;
    if (!pg) return;
    reset_button_interaction(&pg->btn_pause);
    reset_button_interaction(&pg->btn_chat);
    reset_button_interaction(&pg->btn_chat_close);
    reset_button_interaction(&pg->btn_chat_scope_global);
    reset_button_interaction(&pg->btn_chat_scope_farmers);
    widget_hover_reset(&pg->chk_chat_display.hover);
    pg->chat_hover_idx = -1;
    reset_button_interaction(&pg->btn_sort);
    reset_button_interaction(&pg->btn_ready);
    reset_button_interaction(&pg->btn_fill_bots);
    reset_button_interaction(&pg->btn_again);
    reset_button_interaction(&pg->btn_back_menu);
    reset_button_interaction(&pg->btn_bid0);
    reset_button_interaction(&pg->btn_bid1);
    reset_button_interaction(&pg->btn_bid2);
    reset_button_interaction(&pg->btn_bid3);
    reset_button_interaction(&pg->btn_play);
    reset_button_interaction(&pg->btn_pass);
    reset_button_interaction(&pg->btn_hint);
    widget_hover_reset(&pg->avatar_left.hover);
    widget_hover_reset(&pg->avatar_right.hover);
    widget_hover_reset(&pg->avatar_self.hover);
    widget_hover_reset(&pg->banner_hover);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        widget_hover_reset(&pg->pass_hover[i]);
    }
}

static void open_pause_menu(PageGame* pg)
{
    if (!pg) return;
    pg->pause_menu_open = 1;
    pg->quit_confirm_open = 0;
    pg->chat_panel_open = 0;
    reset_table_interaction_states(pg);
    reset_pause_button_states(pg);
}

static void layout_pause_modals(PageGame* pg)
{
    int pw = ui_dp(420);
    int ph = ui_dp(408);
    int px;
    int py;
    int pad36 = ui_dp(36);
    int pad28 = ui_dp(28);
    int btn_h = ui_dp(46);
    int qw = ui_dp(380);
    int qh = ui_dp(204);
    int qx;
    int qy;
    int qbw;
    int qbh = ui_dp(44);

    if (!pg) return;
    if (pw > pg->gs.win_w - ui_dp(24)) pw = pg->gs.win_w - ui_dp(24);
    if (ph > pg->gs.win_h - ui_dp(20)) ph = pg->gs.win_h - ui_dp(20);
    px = (pg->gs.win_w - pw) / 2;
    py = (pg->gs.win_h - ph) / 2;
    pg->pause_panel_rect = ui_rect_make(px, py, pw, ph);
    pg->btn_pause_resume.rect = ui_rect_make(px + pad36, py + ui_dp(82), pw - pad36 * 2, btn_h);
    pg->btn_pause_settings.rect = ui_rect_make(px + pad36, py + ui_dp(142), pw - pad36 * 2, btn_h);
    pg->btn_pause_quit.rect = ui_rect_make(px + pad36, py + ui_dp(202), pw - pad36 * 2, btn_h);
    pg->pause_info_rect = ui_rect_make(px + pad28, py + ui_dp(278),
                                       pw - pad28 * 2, ph - ui_dp(298));

    if (qw > pg->gs.win_w - ui_dp(24)) qw = pg->gs.win_w - ui_dp(24);
    if (qh > pg->gs.win_h - ui_dp(20)) qh = pg->gs.win_h - ui_dp(20);
    qx = (pg->gs.win_w - qw) / 2;
    qy = (pg->gs.win_h - qh) / 2;
    qbw = (qw - pad28 * 2 - ui_dp(20)) / 2;
    pg->confirm_panel_rect = ui_rect_make(qx, qy, qw, qh);
    pg->btn_confirm_cancel.rect = ui_rect_make(qx + pad28, qy + qh - qbh - ui_dp(22), qbw, qbh);
    pg->btn_confirm_quit.rect = ui_rect_make(qx + pad28 + qbw + ui_dp(20),
                                             qy + qh - qbh - ui_dp(22), qbw, qbh);
}

static void reset_table_state(PageGame* pg)
{
    int i;
    pg->ready_sent = 0;
    pg->disconnected = 0;
    pg->round_over = 0;
    pg->btn_ready.enabled = 1;
    pg->btn_again.enabled = 1;
    pg->win_side = 0;
    pg->win_seat = -1;
    pg->has_landlord_cards = 0;
    pg->top_bid = 0;
    pg->turn_lead = 1;
    pg->last_play_seat = -1;
    memset(&pg->last_combo, 0, sizeof(pg->last_combo));
    memset(pg->landlord_cards, 0, sizeof(pg->landlord_cards));
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        pg->seat_occupied[i] = 0;
        pg->seat_avatar_synced[i] = 0;
        pg->seat_names[i][0] = L'\0';
        pg->seat_user_ids[i][0] = L'\0';
        pg->seat_action[i] = 0;
        pg->seat_played_n[i] = 0;
        pg->seat_bid_score[i] = 0;
        widget_hover_reset(&pg->pass_hover[i]);
    }
    pg->res_applied = 0;
    pg->res_warning_active = 0;
    pg->res_warning_count = 0;
    pg->res_warning_msg[0] = L'\0';
    avatar_gui_clear_all_seats();
    cancel_all_play_anims(pg);
    cancel_deal_anim(pg);
    pg->pending_deal_anim = 0;
    widget_hand_set_cards(&pg->hand, NULL, 0);
    widget_timer_stop(&pg->timer);
    widget_hover_reset(&pg->avatar_left.hover);
    widget_hover_reset(&pg->avatar_right.hover);
    widget_hover_reset(&pg->avatar_self.hover);
    widget_hover_reset(&pg->banner_hover);
    pg->pause_menu_open = 0;
    pg->quit_confirm_open = 0;
    pg->chat_panel_open = 0;
    pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
    pg->chat_hover_idx = -1;
    pg->chat_scroll = 0;
    clear_chat_bubbles(pg);
    pg->toast_msg[0] = L'\0';
    pg->toast_expire_tick = 0;
    clear_rematch_requests(pg);
    wcsncpy(pg->status_banner, L"正在连接牌桌...", 127);
    pg->status_banner[127] = L'\0';
}

static void refresh_seat_names(PageGame* pg, DdzClient* cli)
{
    int i;
    char buf[DDZ_NICK_LEN];
    if (!pg || !cli) return;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (ddz_client_nick(cli, i, buf, sizeof(buf)) > 0) {
            pg->seat_occupied[i] = 1;
            ui_utf8_to_wide(buf, pg->seat_names[i], DDZ_NICK_LEN);
        }
    }
}

static void refresh_seat_user_ids(PageGame* pg, const AppState* app)
{
    int i;
    int my_seat = -1;
    char ubuf[DDZ_USER_ID_LEN];
    if (!pg || !app || !app->client) return;
    my_seat = ddz_client_my_seat(app->client);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        ubuf[0] = '\0';
        if (ddz_client_seat_user_id(app->client, i, ubuf, (int)sizeof(ubuf)) > 0 &&
            ubuf[0] != '\0' && strcmp(ubuf, "-") != 0) {
            ui_utf8_to_wide(ubuf, pg->seat_user_ids[i], DDZ_USER_ID_LEN);
        } else if (i == my_seat && app->settings.user_id[0] != '\0') {
            ui_utf8_to_wide(app->settings.user_id, pg->seat_user_ids[i], DDZ_USER_ID_LEN);
        }
    }
}

static int count_empty_seats(const PageGame* pg)
{
    int i, empty = 0;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!pg->seat_occupied[i]) ++empty;
    }
    return empty;
}

static void layout_center_buttons(PageGame* pg)
{
    UiRect ar = pg->gs.center_action_rect;
    int cx = ar.x + ar.w / 2;
    int y = ar.y;
    int h = ui_dp(44);
    int w150 = ui_dp(150);
    int w180 = ui_dp(180);
    int g20 = ui_dp(20);
    int g30 = ui_dp(30);

    if (ar.h > 0 && h > ar.h) h = ar.h;

    /* Waiting buttons */
    widget_button_init(&pg->btn_ready, ui_rect_make(cx - w150 - g20, y, w150, h), L"准备开局", 1);
    widget_button_init(&pg->btn_fill_bots, ui_rect_make(cx + ui_dp(10), y, w180, h), L"机器人补位开局", 0);

    /* Over buttons */
    widget_button_init(&pg->btn_again, ui_rect_make(cx - w150 - g30 / 2, y, w150, h), L"再来一局", 1);
    widget_button_init(&pg->btn_back_menu, ui_rect_make(cx + g30 / 2, y, w150, h), L"返回主菜单", 0);

    pg->btn_ready.enabled = !pg->ready_sent;
    pg->btn_again.enabled = !pg->ready_sent;

    /* Bidding buttons (4 buttons) */
    {
        int bw = ui_dp(96);
        int gap = ui_dp(14);
        int sx = cx - (bw * 4 + gap * 3) / 2;
        widget_button_init(&pg->btn_bid0, ui_rect_make(sx, y, bw, h), L"不叫", 0);
        widget_button_init(&pg->btn_bid1, ui_rect_make(sx + (bw + gap) * 1, y, bw, h), L"1 分", 0);
        widget_button_init(&pg->btn_bid2, ui_rect_make(sx + (bw + gap) * 2, y, bw, h), L"2 分", 0);
        widget_button_init(&pg->btn_bid3, ui_rect_make(sx + (bw + gap) * 3, y, bw, h), L"3 分", 1);
    }

    /* Playing buttons (3 buttons) */
    {
        int bw = ui_dp(112);
        int gap = ui_dp(18);
        int sx = cx - (bw * 3 + gap * 2) / 2;
        widget_button_init(&pg->btn_pass, ui_rect_make(sx, y, bw, h), L"PASS", 0);
        widget_button_init(&pg->btn_hint, ui_rect_make(sx + (bw + gap) * 1, y, bw, h), L"提示", 0);
        widget_button_init(&pg->btn_play, ui_rect_make(sx + (bw + gap) * 2, y, bw, h), L"出牌", 1);
    }
}

void page_game_init(PageGame* pg, int win_w, int win_h)
{
    if (!pg) return;
    memset(pg, 0, sizeof(*pg));
    game_scaffold_layout(&pg->gs, win_w, win_h);
    widget_hand_init(&pg->hand, pg->gs.hand_rect);
    widget_avatar_init(&pg->avatar_left, pg->gs.left_avatar_rect, 0, 1);
    widget_avatar_init(&pg->avatar_right, pg->gs.right_avatar_rect, 0, 2);
    widget_avatar_init(&pg->avatar_self, pg->gs.self_avatar_rect, 1, 0);
    widget_timer_init(&pg->timer, pg->gs.timer_rect);

    widget_button_init(&pg->btn_pause, pg->gs.btn_pause_rect, L"暂停", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_chat, pg->gs.btn_chat_rect, L"短消息", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_chat_close, ui_rect_make(0, 0, 28, 28), L"×",
                       WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_chat_scope_global, ui_rect_make(0, 0, 140, 34), L"全局可见",
                       WIDGET_BTN_STYLE_PRIMARY);
    widget_button_init(&pg->btn_chat_scope_farmers, ui_rect_make(0, 0, 140, 34), L"仅农民可见",
                       WIDGET_BTN_STYLE_NEUTRAL);
    widget_checkbox_init(&pg->chk_chat_display, ui_rect_make(0, 0, 280, 32),
                         L"显示对局短消息", 1);
    widget_button_init(&pg->btn_sort, pg->gs.sort_btn_rect, L"一键理牌", WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_pause_resume, ui_rect_make(0, 0, 348, 46), L"继续游戏",
                       WIDGET_BTN_STYLE_PRIMARY);
    widget_button_init(&pg->btn_pause_settings, ui_rect_make(0, 0, 348, 46), L"打开设置",
                       WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_pause_quit, ui_rect_make(0, 0, 348, 46), L"退出游戏",
                       WIDGET_BTN_STYLE_DANGER);
    widget_button_init(&pg->btn_confirm_cancel, ui_rect_make(0, 0, 152, 44), L"取消",
                       WIDGET_BTN_STYLE_NEUTRAL);
    widget_button_init(&pg->btn_confirm_quit, ui_rect_make(0, 0, 152, 44), L"确认退出",
                       WIDGET_BTN_STYLE_DANGER);
    widget_button_init(&pg->btn_res_warning_close, ui_rect_make(0, 0, 24, 24), L"×",
                       WIDGET_BTN_STYLE_NEUTRAL);
    layout_center_buttons(pg);
    layout_pause_modals(pg);
    layout_res_warning_banner(pg);
    layout_chat_panel(pg, ddz_messages_count());
    reset_table_state(pg);
}

void page_game_layout(PageGame* pg, int win_w, int win_h)
{
    if (!pg) return;
    cancel_all_play_anims(pg);
    game_scaffold_layout(&pg->gs, win_w, win_h);
    widget_hand_set_area(&pg->hand, pg->gs.hand_rect);
    pg->avatar_left.rect = pg->gs.left_avatar_rect;
    pg->avatar_right.rect = pg->gs.right_avatar_rect;
    pg->avatar_self.rect = pg->gs.self_avatar_rect;
    pg->timer.rect = pg->gs.timer_rect;
    pg->btn_pause.rect = pg->gs.btn_pause_rect;
    pg->btn_chat.rect = pg->gs.btn_chat_rect;
    pg->btn_sort.rect = pg->gs.sort_btn_rect;
    layout_center_buttons(pg);
    layout_pause_modals(pg);
    layout_res_warning_banner(pg);
    layout_chat_panel(pg, ddz_messages_count());
}

static int start_local_server_and_connect(PageGame* pg, AppState* app, int bot_mask,
                                          int base_port, int try_fallback,
                                          int auto_ready, int is_hosting_lan,
                                          wchar_t* err_buf, int err_cap)
{
    DdzServerConfig cfg;
    int port = base_port;
    int tries = try_fallback ? 10 : 1;
    int use_packs = 0;
    int i;

    page_game_stop(pg, app);
    reset_table_state(pg);
    app->is_hosting_lan = is_hosting_lan ? 1 : 0;
    pg->auto_ready = auto_ready;

    if (app->is_hosting_lan) {
        use_packs = (app->settings.lan_use_res_packs && app->settings.res_pack_count > 0) ? 1 : 0;
    } else {
        use_packs = (app->settings.res_pack_count > 0) ? 1 : 0;
    }

    for (i = 0; i < tries; ++i) {
        memset(&cfg, 0, sizeof(cfg));
        cfg.port = port + i;
        cfg.bot_seats = bot_mask;
        cfg.first_bidder = -1;
        cfg.seed = 0;
        cfg.verbose = 0;
        if (use_packs) {
            int p;
            int n = app->settings.res_pack_count;
            if (n > DDZ_RES_MAX_PACKS) n = DDZ_RES_MAX_PACKS;
            cfg.res_policy = app->is_hosting_lan
                           ? ((app->settings.res_policy == DDZ_RES_POLICY_REQUIRED)
                                  ? DDZ_RES_POLICY_REQUIRED
                                  : DDZ_RES_POLICY_OPTIONAL)
                           : DDZ_RES_POLICY_OPTIONAL;
            for (p = 0; p < n; ++p) {
                if (app->settings.res_packs[p][0] != '\0') {
                    snprintf(cfg.res_dirs[cfg.res_dir_count],
                             sizeof(cfg.res_dirs[0]), "%s",
                             app->settings.res_packs[p]);
                    if (cfg.res_dir_count == 0) {
                        snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s",
                                 app->settings.res_packs[p]);
                    }
                    cfg.res_dir_count++;
                }
            }
        } else {
            cfg.res_policy = DDZ_RES_POLICY_NONE;
            cfg.res_dir[0] = '\0';
            cfg.res_dir_count = 0;
        }
        app->local_server = ddz_server_new(&cfg);
        if (app->local_server) {
            app->server_port = cfg.port;
            break;
        }
    }

    if (!app->local_server) {
        if (err_buf && err_cap > 0) {
            const char* srv_err = ddz_server_last_error();
            if (use_packs &&
                srv_err && srv_err[0] != '\0' &&
                strstr(srv_err, "bind") == NULL && strstr(srv_err, "listen") == NULL) {
                wchar_t werr[96];
                ui_utf8_to_wide(srv_err, werr, 96);
                swprintf(err_buf, err_cap, L"资源包加载失败: %ls",
                         werr[0] ? werr : L"请检查设置中的资源包目录");
            } else {
                swprintf(err_buf, err_cap, L"本地服务端启动失败 (端口 %d 被占用)", base_port);
            }
        }
        app->is_hosting_lan = 0;
        return 0;
    }

    if (ddz_server_start_async(app->local_server) != 0) {
        if (err_buf && err_cap > 0) {
            wcsncpy(err_buf, L"无法启动服务端线程", err_cap - 1);
            err_buf[err_cap - 1] = L'\0';
        }
        page_game_stop(pg, app);
        return 0;
    }

    Sleep(30);

    app->client = ddz_client_new();
    if (app->client) {
        ddz_client_set_user_id(app->client, app->settings.user_id);
        ddz_client_set_avatar_b64(app->client, avatar_gui_local_b64());
    }
    if (!app->client ||
        ddz_client_connect(app->client, "127.0.0.1", app->server_port, app->lan.nick) != 0) {
        if (err_buf && err_cap > 0) {
            wcsncpy(err_buf, L"连接本地服务端失败", err_cap - 1);
            err_buf[err_cap - 1] = L'\0';
        }
        page_game_stop(pg, app);
        return 0;
    }

    net_init();
    net_local_ip(pg->host_ip_display, sizeof(pg->host_ip_display));
    net_shutdown();

    widget_hand_set_anim_enabled(&pg->hand, app->settings.anim_enabled);
    if (app->is_hosting_lan &&
        app->settings.lan_use_res_packs &&
        app->settings.res_pack_count <= 0) {
        show_toast(pg, L"未加载资源包，已以标准模式创建房间");
    }
    return 1;
}

int page_game_start_single(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap)
{
    return start_local_server_and_connect(pg, app, 6, 19527, 1, 1, 0, err_buf, err_cap);
}

int page_game_start_host(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap)
{
    int mask = 0;
    if (app->lan.host_bot_count == 1) mask = 4;      /* Seat 2 is bot */
    else if (app->lan.host_bot_count >= 2) mask = 6; /* Seats 1, 2 are bots */
    return start_local_server_and_connect(pg, app, mask, app->lan.port, 0, 0, 1, err_buf, err_cap);
}

static void format_connect_error_zh(const char* ip, int port, const char* raw_err,
                                    wchar_t* out, int cap)
{
    wchar_t wip[64];
    const char* raw = raw_err ? raw_err : "";
    if (!out || cap <= 0) return;

    ui_utf8_to_wide(ip ? ip : "", wip, 64);
    if (strstr(raw, "RES_REQUIRED") != NULL || strstr(raw, "required resource") != NULL) {
        wcsncpy(out, L"服务器强制要求下载资源，加载失败无法加入", (size_t)(cap - 1));
        out[cap - 1] = L'\0';
    } else if (strstr(raw, "stall") != NULL) {
        swprintf(out, cap, L"资源下载超时停滞 (%ls:%d)，已中止连接",
                 wip[0] ? wip : L"", port);
    } else if (strstr(raw, "timeout") != NULL || strstr(raw, "wsa=10060") != NULL) {
        swprintf(out, cap, L"连接 %ls:%d 超时（服务器离线或不可达）",
                 wip[0] ? wip : L"", port);
    } else if (strstr(raw, "wsa=10061") != NULL) {
        swprintf(out, cap, L"连接 %ls:%d 被拒绝（服务器未启动）",
                 wip[0] ? wip : L"", port);
    } else if (strstr(raw, "wsa=10051") != NULL || strstr(raw, "wsa=10065") != NULL) {
        swprintf(out, cap, L"无法访问 %ls:%d（网络或主机不可达）",
                 wip[0] ? wip : L"", port);
    } else if (strstr(raw, "getaddrinfo") != NULL) {
        swprintf(out, cap, L"无法解析主机地址: %ls",
                 wip[0] ? wip : L"");
    } else {
        wchar_t werr[96];
        ui_utf8_to_wide(raw, werr, 96);
        swprintf(out, cap, L"连接 %ls:%d 失败: %ls",
                 wip[0] ? wip : L"", port, werr[0] ? werr : L"未知错误");
    }
}

int page_game_start_join(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap)
{
    page_game_stop(pg, app);
    reset_table_state(pg);
    app->is_hosting_lan = 0;
    app->server_port = app->lan.port;
    pg->auto_ready = 0;
    strncpy(pg->host_ip_display, app->lan.host_ip, sizeof(pg->host_ip_display) - 1);
    pg->host_ip_display[sizeof(pg->host_ip_display) - 1] = '\0';

    app->client = ddz_client_new();
    if (!app->client) {
        if (err_buf && err_cap > 0) {
            wcsncpy(err_buf, L"创建客户端失败", err_cap - 1);
            err_buf[err_cap - 1] = L'\0';
        }
        return 0;
    }

    ddz_client_set_user_id(app->client, app->settings.user_id);
    ddz_client_set_avatar_b64(app->client, avatar_gui_local_b64());

    if (ddz_client_connect_async(app->client, app->lan.host_ip, app->lan.port,
                                 app->lan.nick, DDZ_CONNECT_TIMEOUT_MS) != 0) {
        format_connect_error_zh(app->lan.host_ip, app->lan.port,
                                ddz_client_last_error(app->client),
                                err_buf, err_cap);
        page_game_stop(pg, app);
        return 0;
    }

    pg->join_in_progress = 1;
    pg->join_start_tick = GetTickCount();
    pg->join_timeout_ms = DDZ_CONNECT_TIMEOUT_MS;
    widget_hand_set_anim_enabled(&pg->hand, app->settings.anim_enabled);
    return 1;
}

static void handle_ddz_event(PageGame* pg, AppState* app, const DdzEvent* e);

JoinPollResult page_game_poll_join(PageGame* pg, AppState* app, wchar_t* err_buf, int err_cap)
{
    DdzEvent ev[16];
    int n, i;
    int got_connected = 0;

    if (!pg || !app || !app->client) {
        if (err_buf && err_cap > 0) {
            wcsncpy(err_buf, L"连接已取消", err_cap - 1);
            err_buf[err_cap - 1] = L'\0';
        }
        if (pg) pg->join_in_progress = 0;
        return JOIN_POLL_FAILED;
    }

    n = ddz_client_poll(app->client, ev, 16);
    if (n < 0) {
        format_connect_error_zh(app->lan.host_ip, app->lan.port,
                                ddz_client_last_error(app->client),
                                err_buf, err_cap);
        sound_play(SND_ERROR);
        page_game_stop(pg, app);
        return JOIN_POLL_FAILED;
    }

    for (i = 0; i < n; ++i) {
        if (!got_connected) {
            if (ev[i].type == DDZ_EV_ERROR) {
                if (err_buf && err_cap > 0) {
                    wchar_t wip[64];
                    ui_utf8_to_wide(app->lan.host_ip, wip, 64);
                    swprintf(err_buf, err_cap, L"加入 %ls:%d 失败: %ls",
                             wip[0] ? wip : L"", app->lan.port,
                             err_code_to_zh(ev[i].value));
                }
                sound_play(SND_ERROR);
                page_game_stop(pg, app);
                return JOIN_POLL_FAILED;
            }
            if (ev[i].type == DDZ_EV_DISCONNECTED) {
                const char* raw = ev[i].text[0]
                                ? ev[i].text
                                : ddz_client_last_error(app->client);
                format_connect_error_zh(app->lan.host_ip, app->lan.port,
                                        raw, err_buf, err_cap);
                sound_play(SND_ERROR);
                page_game_stop(pg, app);
                return JOIN_POLL_FAILED;
            }
        }
        handle_ddz_event(pg, app, &ev[i]);
        if (ev[i].type == DDZ_EV_CONNECTED) {
            got_connected = 1;
        }
    }

    if (got_connected) {
        pg->join_in_progress = 0;
        if (!pg->res_applied) {
            int allow_fallback = (!app->is_hosting_lan && app->local_server == NULL &&
                                  app->settings.lan_use_res_packs) ? 1 : 0;
            res_gui_apply_session(app->client, &app->settings, allow_fallback);
            pg->res_applied = 1;
        }
        layout_chat_panel(pg, active_msg_count(app));
        populate_res_warning_banner(pg, app->client);
        return JOIN_POLL_SUCCESS;
    }

    {
        DdzResProgress rp;
        int res_active = 0;
        memset(&rp, 0, sizeof(rp));
        if (ddz_client_res_progress(app->client, &rp) == 0) {
            if (rp.stage == DDZ_RES_STAGE_MANIFEST ||
                rp.stage == DDZ_RES_STAGE_DOWNLOADING ||
                rp.stage == DDZ_RES_STAGE_VERIFYING) {
                res_active = 1;
            }
        }
        if (res_active) {
            /* Do not abort on fixed 5s join timeout while resource download/verify is active;
               client.cpp enforces DDZ_RES_STALL_TIMEOUT_MS (15s). */
            pg->join_start_tick = GetTickCount();
        } else if (!ddz_client_connecting(app->client) &&
                   (int)(GetTickCount() - pg->join_start_tick) >= pg->join_timeout_ms + 1500) {
            if (err_buf && err_cap > 0) {
                wchar_t wip[64];
                ui_utf8_to_wide(app->lan.host_ip, wip, 64);
                swprintf(err_buf, err_cap, L"连接 %ls:%d 超时（服务器无响应）",
                         wip[0] ? wip : L"", app->lan.port);
            }
            sound_play(SND_ERROR);
            page_game_stop(pg, app);
            return JOIN_POLL_FAILED;
        }
    }

    return JOIN_POLL_PENDING;
}

void page_game_stop(PageGame* pg, AppState* app)
{
    if (app) {
        if (app->client) {
            ddz_client_free(app->client);
            app->client = NULL;
        }
        if (app->local_server) {
            ddz_server_stop(app->local_server);
            ddz_server_free(app->local_server);
            app->local_server = NULL;
        }
        app->is_hosting_lan = 0;
    }
    if (pg) {
        int i;
        pg->join_in_progress = 0;
        pg->pause_menu_open = 0;
        pg->quit_confirm_open = 0;
        pg->chat_panel_open = 0;
        pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        pg->chat_hover_idx = -1;
        pg->chat_scroll = 0;
        pg->res_applied = 0;
        pg->res_warning_active = 0;
        pg->res_warning_count = 0;
        pg->res_warning_msg[0] = L'\0';
        clear_chat_bubbles(pg);
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        widget_timer_stop(&pg->timer);
        clear_rematch_requests(pg);
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            pg->seat_avatar_synced[i] = 0;
            pg->seat_user_ids[i][0] = L'\0';
        }
    }
    avatar_gui_clear_all_seats();
    if (app && app->running) {
        res_gui_apply_local_packs(&app->settings);
    } else {
        res_gui_reset_defaults();
    }
}

void page_game_on_return_from_settings(PageGame* pg)
{
    if (!pg) return;
    pg->pause_menu_open = 0;
    pg->quit_confirm_open = 0;
    pg->chat_panel_open = 0;
    reset_pause_button_states(pg);
    reset_table_interaction_states(pg);
}

static void handle_ddz_event(PageGame* pg, AppState* app, const DdzEvent* e)
{
    int i;
    switch (e->type) {
    case DDZ_EV_CONNECTED:
        sound_play(SND_TURN);
        refresh_seat_names(pg, app->client);
        refresh_seat_user_ids(pg, app);
        if (!pg->res_applied) {
            int allow_fallback = (!app->is_hosting_lan && app->local_server == NULL &&
                                  app->settings.lan_use_res_packs) ? 1 : 0;
            res_gui_apply_session(app->client, &app->settings, allow_fallback);
            pg->res_applied = 1;
            layout_chat_panel(pg, active_msg_count(app));
            populate_res_warning_banner(pg, app->client);
        }
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            if (ddz_client_seat_has_avatar(app->client, i)) {
                avatar_gui_sync_seat_from_client(i, app->client);
                pg->seat_avatar_synced[i] = 1;
            }
        }
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_occupied[e->seat] = 1;
        }
        if (pg->auto_ready) {
            if (ddz_client_ready(app->client) == 0) {
                pg->ready_sent = 1;
                pg->btn_ready.enabled = 0;
                wcsncpy(pg->status_banner, L"已入座并准备，正在开局...", 127);
                pg->status_banner[127] = L'\0';
            } else {
                pg->ready_sent = 0;
                pg->btn_ready.enabled = 1;
                wcsncpy(pg->status_banner, L"已入座，请点击准备开局", 127);
                pg->status_banner[127] = L'\0';
            }
        } else {
            wcsncpy(pg->status_banner, L"已加入房间，请点击准备开局", 127);
            pg->status_banner[127] = L'\0';
        }
        break;

    case DDZ_EV_SEAT:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_occupied[e->seat] = 1;
            ui_utf8_to_wide(e->text, pg->seat_names[e->seat], DDZ_NICK_LEN);
        }
        break;

    case DDZ_EV_SEAT_LEAVE:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_occupied[e->seat] = 0;
            pg->seat_avatar_synced[e->seat] = 0;
            pg->seat_names[e->seat][0] = L'\0';
            pg->seat_user_ids[e->seat][0] = L'\0';
            pg->seat_chat[e->seat].active = 0;
            avatar_gui_clear_seat(e->seat);
            remove_rematch_request_seat(pg, e->seat);
        }
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        show_toast(pg, L"有玩家离开了房间");
        break;

    case DDZ_EV_START:
        clear_rematch_requests(pg);
        clear_chat_bubbles(pg);
        pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        pg->round_over = 0;
        pg->ready_sent = 0;
        pg->btn_ready.enabled = 1;
        pg->btn_again.enabled = 1;
        pg->has_landlord_cards = 0;
        pg->top_bid = 0;
        pg->turn_lead = 1;
        pg->last_play_seat = -1;
        memset(&pg->last_combo, 0, sizeof(pg->last_combo));
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            pg->seat_action[i] = 0;
            pg->seat_played_n[i] = 0;
            pg->seat_bid_score[i] = 0;
            widget_hover_reset(&pg->pass_hover[i]);
        }
        cancel_all_play_anims(pg);
        cancel_deal_anim(pg);
        widget_hand_set_cards(&pg->hand, NULL, 0);
        if (app->settings.anim_enabled) {
            pg->pending_deal_anim = 1;
        } else {
            pg->pending_deal_anim = 0;
            sound_play(SND_DEAL);
        }
        refresh_seat_names(pg, app->client);
        wcsncpy(pg->status_banner, L"牌局开始，进入叫地主阶段", 127);
        break;

    case DDZ_EV_HAND:
        widget_hand_set_cards(&pg->hand, e->cards, e->ncards);
        if (pg->pending_deal_anim) {
            pg->pending_deal_anim = 0;
            if (pg->hand.count > 0 && app->settings.anim_enabled) {
                start_deal_anim(pg, app);
            }
        } else if (pg->deal_anim.active) {
            cancel_deal_anim(pg);
        }
        break;

    case DDZ_EV_BID_TURN:
        pg->top_bid = e->value;
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_action[e->seat] = 0;
            widget_hover_reset(&pg->pass_hover[e->seat]);
        }
        if (pg->pending_deal_anim || pg->deal_anim.active) {
            pg->deal_anim.deferred_bid_turn = 1;
        } else {
            widget_timer_start(&pg->timer, DDZ_BID_TIMEOUT_SEC);
        }
        if (e->seat == ddz_client_my_seat(app->client)) {
            if (!pg->pending_deal_anim && !pg->deal_anim.active) {
                sound_play(SND_TURN);
            }
            wcsncpy(pg->status_banner, L"轮到你叫地主", 127);
        } else if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            swprintf(pg->status_banner, 128, L"等待 %ls 叫分...",
                     pg->seat_names[e->seat][0] ? pg->seat_names[e->seat] : L"玩家");
        }
        break;

    case DDZ_EV_BID_DONE:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_action[e->seat] = 3;
            pg->seat_bid_score[e->seat] = e->value;
            widget_hover_reset(&pg->pass_hover[e->seat]);
        }
        cancel_seat_play_anim(pg, e->seat);
        sound_play(SND_BID);
        break;

    case DDZ_EV_LANDLORD:
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        sound_play(SND_LANDLORD);
        pg->has_landlord_cards = 1;
        for (i = 0; i < 3; ++i) {
            pg->landlord_cards[i] = e->cards[i];
        }
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            pg->seat_action[i] = 0;
            pg->seat_played_n[i] = 0;
            widget_hover_reset(&pg->pass_hover[i]);
        }
        cancel_all_play_anims(pg);
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            swprintf(pg->status_banner, 128, L"%ls 成为地主 (底分 %d)",
                     pg->seat_names[e->seat][0] ? pg->seat_names[e->seat] : L"玩家",
                     e->value);
        }
        break;

    case DDZ_EV_REDEAL:
        pg->has_landlord_cards = 0;
        pg->top_bid = 0;
        clear_chat_bubbles(pg);
        pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            pg->seat_action[i] = 0;
            pg->seat_played_n[i] = 0;
            pg->seat_bid_score[i] = 0;
            widget_hover_reset(&pg->pass_hover[i]);
        }
        cancel_all_play_anims(pg);
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        widget_hand_set_cards(&pg->hand, NULL, 0);
        show_toast(pg, L"三家都不叫地主，重新发牌！");
        break;

    case DDZ_EV_TURN:
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        pg->turn_lead = e->lead;
        pg->last_play_seat = e->last_seat;
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_action[e->seat] = 0;
            pg->seat_played_n[e->seat] = 0;
            widget_hover_reset(&pg->pass_hover[e->seat]);
        }
        if (!e->lead) {
            pg->last_combo.type = e->last_type;
            pg->last_combo.main = e->last_main;
            pg->last_combo.len  = e->last_len;
        } else {
            memset(&pg->last_combo, 0, sizeof(pg->last_combo));
        }
        widget_timer_start(&pg->timer, DDZ_PLAY_TIMEOUT_SEC);
        if (e->seat == ddz_client_my_seat(app->client)) {
            sound_play(SND_TURN);
            wcsncpy(pg->status_banner,
                    e->lead ? L"轮到你首出，请选择要出的牌" : L"轮到你出牌，请选择压牌或 PASS",
                    127);
        } else if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            swprintf(pg->status_banner, 128, L"等待 %ls 出牌...",
                     pg->seat_names[e->seat][0] ? pg->seat_names[e->seat] : L"玩家");
        }
        break;

    case DDZ_EV_PLAYED:
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        start_seat_play_anim(pg, app, e->seat, e->cards, e->ncards, e->value);
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_action[e->seat] = 1;
            pg->seat_played_n[e->seat] = e->ncards;
            widget_hover_reset(&pg->pass_hover[e->seat]);
            for (i = 0; i < e->ncards && i < DDZ_MAX_HAND; ++i) {
                pg->seat_played[e->seat][i] = e->cards[i];
            }
        }
        if (e->seat == ddz_client_my_seat(app->client)) {
            widget_hand_clear_selection(&pg->hand);
        }
        if (e->value == DDZ_COMBO_BOMB)        sound_play(SND_BOMB);
        else if (e->value == DDZ_COMBO_ROCKET) sound_play(SND_ROCKET);
        else                                   sound_play(SND_PLAY);
        break;

    case DDZ_EV_PASSED:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            pg->seat_action[e->seat] = 2;
            pg->seat_played_n[e->seat] = 0;
            widget_hover_reset(&pg->pass_hover[e->seat]);
        }
        cancel_seat_play_anim(pg, e->seat);
        sound_play(SND_PASS);
        break;

    case DDZ_EV_MULT:
        show_toast(pg, L"炸弹/王炸！全场倍数翻倍！");
        break;

    case DDZ_EV_OVER:
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        clear_rematch_requests(pg);
        pg->round_over = 1;
        pg->ready_sent = 0;
        pg->btn_again.enabled = 1;
        pg->win_side = e->value;
        pg->win_seat = e->seat;
        widget_timer_stop(&pg->timer);
        {
            int my_seat = ddz_client_my_seat(app->client);
            int ll = ddz_client_landlord(app->client);
            int i_am_ll = (my_seat >= 0 && my_seat == ll);
            int i_won = (e->value == DDZ_SIDE_LANDLORD) ? i_am_ll : !i_am_ll;
            swprintf(pg->status_banner, 128, L"本局结束: %ls胜利！(%ls)",
                     (e->value == DDZ_SIDE_LANDLORD) ? L"地主" : L"农民",
                     i_won ? L"你赢了" : L"本局惜败");
            sound_play(i_won ? SND_WIN : SND_LOSE);
        }
        break;

    case DDZ_EV_ERROR:
        sound_play(SND_ERROR);
        show_toast(pg, err_code_to_zh(e->value));
        if (pg->ready_sent &&
            (pg->round_over ||
             (app->client && ddz_client_phase(app->client) == DDZ_PHASE_WAITING))) {
            pg->ready_sent = 0;
            pg->btn_again.enabled = 1;
            pg->btn_ready.enabled = 1;
            wcsncpy(pg->status_banner,
                    pg->round_over ? L"准备失败，请重试再来一局" : L"准备失败，请重试准备开局",
                    127);
            pg->status_banner[127] = L'\0';
        }
        break;

    case DDZ_EV_DISCONNECTED:
        sound_play(SND_ERROR);
        cancel_deal_anim(pg);
        pg->pending_deal_anim = 0;
        clear_rematch_requests(pg);
        clear_chat_bubbles(pg);
        pg->chat_panel_open = 0;
        pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        pg->disconnected = 1;
        widget_timer_stop(&pg->timer);
        wcsncpy(pg->status_banner, L"连接已断开，请返回主菜单", 127);
        show_toast(pg, L"与服务器断开连接");
        break;

    case DDZ_EV_REMATCH_REQ:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            int my_seat = app->client ? ddz_client_my_seat(app->client) : -1;
            if (e->seat != my_seat) {
                wchar_t wname[DDZ_NICK_LEN];
                wname[0] = L'\0';
                if (e->text[0] != '\0') {
                    ui_utf8_to_wide(e->text, wname, DDZ_NICK_LEN);
                    if (pg->seat_names[e->seat][0] == L'\0') {
                        wcsncpy(pg->seat_names[e->seat], wname, DDZ_NICK_LEN - 1);
                        pg->seat_names[e->seat][DDZ_NICK_LEN - 1] = L'\0';
                    }
                }
                if (wname[0] == L'\0') {
                    if (pg->seat_names[e->seat][0] != L'\0') {
                        wcsncpy(wname, pg->seat_names[e->seat], DDZ_NICK_LEN - 1);
                        wname[DDZ_NICK_LEN - 1] = L'\0';
                    } else {
                        wcsncpy(wname, L"玩家", DDZ_NICK_LEN - 1);
                        wname[DDZ_NICK_LEN - 1] = L'\0';
                    }
                }
                if (!pg->seat_rematch_req[e->seat]) {
                    pg->seat_rematch_req[e->seat] = 1;
                    wcsncpy(pg->seat_rematch_nick[e->seat], wname, DDZ_NICK_LEN - 1);
                    pg->seat_rematch_nick[e->seat][DDZ_NICK_LEN - 1] = L'\0';
                    if (pg->rematch_order_n < DDZ_NUM_SEATS) {
                        pg->rematch_order[pg->rematch_order_n++] = e->seat;
                    }
                }
                sound_play(SND_TURN);
            }
        }
        break;

    case DDZ_EV_AVATAR:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            avatar_gui_sync_seat_from_client(e->seat, app->client);
            pg->seat_avatar_synced[e->seat] = 1;
        }
        break;

    case DDZ_EV_MSG:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS &&
            app->settings.show_quick_messages) {
            char utf8[DDZ_MSG_TEXT_CAP];
            SeatChatBubble* sb = &pg->seat_chat[e->seat];
            utf8[0] = '\0';
            active_msg_text(app, e->value, utf8, (int)sizeof(utf8));
            sb->active = 1;
            sb->msg_id = e->value;
            sb->scope = e->scope;
            if (utf8[0] != '\0') {
                ui_utf8_to_wide(utf8, sb->text, 128);
            } else {
                swprintf(sb->text, 128, L"[消息 #%d]", e->value);
            }
            sb->expire_tick = GetTickCount() + 4500u;
            sound_play(SND_SELECT);
        }
        break;

    case DDZ_EV_RES_PROGRESS:
        break;

    case DDZ_EV_RES_WARNING:
        populate_res_warning_banner(pg, app->client);
        break;

    case DDZ_EV_RES_READY: {
        int allow_fallback = (!app->is_hosting_lan && app->local_server == NULL &&
                              app->settings.lan_use_res_packs) ? 1 : 0;
        res_gui_apply_session(app->client, &app->settings, allow_fallback);
        pg->res_applied = 1;
        layout_chat_panel(pg, active_msg_count(app));
        populate_res_warning_banner(pg, app->client);
        break;
    }

    case DDZ_EV_PROFILE:
        if (e->seat >= 0 && e->seat < DDZ_NUM_SEATS) {
            char ubuf[DDZ_USER_ID_LEN];
            ubuf[0] = '\0';
            if (app->client &&
                ddz_client_seat_user_id(app->client, e->seat, ubuf, (int)sizeof(ubuf)) > 0) {
                if (strcmp(ubuf, "-") == 0) {
                    pg->seat_user_ids[e->seat][0] = L'\0';
                } else {
                    ui_utf8_to_wide(ubuf, pg->seat_user_ids[e->seat], DDZ_USER_ID_LEN);
                }
            } else if (e->text[0] != '\0' && strcmp(e->text, "-") != 0) {
                ui_utf8_to_wide(e->text, pg->seat_user_ids[e->seat], DDZ_USER_ID_LEN);
            } else {
                pg->seat_user_ids[e->seat][0] = L'\0';
            }
        }
        break;

    default:
        break;
    }
}

void page_game_update(PageGame* pg, AppState* app)
{
    DdzEvent ev[16];
    int n, i;

    if (!pg || !app) return;

    widget_timer_tick(&pg->timer);
    widget_hand_set_anim_enabled(&pg->hand, app->settings.anim_enabled);
    widget_hand_tick(&pg->hand);
    tick_play_anims(pg, app);
    tick_deal_anim(pg, app);

    if (pg->toast_msg[0] != L'\0' && GetTickCount() >= pg->toast_expire_tick) {
        pg->toast_msg[0] = L'\0';
    }

    {
        DWORD now_tick = GetTickCount();
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            if (pg->seat_chat[i].active) {
                if (!app->settings.show_quick_messages ||
                    (int)(now_tick - pg->seat_chat[i].expire_tick) >= 0) {
                    pg->seat_chat[i].active = 0;
                }
            }
        }
    }

    if (!app->client) return;

    n = ddz_client_poll(app->client, ev, 16);
    if (n < 0) {
        if (!pg->disconnected) {
            pg->disconnected = 1;
            widget_timer_stop(&pg->timer);
            wcsncpy(pg->status_banner, L"连接已失效，请返回主菜单", 127);
        }
        return;
    }

    for (i = 0; i < n; ++i) {
        handle_ddz_event(pg, app, &ev[i]);
    }
}

static int try_send_ready(PageGame* pg, DdzClient* cli, const wchar_t* banner_msg)
{
    if (!pg || !cli) return 0;
    if (ddz_client_ready(cli) == 0) {
        pg->ready_sent = 1;
        pg->btn_ready.enabled = 0;
        pg->btn_again.enabled = 0;
        if (banner_msg) {
            wcsncpy(pg->status_banner, banner_msg, 127);
            pg->status_banner[127] = L'\0';
        }
        return 1;
    }
    sound_play(SND_ERROR);
    show_toast(pg, L"发送准备请求失败，请重试");
    return 0;
}

GameAction page_game_handle(PageGame* pg, AppState* app, const ExMessage* msg)
{
    int phase;
    int turn;
    int my_seat;

    if (!pg || !app || !msg) return GAME_ACT_NONE;

    if (msg->message == WM_KEYDOWN && msg->vkcode == VK_ESCAPE) {
        if (pg->quit_confirm_open) {
            sound_play(SND_CLICK);
            pg->quit_confirm_open = 0;
            reset_pause_button_states(pg);
        } else if (pg->pause_menu_open) {
            sound_play(SND_RESUME);
            pg->pause_menu_open = 0;
            reset_pause_button_states(pg);
        } else if (pg->chat_panel_open) {
            sound_play(SND_CLICK);
            pg->chat_panel_open = 0;
            pg->chat_hover_idx = -1;
        } else {
            sound_play(SND_PAUSE);
            open_pause_menu(pg);
        }
        return GAME_ACT_NONE;
    }

    if (pg->pause_menu_open) {
        if (pg->quit_confirm_open) {
            if (widget_button_handle(&pg->btn_confirm_cancel, msg)) {
                sound_play(SND_CLICK);
                pg->quit_confirm_open = 0;
                reset_pause_button_states(pg);
            } else if (widget_button_handle(&pg->btn_confirm_quit, msg)) {
                sound_play(SND_CLICK);
                pg->pause_menu_open = 0;
                pg->quit_confirm_open = 0;
                reset_pause_button_states(pg);
                page_game_stop(pg, app);
                return GAME_ACT_BACK_MENU;
            }
            return GAME_ACT_NONE;
        }

        if (widget_button_handle(&pg->btn_pause_resume, msg)) {
            sound_play(SND_RESUME);
            pg->pause_menu_open = 0;
            reset_pause_button_states(pg);
        } else if (widget_button_handle(&pg->btn_pause_settings, msg)) {
            sound_play(SND_CLICK);
            reset_pause_button_states(pg);
            return GAME_ACT_OPEN_SETTINGS;
        } else if (widget_button_handle(&pg->btn_pause_quit, msg)) {
            sound_play(SND_CLICK);
            pg->quit_confirm_open = 1;
            reset_pause_button_states(pg);
        }
        return GAME_ACT_NONE;
    }

    /* 游戏内按 M 快速静音/恢复，按 C 打开/关闭短消息面板 */
    if (msg->message == WM_KEYDOWN && (msg->vkcode == 'M' || msg->vkcode == 'm')) {
        toggle_mute(pg, app);
        return GAME_ACT_NONE;
    }
    if (msg->message == WM_KEYDOWN && (msg->vkcode == 'C' || msg->vkcode == 'c')) {
        sound_play(SND_CLICK);
        pg->chat_panel_open = pg->chat_panel_open ? 0 : 1;
        pg->chat_hover_idx = -1;
        pg->chat_scroll = 0;
        if (pg->chat_panel_open) {
            layout_chat_panel(pg, active_msg_count(app));
        }
        pg->chk_chat_display.checked = app->settings.show_quick_messages ? 1 : 0;
        if (!can_use_farmer_scope(app)) {
            pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        }
        return GAME_ACT_NONE;
    }
    if (widget_button_handle(&pg->btn_pause, msg)) {
        sound_play(SND_PAUSE);
        open_pause_menu(pg);
        return GAME_ACT_NONE;
    }
    if (widget_button_handle(&pg->btn_chat, msg)) {
        sound_play(SND_CLICK);
        pg->chat_panel_open = pg->chat_panel_open ? 0 : 1;
        pg->chat_hover_idx = -1;
        pg->chat_scroll = 0;
        if (pg->chat_panel_open) {
            layout_chat_panel(pg, active_msg_count(app));
        }
        pg->chk_chat_display.checked = app->settings.show_quick_messages ? 1 : 0;
        if (!can_use_farmer_scope(app)) {
            pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        }
        return GAME_ACT_NONE;
    }

    if (pg->res_warning_active &&
        widget_button_handle(&pg->btn_res_warning_close, msg)) {
        sound_play(SND_CLICK);
        pg->res_warning_active = 0;
        return GAME_ACT_NONE;
    }

    if (pg->chat_panel_open) {
        int farmer_ok = can_use_farmer_scope(app);
        int row_h = 0, gap = 0, vis_rows = 0, max_scroll = 0;
        int total_msgs = active_msg_count(app);
        int cur_phase = app->client ? ddz_client_phase(app->client) : DDZ_PHASE_WAITING;

        pg->chk_chat_display.checked = app->settings.show_quick_messages ? 1 : 0;
        pg->btn_chat_scope_farmers.enabled = farmer_ok;
        if (!farmer_ok) {
            pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
        }
        widget_button_set_style(&pg->btn_chat_scope_global,
            (pg->chat_scope == DDZ_MSG_SCOPE_GLOBAL) ? WIDGET_BTN_STYLE_PRIMARY : WIDGET_BTN_STYLE_NEUTRAL);
        widget_button_set_style(&pg->btn_chat_scope_farmers,
            (pg->chat_scope == DDZ_MSG_SCOPE_FARMERS) ? WIDGET_BTN_STYLE_PRIMARY : WIDGET_BTN_STYLE_NEUTRAL);

        if (widget_button_handle(&pg->btn_chat_close, msg)) {
            sound_play(SND_CLICK);
            pg->chat_panel_open = 0;
            pg->chat_hover_idx = -1;
            return GAME_ACT_NONE;
        }
        if (widget_button_handle(&pg->btn_chat_scope_global, msg)) {
            sound_play(SND_CLICK);
            pg->chat_scope = DDZ_MSG_SCOPE_GLOBAL;
            return GAME_ACT_NONE;
        }
        if (widget_button_handle(&pg->btn_chat_scope_farmers, msg)) {
            if (farmer_ok) {
                sound_play(SND_CLICK);
                pg->chat_scope = DDZ_MSG_SCOPE_FARMERS;
            } else {
                sound_play(SND_ERROR);
            }
            return GAME_ACT_NONE;
        }
        if (widget_checkbox_handle(&pg->chk_chat_display, msg)) {
            app->settings.show_quick_messages = pg->chk_chat_display.checked ? 1 : 0;
            sound_play(SND_CLICK);
            settings_store_save(&app->settings);
            if (!app->settings.show_quick_messages) {
                clear_chat_bubbles(pg);
            }
            show_toast(pg, app->settings.show_quick_messages
                           ? L"已开启对局短消息显示"
                           : L"已关闭对局短消息显示");
            return GAME_ACT_NONE;
        }

        chat_list_metrics(pg, total_msgs, &row_h, &gap, &vis_rows, &max_scroll);
        if (pg->chat_scroll > max_scroll) pg->chat_scroll = max_scroll;
        if (pg->chat_scroll < 0) pg->chat_scroll = 0;

        if (msg->message == WM_MOUSEWHEEL &&
            ui_rect_contains(&pg->chat_panel_rect, msg->x, msg->y)) {
            if (msg->wheel > 0) --pg->chat_scroll;
            else if (msg->wheel < 0) ++pg->chat_scroll;
            if (pg->chat_scroll < 0) pg->chat_scroll = 0;
            if (pg->chat_scroll > max_scroll) pg->chat_scroll = max_scroll;
            return GAME_ACT_NONE;
        }

        if (msg->message == WM_MOUSEMOVE) {
            int i;
            pg->chat_hover_idx = -1;
            for (i = 0; i < vis_rows && (pg->chat_scroll + i) < total_msgs; ++i) {
                UiRect rr = chat_list_item_rect(pg, i, row_h, gap);
                if (ui_rect_contains(&rr, msg->x, msg->y)) {
                    pg->chat_hover_idx = pg->chat_scroll + i;
                    break;
                }
            }
            return GAME_ACT_NONE;
        }

        if (msg->message == WM_LBUTTONDOWN &&
            !ui_rect_contains(&pg->chat_panel_rect, msg->x, msg->y) &&
            !ui_rect_contains(&pg->btn_chat.rect, msg->x, msg->y)) {
            pg->chat_panel_open = 0;
            pg->chat_hover_idx = -1;
            return GAME_ACT_NONE;
        }

        if (msg->message == WM_LBUTTONUP) {
            int i;
            for (i = 0; i < vis_rows && (pg->chat_scroll + i) < total_msgs; ++i) {
                UiRect rr = chat_list_item_rect(pg, i, row_h, gap);
                if (ui_rect_contains(&rr, msg->x, msg->y)) {
                    int idx = pg->chat_scroll + i;
                    int msg_id = 0;
                    if (!active_msg_at(app, idx, &msg_id, NULL, 0)) break;
                    if (!app->client || pg->disconnected || pg->round_over ||
                        (cur_phase != DDZ_PHASE_BIDDING && cur_phase != DDZ_PHASE_PLAYING)) {
                        sound_play(SND_ERROR);
                        show_toast(pg, L"对局开始后可发送短消息");
                    } else {
                        int send_scope = farmer_ok ? pg->chat_scope : DDZ_MSG_SCOPE_GLOBAL;
                        if (ddz_client_send_msg(app->client, msg_id, send_scope) == 0) {
                            sound_play(SND_CLICK);
                            pg->chat_panel_open = 0;
                            pg->chat_hover_idx = -1;
                        } else {
                            sound_play(SND_ERROR);
                            show_toast(pg, L"发送短消息失败");
                        }
                    }
                    return GAME_ACT_NONE;
                }
            }
        }
        return GAME_ACT_NONE;
    }

    widget_avatar_handle(&pg->avatar_left, msg);
    widget_avatar_handle(&pg->avatar_right, msg);
    widget_avatar_handle(&pg->avatar_self, msg);
    hover_rect_handle(&pg->banner_hover, &pg->gs.center_banner_rect, 1, msg);

    if (pg->deal_anim.active) {
        int i;
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            widget_hover_reset(&pg->pass_hover[i]);
        }
        return GAME_ACT_NONE;
    }

    widget_timer_handle(&pg->timer, msg);

    {
        int ms = 0;
        int rs, ls;
        UiRect lpill, rpill, spill;
        if (app->client) {
            int s = ddz_client_my_seat(app->client);
            if (s >= 0 && s < DDZ_NUM_SEATS) ms = s;
        }
        rs = (ms + 1) % DDZ_NUM_SEATS;
        ls = (ms + 2) % DDZ_NUM_SEATS;
        lpill = played_zone_pass_pill_rect(&pg->gs.left_played_rect);
        rpill = played_zone_pass_pill_rect(&pg->gs.right_played_rect);
        spill = played_zone_pass_pill_rect(&pg->gs.self_played_rect);
        hover_rect_handle(&pg->pass_hover[ls], &lpill, pg->seat_action[ls] == 2, msg);
        hover_rect_handle(&pg->pass_hover[rs], &rpill, pg->seat_action[rs] == 2, msg);
        hover_rect_handle(&pg->pass_hover[ms], &spill, pg->seat_action[ms] == 2, msg);
    }

    if (widget_button_handle(&pg->btn_sort, msg)) {
        sound_play(SND_CLICK);
        widget_hand_toggle_sort(&pg->hand);
        show_toast(pg, pg->hand.sort_mode ? L"已切换: 按牌型分组理牌" : L"已切换: 按点数降序理牌");
        return GAME_ACT_NONE;
    }

    widget_hand_set_anim_enabled(&pg->hand, app->settings.anim_enabled);
    if (widget_hand_handle(&pg->hand, msg)) {
        sound_play(SND_SELECT);
    }

    if (!app->client || pg->disconnected) return GAME_ACT_NONE;

    phase = ddz_client_phase(app->client);
    turn = ddz_client_turn(app->client);
    my_seat = ddz_client_my_seat(app->client);

    if (pg->round_over) {
        pg->btn_again.enabled = !pg->ready_sent;
        if (widget_button_handle(&pg->btn_again, msg)) {
            if (!pg->ready_sent &&
                try_send_ready(pg, app->client, L"已准备，等待其他玩家...")) {
                sound_play(SND_CLICK);
            }
        } else if (widget_button_handle(&pg->btn_back_menu, msg)) {
            sound_play(SND_CLICK);
            page_game_stop(pg, app);
            return GAME_ACT_BACK_MENU;
        }
        return GAME_ACT_NONE;
    }

    if (phase == DDZ_PHASE_WAITING) {
        pg->btn_ready.enabled = !pg->ready_sent;
        if (widget_button_handle(&pg->btn_ready, msg)) {
            if (!pg->ready_sent &&
                try_send_ready(pg, app->client, L"已准备，等待其余席位...")) {
                sound_play(SND_CLICK);
            }
        }
        if (app->is_hosting_lan && app->local_server && count_empty_seats(pg) > 0) {
            if (widget_button_handle(&pg->btn_fill_bots, msg)) {
                int ok = 1;
                sound_play(SND_CLICK);
                ddz_server_fill_bots(app->local_server);
                if (!pg->ready_sent) {
                    ok = try_send_ready(pg, app->client, NULL);
                }
                if (ok) {
                    show_toast(pg, L"已使用机器人补位空余席位");
                }
            }
        }
        return GAME_ACT_NONE;
    }

    if (phase == DDZ_PHASE_BIDDING && my_seat >= 0 && turn == my_seat) {
        pg->btn_bid1.enabled = (pg->top_bid < 1);
        pg->btn_bid2.enabled = (pg->top_bid < 2);
        pg->btn_bid3.enabled = (pg->top_bid < 3);

        if (widget_button_handle(&pg->btn_bid0, msg)) { sound_play(SND_BID); ddz_client_bid(app->client, 0); }
        else if (widget_button_handle(&pg->btn_bid1, msg)) { sound_play(SND_BID); ddz_client_bid(app->client, 1); }
        else if (widget_button_handle(&pg->btn_bid2, msg)) { sound_play(SND_BID); ddz_client_bid(app->client, 2); }
        else if (widget_button_handle(&pg->btn_bid3, msg)) { sound_play(SND_BID); ddz_client_bid(app->client, 3); }
        return GAME_ACT_NONE;
    }

    if (phase == DDZ_PHASE_PLAYING && my_seat >= 0 && turn == my_seat) {
        pg->btn_pass.enabled = !pg->turn_lead;

        if (widget_button_handle(&pg->btn_play, msg)) {
            int sel[DDZ_MAX_HAND];
            int n = widget_hand_get_selected(&pg->hand, sel, DDZ_MAX_HAND);
            int hand_buf[DDZ_MAX_HAND];
            int hand_n;
            int rc;

            if (n <= 0) {
                sound_play(SND_ERROR);
                show_toast(pg, L"请先点击手牌选择要出的牌");
                return GAME_ACT_NONE;
            }
            hand_n = ddz_client_hand(app->client, hand_buf, DDZ_MAX_HAND);
            rc = ddz_validate_play(hand_buf, hand_n, sel, n,
                                   pg->turn_lead ? NULL : &pg->last_combo);
            if (rc != 0) {
                sound_play(SND_ERROR);
                show_toast(pg, err_code_to_zh(rc));
                return GAME_ACT_NONE;
            }
            sound_play(SND_PLAY);
            ddz_client_play(app->client, sel, n);
        } else if (widget_button_handle(&pg->btn_pass, msg)) {
            sound_play(SND_CLICK);
            if (!pg->turn_lead) {
                ddz_client_pass(app->client);
            }
        } else if (widget_button_handle(&pg->btn_hint, msg)) {
            int hand_buf[DDZ_MAX_HAND];
            int hand_n = ddz_client_hand(app->client, hand_buf, DDZ_MAX_HAND);
            int hint[DDZ_MAX_HAND];
            int hn = ddz_hint(hand_buf, hand_n,
                              pg->turn_lead ? NULL : &pg->last_combo,
                              hint, DDZ_MAX_HAND);
            if (hn > 0) {
                sound_play(SND_SELECT);
                widget_hand_select_cards(&pg->hand, hint, hn);
            } else {
                sound_play(SND_ERROR);
                show_toast(pg, L"没有能压过的牌，请点击 PASS");
            }
        }
    }

    return GAME_ACT_NONE;
}

static void played_zone_compute_layout(const UiRect* r, int ncards,
                                       int* out_sx, int* out_sy,
                                       int* out_cw, int* out_ch,
                                       int* out_step)
{
    int cw = ui_dp(52);
    int ch = ui_dp(74);
    int step = ui_dp(24);
    int min_step = ui_dp(14);
    int total_w;

    if (r->h > ui_dp(20) && ch > r->h - ui_dp(4)) {
        ch = r->h - ui_dp(4);
        cw = (ch * 70) / 100;
    }

    if (ncards > 1) {
        int max_span = r->w - cw;
        if (step * (ncards - 1) > max_span && max_span > 0) {
            step = max_span / (ncards - 1);
            if (step < min_step) step = min_step;
        }
    }
    total_w = (ncards > 0) ? (cw + (ncards - 1) * step) : 0;
    *out_sx = r->x + (r->w - total_w) / 2;
    *out_sy = r->y + (r->h - ch) / 2;
    *out_cw = cw;
    *out_ch = ch;
    *out_step = step;
}

static void start_seat_play_anim(PageGame* pg, const AppState* app, int seat,
                                 const int* cards, int ncards, int combo_type)
{
    PlayCardAnim* a;
    int my_seat = 0;
    int right_seat;
    int left_seat;
    int n, i;

    if (!pg || !cards || ncards <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return;

    if (!app || !app->settings.anim_enabled) {
        cancel_seat_play_anim(pg, seat);
        return;
    }

    if (app && app->client) {
        int s = ddz_client_my_seat(app->client);
        if (s >= 0 && s < DDZ_NUM_SEATS) my_seat = s;
    }
    right_seat = (my_seat + 1) % DDZ_NUM_SEATS;
    left_seat  = (my_seat + 2) % DDZ_NUM_SEATS;
    (void)right_seat;

    n = (ncards > DDZ_MAX_HAND) ? DDZ_MAX_HAND : ncards;
    a = &pg->seat_play_anim[seat];
    memset(a, 0, sizeof(*a));
    a->count = n;
    for (i = 0; i < n; ++i) {
        a->cards[i] = cards[i];
    }

    if (combo_type == DDZ_COMBO_BOMB || combo_type == DDZ_COMBO_ROCKET) {
        a->is_bomb = 1;
    } else {
        DdzCombo c;
        if (ddz_identify_combo(a->cards, n, &c)) {
            if (c.type == DDZ_COMBO_BOMB || c.type == DDZ_COMBO_ROCKET) {
                a->is_bomb = 1;
            }
        }
    }

    if (seat == my_seat) {
        int fw = ui_dp(78);
        int fh = ui_dp(112);
        int pad4 = ui_dp(4);
        a->from_self = 1;
        for (i = 0; i < n; ++i) {
            if (!widget_hand_get_card_rect(&pg->hand, a->cards[i], &a->src_rects[i])) {
                UiRect hr = pg->gs.hand_rect;
                a->src_rects[i] = ui_rect_make(hr.x + (hr.w - fw) / 2,
                                               hr.y + hr.h - fh - pad4,
                                               fw, fh);
            }
        }
    } else if (seat == left_seat) {
        UiRect ar = pg->gs.left_avatar_rect;
        int src_w = ui_dp(40);
        int src_h = ui_dp(56);
        int base_x = ar.x + ar.w - src_w / 2;
        int base_y = ar.y + (ar.h - src_h) / 2;
        int fan_step = ui_dp_min1(2);
        int fan_max = ui_dp(8);
        a->from_self = 0;
        for (i = 0; i < n; ++i) {
            int fan = (i < 4) ? (i * fan_step) : fan_max;
            a->src_rects[i] = ui_rect_make(base_x + fan, base_y, src_w, src_h);
        }
    } else {
        UiRect ar = pg->gs.right_avatar_rect;
        int src_w = ui_dp(40);
        int src_h = ui_dp(56);
        int base_x = ar.x - src_w / 2;
        int base_y = ar.y + (ar.h - src_h) / 2;
        int fan_step = ui_dp_min1(2);
        int fan_max = ui_dp(8);
        a->from_self = 0;
        for (i = 0; i < n; ++i) {
            int fan = (i < 4) ? (i * fan_step) : fan_max;
            a->src_rects[i] = ui_rect_make(base_x - fan, base_y, src_w, src_h);
        }
    }

    if (n > 1) {
        double s = (double)((n - 1) * PLAY_ANIM_STAGGER_STEP);
        if (s > (double)PLAY_ANIM_STAGGER_MAX) s = (double)PLAY_ANIM_STAGGER_MAX;
        a->stagger_ms = s;
    } else {
        a->stagger_ms = 0.0;
    }
    a->duration_ms = (double)PLAY_ANIM_DURATION_MS;
    a->start_ms    = ui_time_now_ms();
    a->active      = 1;
}

static void tick_play_anims(PageGame* pg, const AppState* app)
{
    double now;
    int seat;

    if (!pg) return;
    if (app && !app->settings.anim_enabled) {
        cancel_all_play_anims(pg);
        return;
    }
    now = ui_time_now_ms();

    for (seat = 0; seat < DDZ_NUM_SEATS; ++seat) {
        PlayCardAnim* a = &pg->seat_play_anim[seat];
        double elapsed;
        double total_ms;

        if (!a->active) continue;
        elapsed  = now - a->start_ms;
        if (elapsed < 0.0) elapsed = 0.0;
        total_ms = a->duration_ms + a->stagger_ms;
        if (pg->seat_action[seat] != 1) {
            total_ms += (double)PLAY_ANIM_HOLD_CLEARED;
        }
        if (elapsed >= total_ms) {
            a->active = 0;
        }
    }
}

static void draw_play_anim(const PlayCardAnim* anim, const UiRect* dst_zone, double now)
{
    int dst_sx, dst_sy, dst_cw, dst_ch, dst_step;
    double elapsed;
    int vis;
    float arc_h;
    int i;

    if (!anim || !anim->active || anim->count <= 0 || !dst_zone) return;

    played_zone_compute_layout(dst_zone, anim->count,
                               &dst_sx, &dst_sy, &dst_cw, &dst_ch, &dst_step);
    elapsed = now - anim->start_ms;
    if (elapsed < 0.0) elapsed = 0.0;
    vis     = anim->is_bomb ? CARD_VIS_BOMB_HIGHLIGHT : CARD_VIS_NORMAL;
    arc_h   = anim->from_self ? ui_dp_f(24.0f) : ui_dp_f(18.0f);

    for (i = 0; i < anim->count; ++i) {
        double delay = (anim->count > 1)
                     ? (anim->stagger_ms * (double)i) / (double)(anim->count - 1)
                     : 0.0;
        float u, inv, ease, arc;
        int dst_x, dst_y;
        int cur_x, cur_y, cur_w, cur_h;
        const UiRect* sr = &anim->src_rects[i];

        if (elapsed <= delay) {
            u = 0.0f;
        } else if (elapsed >= delay + anim->duration_ms) {
            u = 1.0f;
        } else {
            u = (float)((elapsed - delay) / anim->duration_ms);
        }

        inv  = 1.0f - u;
        ease = 1.0f - inv * inv * inv;
        arc  = 4.0f * u * (1.0f - u) * arc_h;

        dst_x = dst_sx + i * dst_step;
        dst_y = dst_sy;

        cur_x = anim_round_f((float)sr->x + ((float)dst_x - (float)sr->x) * ease);
        cur_y = anim_round_f((float)sr->y + ((float)dst_y - (float)sr->y) * ease - arc);
        cur_w = anim_round_f((float)sr->w + ((float)dst_cw - (float)sr->w) * ease);
        cur_h = anim_round_f((float)sr->h + ((float)dst_ch - (float)sr->h) * ease);

        widget_card_draw(anim->cards[i], cur_x, cur_y, cur_w, cur_h, vis);
    }
}

static void draw_played_zone(const UiRect* r, int action, const int* cards, int ncards,
                             int bid_score, const WidgetHoverState* pass_hover)
{
    if (!r) return;
    if (action == 1 && ncards > 0) {
        int cw, ch, step;
        int sx, sy, i;
        DdzCombo c;
        int is_bomb = 0;

        played_zone_compute_layout(r, ncards, &sx, &sy, &cw, &ch, &step);
        if (ddz_identify_combo(cards, ncards, &c)) {
            if (c.type == DDZ_COMBO_BOMB || c.type == DDZ_COMBO_ROCKET) {
                is_bomb = 1;
            }
        }

        for (i = 0; i < ncards; ++i) {
            widget_card_draw(cards[i], sx + i * step, sy, cw, ch,
                             is_bomb ? CARD_VIS_BOMB_HIGHLIGHT : CARD_VIS_NORMAL);
        }
    } else if (action == 2) {
        UiRect pill = played_zone_pass_pill_rect(r);
        draw_glow_panel_box(&pill, RGB(34, 46, 40), RGB(118, 146, 130), 16, pass_hover);
        ui_draw_text_rect(&pill, L"PASS / 不要", UI_COL_TEXT_MUTED, 15, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (action == 3) {
        wchar_t bbuf[32];
        int pw = ui_dp(96);
        int ph = ui_dp(36);
        UiRect pill = ui_rect_make(r->x + (r->w - pw) / 2, r->y + (r->h - ph) / 2, pw, ph);
        if (bid_score <= 0) swprintf(bbuf, 32, L"不叫");
        else swprintf(bbuf, 32, L"叫 %d 分", bid_score);
        ui_draw_panel_box(&pill, RGB(44, 62, 82), UI_COL_ACCENT, 16);
        ui_draw_text_rect(&pill, bbuf, UI_COL_ACCENT_HOVER, 16, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

static void fill_avatar_for_seat(WidgetAvatar* av, const PageGame* pg, DdzClient* cli,
                                 int seat, int phase, int turn, int landlord)
{
    av->occupied = (seat >= 0 && seat < DDZ_NUM_SEATS) ? pg->seat_occupied[seat] : 0;
    av->role_known = (landlord >= 0);
    av->is_landlord = (landlord >= 0 && landlord == seat);
    av->is_turn = (!pg->round_over &&
                   (phase == DDZ_PHASE_BIDDING || phase == DDZ_PHASE_PLAYING) &&
                   turn == seat);
    av->show_count = (phase == DDZ_PHASE_BIDDING || phase == DDZ_PHASE_PLAYING);
    av->card_count = (cli && seat >= 0) ? ddz_client_count(cli, seat) : 0;
    av->rematch_req = (pg->round_over && seat >= 0 && seat < DDZ_NUM_SEATS)
                    ? pg->seat_rematch_req[seat] : 0;
    av->avatar_seed = (seat >= 0) ? (seat + 1) : 0;
    if (av->occupied && seat >= 0 && seat < DDZ_NUM_SEATS) {
        if (av->is_self && !pg->seat_avatar_synced[seat]) {
            av->avatar_slot = AVATAR_SLOT_LOCAL;
        } else {
            av->avatar_slot = AVATAR_SLOT_SEAT_0 + seat;
        }
    } else {
        av->avatar_slot = -1;
    }
    if (av->occupied && seat >= 0 && pg->seat_names[seat][0] != L'\0') {
        wcsncpy(av->name, pg->seat_names[seat], 63);
        av->name[63] = L'\0';
    } else if (av->is_self) {
        wcsncpy(av->name, L"我", 63);
        av->name[63] = L'\0';
    } else {
        wcsncpy(av->name, L"空位等待", 63);
        av->name[63] = L'\0';
    }
    if (av->occupied && seat >= 0 && seat < DDZ_NUM_SEATS) {
        widget_avatar_set_user_id(av, pg->seat_user_ids[seat]);
    } else {
        widget_avatar_set_user_id(av, L"");
    }
}

static void draw_pause_overlay(const PageGame* pg, const AppState* app,
                               int phase, int landlord, int base, int mult)
{
    UiRect pr;
    UiRect title_r;
    UiRect ir;
    UiRect info_hdr;
    UiRect info_body;
    const wchar_t* status_str;
    wchar_t mode_str[96];
    wchar_t wip[64];
    const wchar_t* ll_str;
    wchar_t info_buf[256];

    if (!pg || !app) return;

    ui_draw_dim_overlay(155);

    pr = pg->pause_panel_rect;
    ui_draw_panel_box(&pr, UI_COL_PANEL, UI_COL_BORDER, 16);

    title_r = ui_rect_make(pr.x + ui_dp(24), pr.y + ui_dp(18), pr.w - ui_dp(48), ui_dp(36));
    ui_draw_text_rect(&title_r, L"暂停菜单", UI_COL_ACCENT, 26, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    {
        int pad28 = ui_dp(28);
        int y64 = pr.y + ui_dp(64);
        int y264 = pr.y + ui_dp(264);
        setlinecolor(UI_COL_BORDER);
        setlinestyle(PS_SOLID, ui_dp_min1(1));
        line(pr.x + pad28, y64, pr.x + pr.w - pad28, y64);

        widget_button_draw(&pg->btn_pause_resume);
        widget_button_draw(&pg->btn_pause_settings);
        widget_button_draw(&pg->btn_pause_quit);

        setlinecolor(UI_COL_BORDER);
        setlinestyle(PS_SOLID, ui_dp_min1(1));
        line(pr.x + pad28, y264, pr.x + pr.w - pad28, y264);
    }

    /* Match info at the bottom of the pause menu */
    ir = pg->pause_info_rect;
    ui_draw_panel_box(&ir, UI_COL_PANEL_ALT, UI_COL_BORDER, 10);
    {
        int pad14 = ui_dp(14);
        info_hdr = ui_rect_make(ir.x + pad14, ir.y + ui_dp(8), ir.w - pad14 * 2, ui_dp(22));
        info_body = ui_rect_make(ir.x + pad14, ir.y + ui_dp(34),
                                 ir.w - pad14 * 2, ir.h - ui_dp(42));
    }
    ui_draw_text_rect(&info_hdr, L"对局信息", UI_COL_ACCENT, 15, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (pg->disconnected) {
        status_str = L"连接已断开";
    } else if (pg->round_over) {
        status_str = L"本局已结束";
    } else if (phase == DDZ_PHASE_WAITING) {
        status_str = L"等待准备";
    } else if (phase == DDZ_PHASE_BIDDING) {
        status_str = L"叫地主阶段";
    } else if (phase == DDZ_PHASE_PLAYING) {
        status_str = L"出牌阶段";
    } else {
        status_str = L"对局中";
    }

    if (app->is_hosting_lan) {
        ui_utf8_to_wide(pg->host_ip_display, wip, 64);
        swprintf(mode_str, 96, L"局域网房主 (%ls:%d)",
                 wip[0] ? wip : L"127.0.0.1", app->server_port);
    } else if (app->local_server != NULL) {
        wcsncpy(mode_str, L"单人双AI", 95);
        mode_str[95] = L'\0';
    } else {
        ui_utf8_to_wide(pg->host_ip_display, wip, 64);
        swprintf(mode_str, 96, L"局域网联机 (%ls:%d)",
                 wip[0] ? wip : L"127.0.0.1", app->server_port);
    }

    if (landlord >= 0 && landlord < DDZ_NUM_SEATS) {
        ll_str = (pg->seat_names[landlord][0] != L'\0')
               ? pg->seat_names[landlord]
               : L"座位玩家";
    } else {
        ll_str = L"待定";
    }

    swprintf(info_buf, 256,
             L"底分: %d    倍数: x%d    状态: %ls\n模式: %ls\n当前地主: %ls",
             base, mult, status_str, mode_str, ll_str);
    ui_draw_text_rect(&info_body, info_buf, UI_COL_TEXT, 15, 0, DT_LEFT | DT_TOP);

    if (pg->quit_confirm_open) {
        UiRect qr = pg->confirm_panel_rect;
        UiRect qt = ui_rect_make(qr.x + ui_dp(24), qr.y + ui_dp(18),
                                 qr.w - ui_dp(48), ui_dp(32));
        UiRect qm = ui_rect_make(qr.x + ui_dp(28), qr.y + ui_dp(62),
                                 qr.w - ui_dp(56), ui_dp(62));
        const wchar_t* qmsg = app->is_hosting_lan
                            ? L"确定要退出当前对局并返回主菜单吗？\n你是房主，退出后本地房间将会关闭。"
                            : L"确定要退出当前对局并返回主菜单吗？\n当前对局进度将不会保留。";

        ui_draw_dim_overlay(115);
        ui_draw_panel_box(&qr, UI_COL_PANEL, UI_COL_DANGER, 14);
        ui_draw_text_rect(&qt, L"确认退出游戏", UI_COL_DANGER, 22, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&qm, qmsg, UI_COL_TEXT, 15, 0, DT_CENTER | DT_VCENTER);
        widget_button_draw(&pg->btn_confirm_cancel);
        widget_button_draw(&pg->btn_confirm_quit);
    }
}

static void draw_seat_chat_bubble(const SeatChatBubble* sb, const UiRect* avatar_r,
                                  int align_right, int win_w, int win_h)
{
    int bw = ui_dp(250);
    int bh = ui_dp(52);
    int bx, by;
    UiRect br, tr;
    COLORREF fill_col, border_col, text_col;
    wchar_t full_txt[160];

    if (!sb || !sb->active || !avatar_r || sb->text[0] == L'\0') return;
    if (bw > win_w - ui_dp(24)) bw = win_w - ui_dp(24);

    if (align_right) {
        bx = avatar_r->x + avatar_r->w - bw;
    } else {
        bx = avatar_r->x;
    }
    if (bx < ui_dp(12)) bx = ui_dp(12);
    if (bx + bw > win_w - ui_dp(12)) bx = win_w - ui_dp(12) - bw;

    by = avatar_r->y - bh - ui_dp(8);
    if (by < ui_dp(10)) by = avatar_r->y + avatar_r->h + ui_dp(8);
    if (by + bh > win_h - ui_dp(10)) by = win_h - ui_dp(10) - bh;

    br = ui_rect_make(bx, by, bw, bh);
    tr = ui_rect_make(bx + ui_dp(10), by + ui_dp(6), bw - ui_dp(20), bh - ui_dp(12));

    if (sb->scope == DDZ_MSG_SCOPE_FARMERS) {
        fill_col = RGB(20, 58, 42);
        border_col = RGB(78, 198, 138);
        text_col = RGB(218, 252, 232);
        swprintf(full_txt, 160, L"[仅农民] %ls", sb->text);
    } else {
        fill_col = RGB(28, 42, 58);
        border_col = UI_COL_ACCENT;
        text_col = UI_COL_TEXT;
        wcsncpy(full_txt, sb->text, 159);
        full_txt[159] = L'\0';
    }

    ui_draw_panel_box(&br, fill_col, border_col, 12);
    ui_draw_text_rect(&tr, full_txt, text_col, 14, 1,
                      DT_LEFT | DT_VCENTER | DT_WORDBREAK);
}

static void draw_chat_popover(const PageGame* pg, const AppState* app)
{
    UiRect pr;
    UiRect title_r;
    UiRect hint_r;
    int pad14 = ui_dp(14);
    int farmer_ok;
    int row_h = 0, gap = 0, vis_rows = 0, max_scroll = 0;
    int total_msgs = active_msg_count(app);
    int i;
    const wchar_t* hint_txt;

    if (!pg || !pg->chat_panel_open) return;

    pr = pg->chat_panel_rect;
    ui_draw_panel_box(&pr, UI_COL_PANEL, UI_COL_ACCENT, 14);

    title_r = ui_rect_make(pr.x + pad14, pr.y + ui_dp(8),
                           pr.w - pad14 * 2 - ui_dp(34), ui_dp(28));
    ui_draw_text_rect(&title_r, L"快捷短消息", UI_COL_ACCENT, 18, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    widget_button_draw(&pg->btn_chat_close);

    farmer_ok = can_use_farmer_scope(app);
    {
        WidgetButton bg = pg->btn_chat_scope_global;
        WidgetButton bf = pg->btn_chat_scope_farmers;
        int eff_scope = farmer_ok ? pg->chat_scope : DDZ_MSG_SCOPE_GLOBAL;
        bf.enabled = farmer_ok;
        widget_button_set_style(&bg, (eff_scope == DDZ_MSG_SCOPE_GLOBAL)
                 ? WIDGET_BTN_STYLE_PRIMARY : WIDGET_BTN_STYLE_NEUTRAL);
        widget_button_set_style(&bf, (eff_scope == DDZ_MSG_SCOPE_FARMERS)
                 ? WIDGET_BTN_STYLE_PRIMARY : WIDGET_BTN_STYLE_NEUTRAL);
        widget_button_draw(&bg);
        widget_button_draw(&bf);
    }

    hint_r = ui_rect_make(pr.x + pad14,
                          pg->btn_chat_scope_global.rect.y + pg->btn_chat_scope_global.rect.h + ui_dp(4),
                          pr.w - pad14 * 2, ui_dp(20));
    if (!app || !app->client || pg->disconnected || pg->round_over ||
        (ddz_client_phase(app->client) != DDZ_PHASE_BIDDING &&
         ddz_client_phase(app->client) != DDZ_PHASE_PLAYING)) {
        hint_txt = L"对局开始后可发送预设短消息";
    } else if (farmer_ok) {
        hint_txt = (pg->chat_scope == DDZ_MSG_SCOPE_FARMERS)
                 ? L"当前范围：仅农民可见（地主收不到）"
                 : L"当前范围：全局可见（所有玩家）";
    } else {
        hint_txt = (ddz_client_landlord(app->client) >= 0 &&
                    ddz_client_my_seat(app->client) == ddz_client_landlord(app->client))
                 ? L"地主身份仅可发送全局短消息"
                 : L"定地主后农民可切换仅农民可见";
    }
    ui_draw_text_rect(&hint_r, hint_txt, UI_COL_TEXT_MUTED, 13, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    chat_list_metrics(pg, total_msgs, &row_h, &gap, &vis_rows, &max_scroll);
    (void)max_scroll;
    for (i = 0; i < vis_rows && (pg->chat_scroll + i) < total_msgs; ++i) {
        int idx = pg->chat_scroll + i;
        int msg_id = 0;
        char utf8_msg[DDZ_MSG_TEXT_CAP];
        UiRect rr = chat_list_item_rect(pg, i, row_h, gap);
        UiRect tr = ui_rect_make(rr.x + ui_dp(10), rr.y, rr.w - ui_dp(20), rr.h);
        int hovered = (pg->chat_hover_idx == idx) ? 1 : 0;
        wchar_t wline[160];
        wchar_t wmsg[128];

        utf8_msg[0] = '\0';
        if (!active_msg_at(app, idx, &msg_id, utf8_msg, (int)sizeof(utf8_msg))) continue;
        ui_utf8_to_wide(utf8_msg, wmsg, 128);
        swprintf(wline, 160, L"%d. %ls", msg_id, wmsg);

        ui_draw_panel_box(&rr,
                          hovered ? RGB(48, 68, 92) : UI_COL_PANEL_ALT,
                          hovered ? UI_COL_ACCENT : UI_COL_BORDER,
                          8);
        ui_draw_text_rect(&tr, wline, hovered ? UI_COL_ACCENT_HOVER : UI_COL_TEXT,
                          14, hovered,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    {
        WidgetCheckbox chk = pg->chk_chat_display;
        chk.checked = (app && app->settings.show_quick_messages) ? 1 : 0;
        widget_checkbox_draw(&chk);
    }
}

void page_game_draw(const PageGame* pg, const AppState* app)
{
    DdzClient* cli;
    int phase = DDZ_PHASE_WAITING;
    int turn = -1;
    int landlord = -1;
    int my_seat = 0;
    int right_seat = 1;
    int left_seat = 2;
    int base = 0;
    int mult = 1;
    int dealing;
    double now;
    int landed_self;
    int landed_right;
    int landed_left;

    if (!pg || !app) return;
    cli = app->client;
    dealing = pg->deal_anim.active;
    now = ui_time_now_ms();
    landed_self = dealing ? deal_anim_landed_count(&pg->deal_anim, now, 0) : pg->hand.count;
    landed_right = dealing ? deal_anim_landed_count(&pg->deal_anim, now, 1) : 0;
    landed_left = dealing ? deal_anim_landed_count(&pg->deal_anim, now, 2) : 0;

    if (cli) {
        int s = ddz_client_my_seat(cli);
        if (s >= 0 && s < DDZ_NUM_SEATS) my_seat = s;
        phase = ddz_client_phase(cli);
        turn = ddz_client_turn(cli);
        landlord = ddz_client_landlord(cli);
        base = ddz_client_base(cli);
        mult = ddz_client_mult(cli);
    }
    right_seat = (my_seat + 1) % DDZ_NUM_SEATS;
    left_seat  = (my_seat + 2) % DDZ_NUM_SEATS;

    game_scaffold_draw_table(&pg->gs);

    /* Top-left pause button & top-right quick-message button */
    widget_button_draw(&pg->btn_pause);
    {
        WidgetButton chat_btn = pg->btn_chat;
        wcsncpy(chat_btn.label,
                app->settings.show_quick_messages ? L"短消息" : L"短消息(关)",
                63);
        chat_btn.label[63] = L'\0';
        widget_button_draw(&chat_btn);
    }

    /* Top-center 3 landlord cards (always shown once landlord is decided) */
    {
        UiRect lr = pg->gs.landlord_cards_rect;
        int compact_ll = (ui_px_to_dp(lr.h) < 80) ? 1 : 0;
        int cw = ui_dp(compact_ll ? 38 : 46);
        int ch = ui_dp(compact_ll ? 50 : 64);
        int gap = ui_dp(compact_ll ? 8 : 10);
        int sx = lr.x + (lr.w - (cw * 3 + gap * 2)) / 2;
        int cy = lr.y + ui_dp(compact_ll ? 2 : 4);
        UiRect lbl_r = ui_rect_make(lr.x, cy + ch + ui_dp(2), lr.w, ui_dp(18));
        int i;

        for (i = 0; i < 3; ++i) {
            if (pg->has_landlord_cards) {
                widget_card_draw(pg->landlord_cards[i], sx + i * (cw + gap), cy,
                                 cw, ch, CARD_VIS_NORMAL);
            } else {
                widget_card_draw(-1, sx + i * (cw + gap), cy, cw, ch, CARD_VIS_BACK);
            }
        }
        ui_draw_text_rect(&lbl_r, pg->has_landlord_cards ? L"地主底牌 (明牌)" : L"地主底牌",
                          UI_COL_ACCENT, 13, 1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Center status banner */
    {
        UiRect br = pg->gs.center_banner_rect;
        draw_glow_panel_box(&br, RGB(18, 44, 32), RGB(68, 118, 88), 14, &pg->banner_hover);
        ui_draw_text_rect(&br, dealing ? L"正在发牌..." : pg->status_banner, UI_COL_TEXT, 18, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (!dealing && pg->round_over && !pg->disconnected && pg->rematch_order_n > 0) {
            wchar_t rematch_buf[160];
            format_rematch_banner_text(pg, rematch_buf, 160);
            if (rematch_buf[0] != L'\0') {
                int compact = (ui_px_to_dp(pg->gs.win_h) < 660) ? 1 : 0;
                int rh = ui_dp(compact ? 32 : 36);
                int ry = br.y + br.h + ui_dp(compact ? 6 : 10);
                UiRect rr = ui_rect_make(br.x, ry, br.w, rh);
                ui_draw_panel_box(&rr, RGB(48, 42, 24), UI_COL_ACCENT, 12);
                ui_draw_text_rect(&rr, rematch_buf, UI_COL_ACCENT_HOVER, compact ? 15 : 16, 1,
                                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
        }
    }

    /* Avatars */
    {
        WidgetAvatar av_l = pg->avatar_left;
        WidgetAvatar av_r = pg->avatar_right;
        WidgetAvatar av_s = pg->avatar_self;
        fill_avatar_for_seat(&av_l, pg, cli, left_seat, phase, turn, landlord);
        fill_avatar_for_seat(&av_r, pg, cli, right_seat, phase, turn, landlord);
        fill_avatar_for_seat(&av_s, pg, cli, my_seat, phase, turn, landlord);
        if (dealing) {
            av_l.is_turn = 0;
            av_r.is_turn = 0;
            av_s.is_turn = 0;
            av_l.show_count = 1;
            av_l.no_low_warn = 1;
            av_l.card_count = landed_left;
            av_r.show_count = 1;
            av_r.no_low_warn = 1;
            av_r.card_count = landed_right;
        }
        widget_avatar_draw(&av_l);
        widget_avatar_draw(&av_r);
        widget_avatar_draw(&av_s);
    }

    /* Played cards / pass / bid bubbles */
    if (!dealing) {
        draw_played_zone(&pg->gs.left_played_rect,
                         (pg->seat_play_anim[left_seat].active && pg->seat_action[left_seat] == 1)
                             ? 0 : pg->seat_action[left_seat],
                         pg->seat_played[left_seat], pg->seat_played_n[left_seat],
                         pg->seat_bid_score[left_seat], &pg->pass_hover[left_seat]);
        draw_played_zone(&pg->gs.right_played_rect,
                         (pg->seat_play_anim[right_seat].active && pg->seat_action[right_seat] == 1)
                             ? 0 : pg->seat_action[right_seat],
                         pg->seat_played[right_seat], pg->seat_played_n[right_seat],
                         pg->seat_bid_score[right_seat], &pg->pass_hover[right_seat]);
        draw_played_zone(&pg->gs.self_played_rect,
                         (pg->seat_play_anim[my_seat].active && pg->seat_action[my_seat] == 1)
                             ? 0 : pg->seat_action[my_seat],
                         pg->seat_played[my_seat], pg->seat_played_n[my_seat],
                         pg->seat_bid_score[my_seat], &pg->pass_hover[my_seat]);
    }

    /* Center timer & contextual action buttons */
    if (!dealing) {
        widget_timer_draw(&pg->timer);

        if (!pg->disconnected) {
            if (pg->round_over) {
                widget_button_draw(&pg->btn_again);
                widget_button_draw(&pg->btn_back_menu);
            } else if (phase == DDZ_PHASE_WAITING) {
                widget_button_draw(&pg->btn_ready);
                if (app->is_hosting_lan && app->local_server && count_empty_seats(pg) > 0) {
                    widget_button_draw(&pg->btn_fill_bots);
                }
            } else if (phase == DDZ_PHASE_BIDDING && turn == my_seat) {
                widget_button_draw(&pg->btn_bid0);
                widget_button_draw(&pg->btn_bid1);
                widget_button_draw(&pg->btn_bid2);
                widget_button_draw(&pg->btn_bid3);
            } else if (phase == DDZ_PHASE_PLAYING && turn == my_seat) {
                widget_button_draw(&pg->btn_pass);
                widget_button_draw(&pg->btn_hint);
                widget_button_draw(&pg->btn_play);
            }
        }
    }

    /* Bottom sort button & player hand */
    widget_button_draw(&pg->btn_sort);
    if (dealing) {
        widget_hand_draw_prefix(&pg->hand, landed_self);
    } else {
        widget_hand_draw(&pg->hand);
    }

    /* Flying play-card animations */
    draw_play_anim(&pg->seat_play_anim[left_seat], &pg->gs.left_played_rect, now);
    draw_play_anim(&pg->seat_play_anim[right_seat], &pg->gs.right_played_rect, now);
    draw_play_anim(&pg->seat_play_anim[my_seat], &pg->gs.self_played_rect, now);

    /* Flying deal-card animation */
    if (dealing) {
        draw_deal_anim(pg, now);
    }

    /* Quick-message speech bubbles above avatars */
    if (!dealing && app->settings.show_quick_messages) {
        if (left_seat >= 0 && left_seat < DDZ_NUM_SEATS) {
            draw_seat_chat_bubble(&pg->seat_chat[left_seat], &pg->gs.left_avatar_rect,
                                  0, pg->gs.win_w, pg->gs.win_h);
        }
        if (right_seat >= 0 && right_seat < DDZ_NUM_SEATS) {
            draw_seat_chat_bubble(&pg->seat_chat[right_seat], &pg->gs.right_avatar_rect,
                                  1, pg->gs.win_w, pg->gs.win_h);
        }
        if (my_seat >= 0 && my_seat < DDZ_NUM_SEATS) {
            draw_seat_chat_bubble(&pg->seat_chat[my_seat], &pg->gs.self_avatar_rect,
                                  1, pg->gs.win_w, pg->gs.win_h);
        }
    }

    /* Temporary toast banner */
    if (pg->toast_msg[0] != L'\0') {
        int cx = pg->gs.win_w / 2;
        int tw = ui_dp(400);
        int th = ui_dp(38);
        int ty = pg->gs.win_h - ui_dp(395);
        int max_ty = pg->gs.self_played_rect.y - th - ui_dp(8);
        int min_ty = pg->gs.top_bar.h + ui_dp(6);
        UiRect tr;
        if (ty > max_ty) ty = max_ty;
        if (ty < min_ty) ty = min_ty;
        tr = ui_rect_make(cx - tw / 2, ty, tw, th);
        ui_draw_panel_box(&tr, RGB(46, 28, 32), UI_COL_ACCENT, 10);
        ui_draw_text_rect(&tr, pg->toast_msg, RGB(255, 240, 210), 16, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Persistent optional-resource fallback warning banner */
    if (pg->res_warning_active && !pg->pause_menu_open && pg->res_warning_msg[0] != L'\0') {
        UiRect wr = pg->res_warning_rect;
        UiRect wtr = ui_rect_make(wr.x + ui_dp(12), wr.y,
                                  wr.w - ui_dp(44), wr.h);
        ui_draw_panel_box(&wr, RGB(68, 46, 18), UI_COL_WARN, 10);
        ui_draw_text_rect(&wtr, pg->res_warning_msg, UI_COL_ACCENT_HOVER, 13, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        widget_button_draw(&pg->btn_res_warning_close);
    }

    /* Quick-message popover panel */
    if (pg->chat_panel_open && !pg->pause_menu_open) {
        draw_chat_popover(pg, app);
    }

    /* Pause menu modal & quit confirmation overlay */
    if (pg->pause_menu_open) {
        draw_pause_overlay(pg, app, phase, landlord, base, mult);
    }
}
