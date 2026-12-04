#ifndef DDZ_WIDGETS_TIMER_H
#define DDZ_WIDGETS_TIMER_H

#include "widget_glow.h"
#include "widget_types.h"

typedef struct {
    UiRect           rect;
    int              seconds_left;
    int              active;
    DWORD            last_tick;
    WidgetHoverState hover;
} WidgetTimer;

void widget_timer_init(WidgetTimer* t, UiRect rect);
void widget_timer_start(WidgetTimer* t, int seconds);
void widget_timer_stop(WidgetTimer* t);
void widget_timer_tick(WidgetTimer* t);
void widget_timer_handle(WidgetTimer* t, const ExMessage* msg);
void widget_timer_draw(const WidgetTimer* t);

#endif /* DDZ_WIDGETS_TIMER_H */
