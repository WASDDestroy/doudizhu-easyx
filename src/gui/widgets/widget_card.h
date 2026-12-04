#ifndef DDZ_WIDGETS_CARD_H
#define DDZ_WIDGETS_CARD_H

#include "widget_types.h"
#include "ddz_protocol.h"

typedef enum {
    CARD_VIS_NORMAL         = 0,
    CARD_VIS_SELECTED_DIM   = 1,
    CARD_VIS_BOMB_HIGHLIGHT = 2,
    CARD_VIS_BACK           = 3
} CardVisualState;

void widget_card_draw(int card_id, int x, int y, int w, int h, int vis_state);
void widget_card_draw_ex(int card_id, int x, int y, int w, int h, int vis_state,
                         int glow_x, int glow_y, float glow_alpha);

int  widget_card_set_back_image(const wchar_t* wpath);
int  widget_card_set_face_image(int card_id, const wchar_t* wpath);
void widget_card_clear_custom_images(void);

#endif /* DDZ_WIDGETS_CARD_H */
