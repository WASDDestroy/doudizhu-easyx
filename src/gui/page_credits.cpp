#include "page_credits.h"

#include <string.h>

enum
{
    ID_CRED_SUMMARY = 301,
    ID_CRED_BACK = 302
};

static void credits_right_draw(const UiRect *r, void *user)
{
    int pad28 = ui_dp(28);
    int pad20 = ui_dp(20);
    int compact = (ui_px_to_dp(r->h) < 520) ? 1 : 0;
    UiRect hdr_r = ui_rect_make(r->x + pad28, r->y + ui_dp(compact ? 14 : 22),
                                r->w - pad28 * 2, ui_dp(38));
    int c1_y = r->y + ui_dp(compact ? 58 : 78);
    int c1_h = ui_dp(compact ? 118 : 148);
    int c2_y = c1_y + c1_h + ui_dp(14);
    int c2_h = (r->y + r->h - ui_dp(compact ? 18 : 28)) - c2_y;
    UiRect card1 = ui_rect_make(r->x + pad28, c1_y, r->w - pad28 * 2, c1_h);
    UiRect card2 = ui_rect_make(r->x + pad28, c2_y, r->w - pad28 * 2,
                                (c2_h > ui_dp(140)) ? c2_h : ui_dp(140));
    (void)user;

    ui_draw_text_rect(&hdr_r, L"迭代历史与架构说明", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ui_draw_panel_box(&card1, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t1 = ui_rect_make(card1.x + pad20, card1.y + ui_dp(12),
                                 card1.w - pad20 * 2, ui_dp(26));
        UiRect b1 = ui_rect_make(card1.x + pad20, card1.y + ui_dp(42),
                                 card1.w - pad20 * 2, card1.h - ui_dp(50));
        ui_draw_text_rect(&t1, L"斗地主 EasyX 客户端",
                          UI_COL_ACCENT, 20, 1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b1,
                          L"• 客户端前端: 基于 EasyX 26.10.25，采用纯面向过程 C 风格结构与自由函数\n"
                          L"• 后端通信与规则: 复用项目既有 ddz_server / ddz_client / ddz_rules\n"
                          L"• 对战模式: 本地双机器人单人模式 & 局域网联机 (支持空位机器人补位)",
                          UI_COL_TEXT, 16, 0, DT_LEFT | DT_TOP | DT_WORDBREAK);
    }

    ui_draw_panel_box(&card2, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t2 = ui_rect_make(card2.x + pad20, card2.y + ui_dp(12),
                                 card2.w - pad20 * 2, ui_dp(26));
        UiRect b2 = ui_rect_make(card2.x + pad20, card2.y + ui_dp(42),
                                 card2.w - pad20 * 2, card2.h - ui_dp(50));
        ui_draw_text_rect(&t2, L"更新日志", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b2,
                          L"2026.11.10 第一行代码，服务端协议和实现，GitHub 仓库建立\n"
                          L"2026.11.12 完成服务端，跑通冒烟测试和手敲协议\n"
                          L"2026.11.13 自制构建脚本，完成测试 UI 框架\n"
                          L"2026.11.14 Bot 逻辑实现，只负责压牌，不记牌不打配合不凑大牌\n"
                          L"2026.11.16 UI 脚手架和示例小组件\n"
                          L"2026.11.18 游戏本体，没有动画和音乐，真人出牌后 Bot 秒跟\n"
                          L"2026.11.19 初步可用的游戏主页面，支持开始游戏和导航到致谢页、设置页\n"
                          L"2026.11.20 示例设置页面，展示 Slider 和 Dropdown 组件\n"
                          L"2026.11.21 主视觉图、牌面牌背图片、多人游戏查找/创建房间界面\n"
                          L"2026.11.23 正式启用版本控制，优化构建脚本 GCC 解析\n"
                          L"2026.11.24 Beta 1，具备界面美术和完整游戏流程的版本\n"
                          L"2026.11.26 添加牌堆选中动画，继续修复构建脚本，飞机牌型\n"
                          L"2026.11.27 四带二牌型\n"
                          L"2026.11.28 出牌动画，Lint 规则\n"
                          L"2026.12.03 为音乐音效、视频设置接线，v2 按钮组件，房间扫描，RC1\n"
                          L"2026.12.04 高光算法公共化、暂停菜单、高帧率模式、多分辨率适配，RC2\n"
                          L"2026.12.04 统一 DP 度量重构、Windows DPI 感知与 UI 放大比例支持",
                          UI_COL_TEXT, 14, 0, DT_LEFT | DT_TOP | DT_WORDBREAK);
    }
}

void page_credits_init(PageCredits *pc, int win_w, int win_h)
{
    UiRect zero = ui_rect_make(0, 0, 100, 40);
    if (!pc)
        return;
    memset(pc, 0, sizeof(*pc));

    menu_scaffold_init(&pc->sc, L"制作人员列表（排名不分先后）", L"CREDITS");
    widget_textview_init(&pc->tv_summary, zero,
                         L"刘星 - UI 脚手架和 v1 小组件\n\n"
                         L"刘恺丰 - 音乐音效、飞机连对钢板等扩展牌型\n\n"
                         L"陆灿 - 游戏主界面、牌堆动画、自动理牌\n\n"
                         L"程果 - v1 服务端和网络协议、v2 按钮小组件、架构\n\n",
                         17, 0, UI_COL_TEXT, DT_LEFT | DT_TOP | DT_WORDBREAK);
    widget_button_init(&pc->btn_back, zero, L"返回主菜单", 0);

    menu_scaffold_add_textview(&pc->sc, ID_CRED_SUMMARY, &pc->tv_summary, 300, 20);
    menu_scaffold_add_button(&pc->sc, ID_CRED_BACK, &pc->btn_back, 46, 0);
    menu_scaffold_set_right(&pc->sc, credits_right_draw, NULL, NULL);

    page_credits_layout(pc, win_w, win_h);
}

void page_credits_layout(PageCredits *pc, int win_w, int win_h)
{
    if (!pc)
        return;
    menu_scaffold_layout(&pc->sc, win_w, win_h);
}

CreditsAction page_credits_handle(PageCredits *pc, const ExMessage *msg)
{
    int id = 0;
    if (!pc || !msg)
        return CREDITS_ACT_NONE;
    if (menu_scaffold_handle(&pc->sc, msg, &id))
    {
        if (id == ID_CRED_BACK)
            return CREDITS_ACT_BACK;
    }
    return CREDITS_ACT_NONE;
}

void page_credits_draw(const PageCredits *pc)
{
    if (!pc)
        return;
    menu_scaffold_draw(&pc->sc);
}
