#ifndef DDZ_WIDGETS_AVATAR_H
#define DDZ_WIDGETS_AVATAR_H

#include "ddz_protocol.h"
#include "widget_glow.h"
#include "widget_types.h"

typedef struct {
    UiRect           rect;
    wchar_t          name[64];
    wchar_t          user_id[DDZ_USER_ID_LEN];
    int              occupied;
    int              is_landlord;
    int              role_known;
    int              is_self;
    int              is_turn;
    int              card_count;
    int              show_count;
    int              no_low_warn;
    int              rematch_req;
    int              avatar_seed;
    int              avatar_slot;
    WidgetHoverState hover;
} WidgetAvatar;

void widget_avatar_init(WidgetAvatar* a, UiRect rect, int is_self, int avatar_seed);
void widget_avatar_set_user_id(WidgetAvatar* a, const wchar_t* uid);
void widget_avatar_handle(WidgetAvatar* a, const ExMessage* msg);
void widget_avatar_draw(const WidgetAvatar* a);

#endif /* DDZ_WIDGETS_AVATAR_H */
