#ifndef DDZ_WIDGETS_TEXTVIEW_H
#define DDZ_WIDGETS_TEXTVIEW_H

#include "widget_types.h"

typedef struct {
    UiRect   rect;
    wchar_t  text[256];
    int      font_size;
    int      bold;
    COLORREF color;
    UINT     align;
} WidgetTextView;

void widget_textview_init(WidgetTextView* tv, UiRect rect, const wchar_t* text,
                          int font_size, int bold, COLORREF color, UINT align);
void widget_textview_set_text(WidgetTextView* tv, const wchar_t* text);
void widget_textview_draw(const WidgetTextView* tv);

#endif /* DDZ_WIDGETS_TEXTVIEW_H */
