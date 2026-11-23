#include "page_credits.h"

#include <string.h>

enum {
    ID_CRED_SUMMARY = 301,
    ID_CRED_BACK    = 302
};

static void credits_right_draw(const UiRect* r, void* user)
{
    UiRect hdr_r = ui_rect_make(r->x + 28, r->y + 22, r->w - 56, 38);
    UiRect card1 = ui_rect_make(r->x + 28, r->y + 78, r->w - 56, 165);
    UiRect card2 = ui_rect_make(r->x + 28, r->y + 260, r->w - 56, r->h - 290);
    (void)user;

    if (card2.h < 180) card2.h = 180;

    ui_draw_text_rect(&hdr_r, L"制作人员与架构说明", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ui_draw_panel_box(&card1, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t1 = ui_rect_make(card1.x + 20, card1.y + 14, card1.w - 40, 28);
        UiRect b1 = ui_rect_make(card1.x + 20, card1.y + 48, card1.w - 40, 108);
        ui_draw_text_rect(&t1, L"斗地主 EasyX 客户端 (dev-backup 分支)",
                          UI_COL_ACCENT, 20, 1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b1,
                          L"• 客户端前端: 基于 EasyX 26.10.25，采用纯面向过程 C 风格结构与自由函数\n"
                          L"• 后端通信与规则: 复用项目既有 ddz_server / ddz_client / ddz_rules\n"
                          L"• 对战模式: 本地双机器人单人模式 & 局域网联机 (支持空位机器人补位)",
                          UI_COL_TEXT, 16, 0, DT_LEFT | DT_TOP);
    }

    ui_draw_panel_box(&card2, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t2 = ui_rect_make(card2.x + 20, card2.y + 14, card2.w - 40, 28);
        UiRect b2 = ui_rect_make(card2.x + 20, card2.y + 48, card2.w - 40, card2.h - 62);
        ui_draw_text_rect(&t2, L"模块职责划分", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b2,
                          L"1. widgets 组件包 (src/gui/widgets/): Button / Slider / Checkbox / TextView /\n"
                          L"   Dropdown / Card / Hand / Avatar / Timer 可复用基础控件\n"
                          L"2. 菜单设置脚手架 (scaffold_menu): 左侧组件槽位 + 右侧自定义页面\n"
                          L"3. 牌局脚手架 (scaffold_game): 牌桌背景、底牌、左右占位头像、手牌与中央操作区\n"
                          L"4. 服务端与规则层 (src/server/ & src/rules/): 牌型识别、压制判定与 TCP 同步",
                          UI_COL_TEXT, 16, 0, DT_LEFT | DT_TOP);
    }
}

void page_credits_init(PageCredits* pc, int win_w, int win_h)
{
    UiRect zero = ui_rect_make(0, 0, 100, 40);
    if (!pc) return;
    memset(pc, 0, sizeof(*pc));

    menu_scaffold_init(&pc->sc, L"制作人员列表", L"项目信息与开发分工");
    widget_textview_init(&pc->tv_summary, zero,
                         L"本客户端全程禁用 STL、面向对象、模板与泛型。\n\n"
                         L"所有界面均基于 widgets 组件包与双脚手架搭建。",
                         16, 0, UI_COL_TEXT, DT_LEFT | DT_TOP | DT_WORDBREAK);
    widget_button_init(&pc->btn_back, zero, L"返回主菜单", 0);

    menu_scaffold_add_textview(&pc->sc, ID_CRED_SUMMARY, &pc->tv_summary, 110, 24);
    menu_scaffold_add_button(&pc->sc, ID_CRED_BACK, &pc->btn_back, 46, 0);
    menu_scaffold_set_right(&pc->sc, credits_right_draw, NULL, NULL);

    page_credits_layout(pc, win_w, win_h);
}

void page_credits_layout(PageCredits* pc, int win_w, int win_h)
{
    if (!pc) return;
    menu_scaffold_layout(&pc->sc, win_w, win_h);
}

CreditsAction page_credits_handle(PageCredits* pc, const ExMessage* msg)
{
    int id = 0;
    if (!pc || !msg) return CREDITS_ACT_NONE;
    if (menu_scaffold_handle(&pc->sc, msg, &id)) {
        if (id == ID_CRED_BACK) return CREDITS_ACT_BACK;
    }
    return CREDITS_ACT_NONE;
}

void page_credits_draw(const PageCredits* pc)
{
    if (!pc) return;
    menu_scaffold_draw(&pc->sc);
}
