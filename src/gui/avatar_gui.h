#ifndef DDZ_GUI_AVATAR_GUI_H
#define DDZ_GUI_AVATAR_GUI_H

#include "ui_common.h"
#include "ddz_client.h"

enum {
    AVATAR_SLOT_LOCAL  = 0,
    AVATAR_SLOT_SEAT_0 = 1,
    AVATAR_SLOT_SEAT_1 = 2,
    AVATAR_SLOT_SEAT_2 = 3,
    AVATAR_SLOT_COUNT  = 4
};

void        avatar_gui_init(void);
void        avatar_gui_shutdown(void);

int         avatar_gui_load_local_file(const wchar_t* wpath, wchar_t* err_buf, int err_cap);
void        avatar_gui_clear_local(void);
int         avatar_gui_has_local_custom(void);
const char* avatar_gui_local_b64(void);

void        avatar_gui_sync_seat_from_client(int seat, DdzClient* cli);
void        avatar_gui_clear_seat(int seat);
void        avatar_gui_clear_all_seats(void);
int         avatar_gui_slot_valid(int slot);

int         avatar_gui_pick_file_dialog(wchar_t* out_path, int out_cap);
int         avatar_gui_draw_slot(int slot, const UiRect* rect, int corner_r_dp);
void        avatar_gui_draw_preview_box(int slot, const UiRect* rect,
                                        const wchar_t* fallback_name, int seed,
                                        COLORREF border_col, int corner_r_dp);

#endif /* DDZ_GUI_AVATAR_GUI_H */
