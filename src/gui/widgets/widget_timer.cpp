#include "widget_timer.h"

#include <stdio.h>
#include <wchar.h>

void widget_timer_init(WidgetTimer* t, UiRect rect)
{
    if (!t) return;
    t->rect = rect;
    t->seconds_left = 0;
    t->active = 0;
    t->last_tick = 0;
}

void widget_timer_start(WidgetTimer* t, int seconds)
{
    if (!t) return;
    t->seconds_left = (seconds > 0) ? seconds : 0;
    t->active = 1;
    t->last_tick = GetTickCount();
}

void widget_timer_stop(WidgetTimer* t)
{
    if (!t) return;
    t->active = 0;
}

void widget_timer_tick(WidgetTimer* t)
{
    DWORD now;
    DWORD elapsed;
    if (!t || !t->active || t->seconds_left <= 0) return;

    now = GetTickCount();
    elapsed = now - t->last_tick;
    if (elapsed >= 1000) {
        int dec = (int)(elapsed / 1000);
        t->last_tick += (DWORD)(dec * 1000);
        t->seconds_left -= dec;
        if (t->seconds_left < 0) t->seconds_left = 0;
    }
}

void widget_timer_draw(const WidgetTimer* t)
{
    wchar_t buf[16];
    int cx, cy, r;
    COLORREF fill_col;
    COLORREF bdr_col;
    COLORREF txt_col;

    if (!t || !t->active) return;

    cx = t->rect.x + t->rect.w / 2;
    cy = t->rect.y + t->rect.h / 2;
    r = (t->rect.w < t->rect.h ? t->rect.w : t->rect.h) / 2;
    if (r < 16) r = 16;

    if (t->seconds_left <= 5) {
        fill_col = RGB(145, 32, 42);
        bdr_col = RGB(255, 110, 110);
        txt_col = RGB(255, 240, 220);
    } else {
        fill_col = RGB(28, 46, 62);
        bdr_col = UI_COL_ACCENT;
        txt_col = UI_COL_ACCENT_HOVER;
    }

    setfillcolor(fill_col);
    setlinecolor(bdr_col);
    setlinestyle(PS_SOLID, 2);
    fillcircle(cx, cy, r);

    swprintf(buf, 16, L"%d", t->seconds_left);
    ui_draw_text_rect(&t->rect, buf, txt_col, 20, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
