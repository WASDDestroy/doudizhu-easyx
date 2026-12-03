#ifndef DDZ_WIDGETS_BUTTON_H
#define DDZ_WIDGETS_BUTTON_H

#include "widget_types.h"

typedef struct {
    UiRect  rect;
    wchar_t label[64];
    int     enabled;
    int     visible;
    int     hovered;
    int     pressed;
    int     primary;
    int     hover_x;
    int     hover_y;
    int     has_hover_pos;
    float   hover_start_t;
    DWORD   hover_change_tick;
} WidgetButton;

void widget_button_init(WidgetButton* b, UiRect rect, const wchar_t* label, int primary);
void widget_button_set_label(WidgetButton* b, const wchar_t* label);
int  widget_button_handle(WidgetButton* b, const ExMessage* msg);
void widget_button_draw(const WidgetButton* b);
void widget_button_set_anim_enabled(int enabled);
int  widget_button_get_anim_enabled(void);

#endif /* DDZ_WIDGETS_BUTTON_H */
