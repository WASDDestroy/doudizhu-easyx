#ifndef DDZ_WIDGETS_DROPDOWN_H
#define DDZ_WIDGETS_DROPDOWN_H

#include "widget_types.h"

#define WIDGET_DROPDOWN_MAX_OPTS 16

typedef struct {
    UiRect         rect;
    wchar_t        label[64];
    const wchar_t* options[WIDGET_DROPDOWN_MAX_OPTS];
    int            option_count;
    int            selected;
    int            expanded;
    int            hovered;
    int            hover_idx;
    int            enabled;
    int            hover_x;
    int            hover_y;
    int            has_hover_pos;
    float          hover_start_t;
    DWORD          hover_change_tick;
    float          item_hover_start_t[WIDGET_DROPDOWN_MAX_OPTS];
    DWORD          item_hover_change_tick[WIDGET_DROPDOWN_MAX_OPTS];
    int            item_hover_x[WIDGET_DROPDOWN_MAX_OPTS];
    int            item_hover_y[WIDGET_DROPDOWN_MAX_OPTS];
} WidgetDropdown;

void widget_dropdown_init(WidgetDropdown* d, UiRect rect, const wchar_t* label,
                          const wchar_t* const* options, int option_count, int selected);

/* Returns: 1 if selection changed, 2 if click was consumed without change, 0 otherwise */
int  widget_dropdown_handle(WidgetDropdown* d, const ExMessage* msg);

void widget_dropdown_draw_base(const WidgetDropdown* d);
void widget_dropdown_draw_popup(const WidgetDropdown* d);

#endif /* DDZ_WIDGETS_DROPDOWN_H */
