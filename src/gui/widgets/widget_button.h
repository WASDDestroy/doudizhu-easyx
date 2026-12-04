#ifndef DDZ_WIDGETS_BUTTON_H
#define DDZ_WIDGETS_BUTTON_H

#include "widget_glow.h"
#include "widget_types.h"

typedef struct {
    UiRect           rect;
    wchar_t          label[64];
    int              enabled;
    int              visible;
    int              pressed;
    int              primary;
    WidgetHoverState hover;
} WidgetButton;

void widget_button_init(WidgetButton* b, UiRect rect, const wchar_t* label, int primary);
void widget_button_set_label(WidgetButton* b, const wchar_t* label);
int  widget_button_handle(WidgetButton* b, const ExMessage* msg);
void widget_button_draw(const WidgetButton* b);

#endif /* DDZ_WIDGETS_BUTTON_H */
