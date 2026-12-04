#ifndef DDZ_WIDGETS_CHECKBOX_H
#define DDZ_WIDGETS_CHECKBOX_H

#include "widget_glow.h"
#include "widget_types.h"

typedef struct {
    UiRect           rect;
    wchar_t          label[64];
    int              checked;
    int              enabled;
    WidgetHoverState hover;
} WidgetCheckbox;

void widget_checkbox_init(WidgetCheckbox* c, UiRect rect, const wchar_t* label, int checked);
int  widget_checkbox_handle(WidgetCheckbox* c, const ExMessage* msg);
void widget_checkbox_draw(const WidgetCheckbox* c);

#endif /* DDZ_WIDGETS_CHECKBOX_H */
