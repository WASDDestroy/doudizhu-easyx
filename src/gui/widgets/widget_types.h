#ifndef DDZ_WIDGETS_TYPES_H
#define DDZ_WIDGETS_TYPES_H

#include "ui_common.h"

typedef enum {
    WIDGET_BUTTON   = 0,
    WIDGET_SLIDER   = 1,
    WIDGET_CHECKBOX = 2,
    WIDGET_TEXTVIEW  = 3,
    WIDGET_DROPDOWN  = 4,
    WIDGET_PACK_LIST = 5
} WidgetKind;

#define WIDGET_RADIUS 8

#endif /* DDZ_WIDGETS_TYPES_H */
