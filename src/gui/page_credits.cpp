#include "page_credits.h"

#include <string.h>

enum
{
    ID_CRED_SUMMARY = 301,
    ID_CRED_BACK = 302
};

static void credits_right_draw(const UiRect *r, void *user)
{
    UiRect hdr_r = ui_rect_make(r->x + 28, r->y + 22, r->w - 56, 38);
    UiRect card1 = ui_rect_make(r->x + 28, r->y + 78, r->w - 56, 165);
    UiRect card2 = ui_rect_make(r->x + 28, r->y + 260, r->w - 56, r->h - 290);
    (void)user;

    if (card2.h < 180)
        card2.h = 180;

    ui_draw_text_rect(&hdr_r, L"迭代历史与架构说明", UI_COL_ACCENT, 26, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ui_draw_panel_box(&card2, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t2 = ui_rect_make(card2.x + 20, card2.y + 14, card2.w - 40, 28);
        UiRect b2 = ui_rect_make(card2.x + 20, card2.y + 48, card2.w - 40, card2.h - 62);
        ui_draw_text_rect(&t2, L"更新日志", UI_COL_ACCENT, 20, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b2,
                          L"2026.11.10 第一行代码，服务端协议和实现，GitHub 仓库建立\n"
                          L"2026.11.12 完成服务端，跑通冒烟测试和手敲协议\n"
                          L"2026.11.13 自制构建脚本，完成测试 UI 框架\n"
                          L"2026.11.14 Bot 逻辑实现，只负责压牌，不记牌不打配合不凑大牌\n"
                          L"2026.11.16 UI 脚手架和示例小组件\n"
                          L"2026.11.18 游戏本体，没有动画和音乐，真人出牌后 Bot 秒跟\n"
                          L"2026.11.19 初步可用的游戏主页面，支持开始游戏和导航到空致谢页、\n设置页，或者退出游戏\n"
                          L"2026.11.20 示例设置页面，展示 Slider 和 Dropdown 组件\n"
                          L"2026.11.21 主视觉图、牌面牌背图片、多人游戏查找/创建房间界面\n"
                          L"2026.11.23 正式启用版本控制，优化构建脚本 GCC 解析\n"
                          L"2026.11.24 Beta 1，具备界面美术和完整游戏流程的版本\n"
                          L"2026.11.26 添加牌堆选中动画，继续修复构建脚本，飞机牌型\n"
                          L"2026.11.27 四带二牌型\n"
                          L"2026.11.28 出牌动画，Lint 规则\n"
                          L"2026.12.03 为音乐音效、视频设置接线，v2 按钮组件，修复中文显示、\nUI 阻塞 Bug，新增房间扫描，黑箱测试，首个发布候选版本\n"
                          L"2026.12.04 高光算法公共化、全组件共享高光质感、暂停菜单、高帧率模式、更多屏幕尺寸适配、构建加速，发布候选 2\n",
                          UI_COL_TEXT, 32, 0, DT_LEFT | DT_TOP);
    }

    ui_draw_panel_box(&card1, UI_COL_PANEL_ALT, UI_COL_BORDER, 12);
    {
        UiRect t1 = ui_rect_make(card1.x + 20, card1.y + 14, card1.w - 40, 28);
        UiRect b1 = ui_rect_make(card1.x + 20, card1.y + 48, card1.w - 40, 108);
        ui_draw_text_rect(&t1, L"斗地主 EasyX 客户端",
                          UI_COL_ACCENT, 20, 1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&b1,
                          L"• 客户端前端: 基于 EasyX 26.10.25，采用纯面向过程 C 风格结构与自由函数\n"
                          L"• 后端通信与规则: 复用项目既有 ddz_server / ddz_client / ddz_rules\n"
                          L"• 对战模式: 本地双机器人单人模式 & 局域网联机 (支持空位机器人补位)",
                          UI_COL_TEXT, 32, 0, DT_LEFT | DT_TOP);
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
                         32, 0, UI_COL_TEXT, DT_LEFT | DT_TOP | DT_WORDBREAK);
    widget_button_init(&pc->btn_back, zero, L"返回主菜单", 0);

    menu_scaffold_add_textview(&pc->sc, ID_CRED_SUMMARY, &pc->tv_summary, 384, 24);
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
