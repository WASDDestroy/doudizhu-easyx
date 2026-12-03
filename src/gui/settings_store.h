#ifndef DDZ_GUI_SETTINGS_STORE_H
#define DDZ_GUI_SETTINGS_STORE_H

typedef struct {
    int music_volume;    /* 0..100 */
    int sfx_volume;      /* 0..100 */
    int muted;           /* 0 or 1 */
    int anim_enabled;    /* 0 or 1 */
    int screen_mode;     /* UiScreenMode: 0..2 */
    int resolution_idx;  /* 0..3 (UiResolutionPreset index) */
} AppSettings;

void settings_store_defaults(AppSettings* s);
void settings_store_sanitize(AppSettings* s);
int  settings_store_load(AppSettings* s);
int  settings_store_save(const AppSettings* s);
int  settings_store_load_file(AppSettings* s, const char* path);
int  settings_store_save_file(const AppSettings* s, const char* path);

#endif /* DDZ_GUI_SETTINGS_STORE_H */
