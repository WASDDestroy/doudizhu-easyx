#ifndef DDZ_WIDGETS_HAND_H
#define DDZ_WIDGETS_HAND_H

#include "widget_types.h"
#include "ddz_protocol.h"

typedef struct {
    UiRect area;
    int    cards[DDZ_MAX_HAND];
    int    count;
    int    selected[DDZ_MAX_HAND];
    int    sort_mode; /* 0: 点数降序, 1: 牌型分组 */
    int    is_bomb_selected;
    int    is_rocket_selected;
} WidgetHand;

void widget_hand_init(WidgetHand* h, UiRect area);
void widget_hand_set_area(WidgetHand* h, UiRect area);
void widget_hand_set_cards(WidgetHand* h, const int* cards, int count);
void widget_hand_toggle_sort(WidgetHand* h);
void widget_hand_clear_selection(WidgetHand* h);
void widget_hand_select_cards(WidgetHand* h, const int* cards, int count);
int  widget_hand_get_selected(const WidgetHand* h, int* out, int cap);
int  widget_hand_handle(WidgetHand* h, const ExMessage* msg);
void widget_hand_draw(const WidgetHand* h);

#endif /* DDZ_WIDGETS_HAND_H */
