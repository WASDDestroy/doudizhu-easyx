#ifndef DDZ_GUI_APP_STATE_H
#define DDZ_GUI_APP_STATE_H

#include "ddz_protocol.h"
#include "ddz_server.h"
#include "ddz_client.h"
#include "ui_common.h"

typedef enum {
    PAGE_MENU     = 0,
    PAGE_SETTINGS = 1,
    PAGE_CREDITS  = 2,
    PAGE_GAME     = 3
} PageId;

typedef struct {
    int music_volume;    /* 0..100 */
    int sfx_volume;      /* 0..100 */
    int muted;           /* 0 or 1 */
    int anim_quality;    /* 0..3 placeholder */
    int screen_mode;     /* UiScreenMode */
    int resolution_idx;  /* 0..3 placeholder */
} AppSettings;

typedef struct {
    char nick[DDZ_NICK_LEN];
    char host_ip[64];
    int  port;
    int  host_bot_count; /* 0..2 bots when hosting LAN */
} LanConfig;

typedef struct {
    PageId      current_page;
    int         running;
    int         win_w;
    int         win_h;
    AppSettings settings;
    LanConfig   lan;
    DdzServer*  local_server;
    DdzClient*  client;
    int         is_hosting_lan;
    int         server_port;
} AppState;

#endif /* DDZ_GUI_APP_STATE_H */
