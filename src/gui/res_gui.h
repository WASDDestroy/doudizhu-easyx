#ifndef DDZ_GUI_RES_GUI_H
#define DDZ_GUI_RES_GUI_H

#include "ui_common.h"
#include "ddz_client.h"
#include "settings_store.h"
#include "widgets/widget_button.h"

#include <stdint.h>

/* ============================================================================
 *  res_gui.h -- Session theme resource applicator, folder picker helper,
 *               formatting utilities, and pre-JOIN Download Progress Modal.
 * ========================================================================== */

/* Clears previous overrides and applies all ready resources from cli
   (audio.bgm, audio.sfx.<name>, table.bg, cards.back, cards.<0..53>). */
void           res_gui_apply_from_client(DdzClient* cli);

/* Clears previous overrides and applies locally loaded resource packs
   (high-to-low priority in settings->res_packs) for menu/preview audio & cards. */
void           res_gui_apply_local_packs(const AppSettings* settings);

/* Clears previous overrides and applies session resources:
   if allow_local_fallback != 0, applies local packs first as fallback layer,
   then applies server-synced resources from cli on top so server always wins. */
void           res_gui_apply_session(DdzClient* cli,
                                     const AppSettings* settings,
                                     int allow_local_fallback);

/* Restores built-in BGM, SFX, vector cards, and green felt table background. */
void           res_gui_reset_defaults(void);

/* Pure-C Win32 SHBrowseForFolderW directory picker dialog.
   Returns 1 on selection (writes path to out_path), 0 if cancelled/failed. */
int            res_gui_pick_dir_dialog(const wchar_t* title,
                                       wchar_t* out_path, int out_cap);

/* Formats a byte count into human-readable B / KB / MB string. */
void           res_gui_format_bytes(uint64_t bytes, wchar_t* out, int cap);

/* Returns concise Chinese label for DdzResPolicy. */
const wchar_t* res_gui_policy_label_zh(int policy);

/* ------------------------------------------- Modal Download Progress Overlay */

typedef struct {
    UiRect         panel_rect;
    WidgetButton   btn_cancel;
    DdzResProgress progress;
    wchar_t        target_host[96];
    int            target_port;
    int            has_progress;
    DWORD          open_tick;
} ResDownloadModal;

void res_modal_init(ResDownloadModal* m, int win_w, int win_h);
void res_modal_layout(ResDownloadModal* m, int win_w, int win_h);
void res_modal_reset(ResDownloadModal* m, const char* host, int port);
void res_modal_update(ResDownloadModal* m, DdzClient* cli);

/* Handles input while modal is visible. Returns 1 if user cancelled (Cancel/ESC). */
int  res_modal_handle(ResDownloadModal* m, const ExMessage* msg);
void res_modal_draw(const ResDownloadModal* m);

#endif /* DDZ_GUI_RES_GUI_H */
