#ifndef DDZ_WIDGETS_SLIDER_H
#define DDZ_WIDGETS_SLIDER_H

#include "widget_types.h"

typedef struct {
    UiRect  rect;
    wchar_t label[64];
    int     min_val;
    int     max_val;
    int     value;
    int     step;
    wchar_t suffix[8];
    int     dragging;
    int     enabled;
} WidgetSlider;

void widget_slider_init(WidgetSlider* s, UiRect rect, const wchar_t* label,
                        int min_val, int max_val, int value);
void widget_slider_set_step(WidgetSlider* s, int step);
void widget_slider_set_suffix(WidgetSlider* s, const wchar_t* suffix);
int  widget_slider_handle(WidgetSlider* s, const ExMessage* msg);
void widget_slider_draw(const WidgetSlider* s);

#endif /* DDZ_WIDGETS_SLIDER_H */
