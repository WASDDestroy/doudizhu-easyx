#include "widget_avatar.h"
#include "../avatar_gui.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static COLORREF avatar_palette(int seed)
{
    static const COLORREF cols[6] = {
        RGB(64, 130, 196),
        RGB(184, 92, 68),
        RGB(76, 152, 114),
        RGB(142, 98, 178),
        RGB(196, 144, 54),
        RGB(72, 154, 168)
    };
    int idx = seed % 6;
    if (idx < 0) idx += 6;
    return cols[idx];
}

void widget_avatar_init(WidgetAvatar* a, UiRect rect, int is_self, int avatar_seed)
{
    if (!a) return;
    memset(a, 0, sizeof(*a));
    a->rect = rect;
    a->is_self = is_self;
    a->avatar_seed = avatar_seed;
    a->avatar_slot = -1;
    widget_hover_reset(&a->hover);
    wcsncpy(a->name, L"等待入座", 63);
    a->name[63] = L'\0';
    a->user_id[0] = L'\0';
}

void widget_avatar_set_user_id(WidgetAvatar* a, const wchar_t* uid)
{
    if (!a) return;
    if (!uid || uid[0] == L'\0' || wcscmp(uid, L"-") == 0) {
        a->user_id[0] = L'\0';
        return;
    }
    wcsncpy(a->user_id, uid, DDZ_USER_ID_LEN - 1);
    a->user_id[DDZ_USER_ID_LEN - 1] = L'\0';
}

void widget_avatar_handle(WidgetAvatar* a, const ExMessage* msg)
{
    int inside;
    if (!a || !msg) return;
    if (msg->message != WM_MOUSEMOVE &&
        msg->message != WM_LBUTTONDOWN &&
        msg->message != WM_LBUTTONUP) {
        return;
    }

    inside = ui_rect_contains(&a->rect, msg->x, msg->y);
    if (inside) {
        widget_hover_set_pos(&a->hover, msg->x, msg->y);
    }
    widget_hover_set(&a->hover, inside);
}

