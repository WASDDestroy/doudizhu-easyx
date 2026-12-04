#ifndef DDZ_GUI_SETTINGS_STORE_H
#define DDZ_GUI_SETTINGS_STORE_H

#define DDZ_SETTINGS_MONITOR_DEV_CAP 64
#define DDZ_SETTINGS_AVATAR_PATH_CAP 512
#define DDZ_SETTINGS_USER_ID_CAP     32
#define DDZ_SETTINGS_RES_DIR_CAP     512

typedef struct {
    int  music_volume;    /* 0..100 */
    int  sfx_volume;      /* 0..100 */
    int  muted;           /* 0 or 1 */
    int  anim_enabled;    /* 0 or 1 */
    int  show_quick_messages; /* 0 or 1 (default 1) */
    int  fps_limit_idx;   /* 0=30, 1=60 (default), 2=120, 3=144, 4=follow monitor */
    int  screen_mode;     /* UiScreenMode: 0..2 */
    int  resolution_idx;  /* 0..(DISPLAY_RESOLUTION_COUNT-1) (DisplayResolutionPreset index) */
    int  monitor_idx;     /* -1 = auto (follow current window), 0..7 = explicit monitor */
    int  ui_scale_pct;    /* 75..150, step 5 (default 100) */
    char monitor_device[DDZ_SETTINGS_MONITOR_DEV_CAP];
    char avatar_path[DDZ_SETTINGS_AVATAR_PATH_CAP];
    char user_id[DDZ_SETTINGS_USER_ID_CAP];
    char res_dir[DDZ_SETTINGS_RES_DIR_CAP];
    int  res_policy;      /* 0=NONE, 1=OPTIONAL, 2=REQUIRED */
} AppSettings;

void settings_store_defaults(AppSettings* s);
void settings_store_sanitize(AppSettings* s);
int  settings_store_load(AppSettings* s);
int  settings_store_save(const AppSettings* s);
int  settings_store_load_file(AppSettings* s, const char* path);
int  settings_store_save_file(const AppSettings* s, const char* path);

#endif /* DDZ_GUI_SETTINGS_STORE_H */
