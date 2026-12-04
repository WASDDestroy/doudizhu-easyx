#include "widget_textview.h"

#include <wchar.h>

void widget_textview_init(WidgetTextView* tv, UiRect rect, const wchar_t* text,
                          int font_size, int bold, COLORREF color, UINT align)
{
    if (!tv) return;
    tv->rect = rect;
    tv->font_size = (font_size > 0) ? font_size : 18;
    tv->bold = bold;
    tv->color = color;
    tv->align = align;
    widget_textview_set_text(tv, text);
}

void widget_textview_set_text(WidgetTextView* tv, const wchar_t* text)
{
    if (!tv) return;
    if (text) {
        wcsncpy(tv->text, text, 255);
        tv->text[255] = L'\0';
    } else {
        tv->text[0] = L'\0';
    }
}

void widget_textview_draw(const WidgetTextView* tv)
{
    if (!tv) return;
    ui_draw_text_rect(&tv->rect, tv->text, tv->color, tv->font_size,
                      tv->bold, tv->align);
}