void widget_avatar_draw(const WidgetAvatar* a)
{
    UiRect box;
    UiRect pic_r;
    UiRect name_r;
    UiRect uid_r;
    UiRect role_r;
    int has_uid;
    COLORREF border_col;
    COLORREF fill_col;
    wchar_t initial[2];
    float glow_t;
    float glow_alpha;
    float glow_rad;

    int box_r = ui_dp(10);
    int sz;

    if (!a) return;

    box = a->rect;
    fill_col = a->occupied ? RGB(24, 42, 34) : RGB(22, 32, 28);
    border_col = a->is_turn ? UI_COL_ACCENT : RGB(64, 98, 80);

    setfillcolor(fill_col);
    setlinecolor(border_col);
    setlinestyle(PS_SOLID, a->is_turn ? ui_dp_min1(2) : ui_dp_min1(1));
    fillroundrect(box.x, box.y, box.x + box.w, box.y + box.h, box_r, box_r);

    glow_t = widget_hover_eval(&a->hover, 1, ui_time_now_ms());
    glow_alpha = (a->hover.has_hover_pos && glow_t > 0.001f)
               ? (glow_t * WIDGET_GLOW_ALPHA_DEFAULT) : 0.0f;
    glow_rad = widget_glow_calc_radius(box.w, box.h);

    if (glow_alpha > 0.001f) {
        WidgetGlowParams gp;
        widget_glow_params_init(&gp, glow_alpha);
        gp.corner_r = ui_dp(5);
        gp.inclusive_end = 1;
        gp.radius = glow_rad;
        gp.match_count = a->is_turn ? 1 : 2;
        gp.match_cols[0] = fill_col;
        gp.match_cols[1] = border_col;
        widget_glow_apply_rect(&box, a->hover.hover_x, a->hover.hover_y, &gp);
    }

    /* Placeholder avatar square */
    {
        int box_h_dp = ui_px_to_dp(box.h);
        int px;
        int py;
        COLORREF pic_fill = a->occupied ? avatar_palette(a->avatar_seed) : RGB(48, 56, 64);
        COLORREF pic_bdr = a->is_landlord ? UI_COL_ACCENT : RGB(180, 200, 190);
        sz = (box_h_dp >= 120) ? ui_dp(54) : ui_dp(46);
        if (sz > box.h - ui_dp(16)) sz = box.h - ui_dp(16);
        if (sz < ui_dp(28)) sz = ui_dp(28);
        px = box.x + (box.w - sz) / 2;
        py = box.y + ui_dp(10);
        if (a->is_self) {
            px = box.x + ui_dp(12);
            py = box.y + (box.h - sz) / 2;
        }
        pic_r = ui_rect_make(px, py, sz, sz);
        if (a->occupied && a->avatar_slot >= 0 &&
            avatar_gui_draw_slot(a->avatar_slot, &pic_r, 12)) {
            int r_px = ui_dp(12);
            setlinecolor(pic_bdr);
            setlinestyle(PS_SOLID, ui_dp_min1(2));
            roundrect(pic_r.x, pic_r.y, pic_r.x + pic_r.w, pic_r.y + pic_r.h, r_px, r_px);
        } else {
            ui_draw_panel_box(&pic_r, pic_fill, pic_bdr, 12);

            if (glow_alpha > 0.001f) {
                WidgetGlowParams gp;
                widget_glow_params_init(&gp, glow_alpha);
                gp.corner_r = ui_dp(6);
                gp.inclusive_end = 1;
                gp.radius = glow_rad;
                gp.match_count = a->is_landlord ? 1 : 2;
                gp.match_cols[0] = pic_fill;
                gp.match_cols[1] = pic_bdr;
                widget_glow_apply_rect(&pic_r, a->hover.hover_x, a->hover.hover_y, &gp);
            }

            /* Placeholder silhouette / initial */
            if (a->occupied && a->name[0] != L'\0') {
                initial[0] = a->name[0];
                initial[1] = L'\0';
            } else {
                initial[0] = L'?';
                initial[1] = L'\0';
            }
            ui_draw_text_rect(&pic_r, initial, UI_COL_TEXT, 22, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    has_uid = (a->occupied && a->user_id[0] != L'\0' && wcscmp(a->user_id, L"-") != 0) ? 1 : 0;

    if (a->is_self) {
        int pad10 = ui_dp(10);
        int text_w = box.w - pic_r.w - ui_dp(30);
        if (has_uid) {
            name_r = ui_rect_make(pic_r.x + pic_r.w + pad10, box.y + ui_dp(10),
                                  text_w, ui_dp(22));
            uid_r  = ui_rect_make(pic_r.x + pic_r.w + pad10, box.y + ui_dp(33),
                                  text_w, ui_dp(16));
            role_r = ui_rect_make(pic_r.x + pic_r.w + pad10, box.y + ui_dp(52),
                                  text_w, ui_dp(22));
        } else {
            name_r = ui_rect_make(pic_r.x + pic_r.w + pad10, box.y + ui_dp(12),
                                  text_w, ui_dp(24));
            uid_r  = ui_rect_make(0, 0, 0, 0);
            role_r = ui_rect_make(pic_r.x + pic_r.w + pad10, box.y + ui_dp(40),
                                  text_w, ui_dp(22));
        }
    } else {
        int pad6 = ui_dp(6);
        int text_w = box.w - pad6 * 2;
        if (has_uid) {
            name_r = ui_rect_make(box.x + pad6, pic_r.y + pic_r.h + ui_dp(4),
                                  text_w, ui_dp(20));
            uid_r  = ui_rect_make(box.x + pad6, name_r.y + name_r.h,
                                  text_w, ui_dp(15));
            role_r = ui_rect_make(box.x + pad6, uid_r.y + uid_r.h + ui_dp(2),
                                  text_w, ui_dp(20));
        } else {
            name_r = ui_rect_make(box.x + pad6, pic_r.y + pic_r.h + pad6,
                                  text_w, ui_dp(22));
            uid_r  = ui_rect_make(0, 0, 0, 0);
            role_r = ui_rect_make(box.x + pad6, pic_r.y + pic_r.h + ui_dp(30),
                                  text_w, ui_dp(22));
        }
    }

    ui_draw_text_rect(&name_r,
                      a->occupied ? a->name : L"空位等待",
                      a->occupied ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      16, 1,
                      (a->is_self ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (has_uid) {
        wchar_t uid_buf[DDZ_USER_ID_LEN + 8];
        swprintf(uid_buf, DDZ_USER_ID_LEN + 8, L"ID:%ls", a->user_id);
        ui_draw_text_rect(&uid_r, uid_buf, UI_COL_TEXT_MUTED,
                          a->is_self ? 12 : 11, 0,
                          (a->is_self ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    if (a->occupied) {
        const wchar_t* rtxt = L"已就座";
        COLORREF rcol = UI_COL_TEXT_MUTED;
        if (a->role_known) {
            rtxt = a->is_landlord ? L"[地主]" : L"[农民]";
            rcol = a->is_landlord ? UI_COL_ACCENT : RGB(120, 214, 164);
        }
        ui_draw_text_rect(&role_r, rtxt, rcol, 14, 1,
                          (a->is_self ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE);
    }

    /* Card count and <= 5 warning badge for opponents */
    if (!a->is_self && a->occupied && a->show_count && a->card_count > 0) {
        wchar_t cnt_buf[32];
        int badge_h = ui_dp(22);
        int pad8 = ui_dp(8);
        UiRect cnt_r = ui_rect_make(box.x + pad8, box.y + box.h - ui_dp(30),
                                    box.w - pad8 * 2, badge_h);
        int low_warn = (!a->no_low_warn && a->card_count <= 5) ? 1 : 0;
        COLORREF cnt_fill = low_warn ? UI_COL_DANGER : RGB(30, 56, 44);
        COLORREF cnt_bdr = low_warn ? UI_COL_ACCENT : RGB(68, 112, 88);

        ui_draw_panel_box(&cnt_r, cnt_fill, cnt_bdr, 8);
        if (glow_alpha > 0.001f) {
            WidgetGlowParams gp;
            widget_glow_params_init(&gp, glow_alpha);
            gp.corner_r = ui_dp(4);
            gp.inclusive_end = 1;
            gp.radius = glow_rad;
            gp.match_count = low_warn ? 1 : 2;
            gp.match_cols[0] = cnt_fill;
            gp.match_cols[1] = cnt_bdr;
            widget_glow_apply_rect(&cnt_r, a->hover.hover_x, a->hover.hover_y, &gp);
        }

        if (low_warn) {
            swprintf(cnt_buf, 32, L"! 剩 %d 张", a->card_count);
            ui_draw_text_rect(&cnt_r, cnt_buf, RGB(255, 250, 230), 14, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            swprintf(cnt_buf, 32, L"余 %d 张", a->card_count);
            ui_draw_text_rect(&cnt_r, cnt_buf, UI_COL_TEXT, 14, 0,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    /* Post-game rematch request badge for opponents */
    if (!a->is_self && a->occupied && !a->show_count && a->rematch_req) {
        int badge_h = ui_dp(22);
        int pad8 = ui_dp(8);
        UiRect req_r = ui_rect_make(box.x + pad8, box.y + box.h - ui_dp(30),
                                    box.w - pad8 * 2, badge_h);
        COLORREF req_fill = RGB(54, 46, 22);
        COLORREF req_bdr = UI_COL_ACCENT;

        ui_draw_panel_box(&req_r, req_fill, req_bdr, 8);
        if (glow_alpha > 0.001f) {
            WidgetGlowParams gp;
            widget_glow_params_init(&gp, glow_alpha);
            gp.corner_r = ui_dp(4);
            gp.inclusive_end = 1;
            gp.radius = glow_rad;
            gp.match_count = 1;
            gp.match_cols[0] = req_fill;
            gp.match_cols[1] = req_bdr;
            widget_glow_apply_rect(&req_r, a->hover.hover_x, a->hover.hover_y, &gp);
        }

        ui_draw_text_rect(&req_r, L"申请再来一局", UI_COL_ACCENT_HOVER, 13, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}
