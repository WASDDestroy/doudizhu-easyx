#include "widget_avatar.h"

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
    wcsncpy(a->name, L"等待入座", 63);
    a->name[63] = L'\0';
}

void widget_avatar_draw(const WidgetAvatar* a)
{
    UiRect box;
    UiRect pic_r;
    UiRect name_r;
    UiRect role_r;
    COLORREF border_col;
    COLORREF fill_col;
    wchar_t initial[2];

    if (!a) return;

    box = a->rect;
    fill_col = a->occupied ? RGB(24, 42, 34) : RGB(22, 32, 28);
    border_col = a->is_turn ? UI_COL_ACCENT : RGB(64, 98, 80);

    setfillcolor(fill_col);
    setlinecolor(border_col);
    setlinestyle(PS_SOLID, a->is_turn ? 2 : 1);
    fillroundrect(box.x, box.y, box.x + box.w, box.y + box.h, 10, 10);

    /* Placeholder avatar square */
    {
        int sz = (box.h >= 120) ? 54 : 46;
        int px = box.x + (box.w - sz) / 2;
        int py = box.y + 10;
        if (a->is_self) {
            px = box.x + 12;
            py = box.y + (box.h - sz) / 2;
        }
        pic_r = ui_rect_make(px, py, sz, sz);
        ui_draw_panel_box(&pic_r,
                          a->occupied ? avatar_palette(a->avatar_seed) : RGB(48, 56, 64),
                          a->is_landlord ? UI_COL_ACCENT : RGB(180, 200, 190),
                          12);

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

    if (a->is_self) {
        name_r = ui_rect_make(pic_r.x + pic_r.w + 10, box.y + 12,
                              box.w - pic_r.w - 30, 24);
        role_r = ui_rect_make(pic_r.x + pic_r.w + 10, box.y + 40,
                              box.w - pic_r.w - 30, 22);
    } else {
        name_r = ui_rect_make(box.x + 6, pic_r.y + pic_r.h + 6, box.w - 12, 22);
        role_r = ui_rect_make(box.x + 6, pic_r.y + pic_r.h + 30, box.w - 12, 22);
    }

    ui_draw_text_rect(&name_r,
                      a->occupied ? a->name : L"空位等待",
                      a->occupied ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      16, 1,
                      (a->is_self ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (a->occupied) {
        const wchar_t* rtxt = L"占位头像";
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
        UiRect cnt_r = ui_rect_make(box.x + 8, box.y + box.h - 30, box.w - 16, 22);
        if (!a->no_low_warn && a->card_count <= 5) {
            swprintf(cnt_buf, 32, L"! 剩 %d 张", a->card_count);
            ui_draw_panel_box(&cnt_r, UI_COL_DANGER, UI_COL_ACCENT, 8);
            ui_draw_text_rect(&cnt_r, cnt_buf, RGB(255, 250, 230), 14, 1,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            swprintf(cnt_buf, 32, L"余 %d 张", a->card_count);
            ui_draw_panel_box(&cnt_r, RGB(30, 56, 44), RGB(68, 112, 88), 8);
            ui_draw_text_rect(&cnt_r, cnt_buf, UI_COL_TEXT, 14, 0,
                              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}
