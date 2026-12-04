#include "settings_store.h"
#include "display_monitor.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int g_user_id_seq = 0;

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int is_valid_user_id(const char* id)
{
    int i;
    if (!id || id[0] == '\0') return 0;
    for (i = 0; id[i] != '\0'; ++i) {
        unsigned char ch = (unsigned char)id[i];
        if (i >= DDZ_SETTINGS_USER_ID_CAP - 1) return 0;
        if (ch < 0x21u || ch > 0x7Eu) return 0;
    }
    return 1;
}

static void generate_user_id(char* out, int cap)
{
    unsigned int seed;
    if (!out || cap <= 0) return;
    if (cap < 10) {
        out[0] = '\0';
        return;
    }
    ++g_user_id_seq;
    seed = (unsigned int)GetTickCount() ^
           ((unsigned int)GetCurrentProcessId() * 2654435761u) ^
           (g_user_id_seq * 2246822519u);
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    if (seed == 0u) seed = 0x5A5A5A5Au;
    snprintf(out, (size_t)cap, "U%08X", seed);
    out[cap - 1] = '\0';
}

static char* trim_inplace(char* str)
{
    size_t len;
    while (*str == ' ' || *str == '\t' || *str == '\r' || *str == '\n') {
        ++str;
    }
    len = strlen(str);
    while (len > 0) {
        char ch = str[len - 1];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            str[len - 1] = '\0';
            --len;
        } else {
            break;
        }
    }
    return str;
}

static int resolve_default_path(wchar_t* out, int cap)
{
    DWORD n;
    int i;
    int last_sep = -1;
    const wchar_t* fname = L"ddz_settings.ini";
    size_t fname_len = 16;

    if (!out || cap <= 0) return 0;
    out[0] = L'\0';

    n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    if (n == 0 || n >= (DWORD)cap) {
        if ((size_t)cap > fname_len) {
            memcpy(out, fname, (fname_len + 1) * sizeof(wchar_t));
            return 1;
        }
        return 0;
    }

    for (i = 0; i < (int)n; ++i) {
        if (out[i] == L'\\' || out[i] == L'/') {
            last_sep = i;
        }
    }

    if (last_sep >= 0) {
        int dir_len = last_sep + 1;
        if (dir_len + (int)fname_len >= cap) return 0;
        memcpy(out + dir_len, fname, (fname_len + 1) * sizeof(wchar_t));
    } else {
        if ((int)fname_len >= cap) return 0;
        memcpy(out, fname, (fname_len + 1) * sizeof(wchar_t));
    }
    return 1;
}

static void load_from_stream(FILE* fp, AppSettings* s)
{
    char line[1024];
    while (fgets(line, sizeof(line), fp) != NULL) {
        char* p = trim_inplace(line);
        char* eq;
        char* key;
        char* val;
        if (p[0] == '\0' || p[0] == '#' || p[0] == ';') continue;
        eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        key = trim_inplace(p);
        val = trim_inplace(eq + 1);
        if (val[0] == '\0') continue;

        if (strcmp(key, "music_volume") == 0) {
            s->music_volume = atoi(val);
        } else if (strcmp(key, "sfx_volume") == 0) {
            s->sfx_volume = atoi(val);
        } else if (strcmp(key, "muted") == 0) {
            s->muted = atoi(val);
        } else if (strcmp(key, "anim_enabled") == 0) {
            s->anim_enabled = atoi(val);
        } else if (strcmp(key, "show_quick_messages") == 0) {
            s->show_quick_messages = atoi(val);
        } else if (strcmp(key, "fps_limit_idx") == 0) {
            s->fps_limit_idx = atoi(val);
        } else if (strcmp(key, "screen_mode") == 0) {
            s->screen_mode = atoi(val);
        } else if (strcmp(key, "resolution_idx") == 0) {
            s->resolution_idx = atoi(val);
        } else if (strcmp(key, "monitor_idx") == 0) {
            s->monitor_idx = atoi(val);
        } else if (strcmp(key, "ui_scale_pct") == 0) {
            s->ui_scale_pct = atoi(val);
        } else if (strcmp(key, "monitor_device") == 0) {
            strncpy(s->monitor_device, val, DDZ_SETTINGS_MONITOR_DEV_CAP - 1);
            s->monitor_device[DDZ_SETTINGS_MONITOR_DEV_CAP - 1] = '\0';
        } else if (strcmp(key, "avatar_path") == 0) {
            strncpy(s->avatar_path, val, DDZ_SETTINGS_AVATAR_PATH_CAP - 1);
            s->avatar_path[DDZ_SETTINGS_AVATAR_PATH_CAP - 1] = '\0';
        } else if (strcmp(key, "user_id") == 0) {
            strncpy(s->user_id, val, DDZ_SETTINGS_USER_ID_CAP - 1);
            s->user_id[DDZ_SETTINGS_USER_ID_CAP - 1] = '\0';
        } else if (strcmp(key, "res_dir") == 0) {
            strncpy(s->res_dir, val, DDZ_SETTINGS_RES_DIR_CAP - 1);
            s->res_dir[DDZ_SETTINGS_RES_DIR_CAP - 1] = '\0';
        } else if (strcmp(key, "res_policy") == 0) {
            s->res_policy = atoi(val);
        }
    }
    settings_store_sanitize(s);
}

static int save_to_stream(FILE* fp, const AppSettings* s)
{
    AppSettings clean;
    int rc;
    if (!fp || !s) return 0;
    clean = *s;
    settings_store_sanitize(&clean);
    rc = fprintf(fp,
                 "music_volume=%d\n"
                 "sfx_volume=%d\n"
                 "muted=%d\n"
                 "anim_enabled=%d\n"
                 "show_quick_messages=%d\n"
                 "fps_limit_idx=%d\n"
                 "screen_mode=%d\n"
                 "resolution_idx=%d\n"
                 "monitor_idx=%d\n"
                 "ui_scale_pct=%d\n"
                 "monitor_device=%s\n"
                 "avatar_path=%s\n"
                 "user_id=%s\n"
                 "res_dir=%s\n"
                 "res_policy=%d\n",
                 clean.music_volume,
                 clean.sfx_volume,
                 clean.muted,
                 clean.anim_enabled,
                 clean.show_quick_messages,
                 clean.fps_limit_idx,
                 clean.screen_mode,
                 clean.resolution_idx,
                 clean.monitor_idx,
                 clean.ui_scale_pct,
                 clean.monitor_device,
                 clean.avatar_path,
                 clean.user_id,
                 clean.res_dir,
                 clean.res_policy);
    return (rc > 0) ? 1 : 0;
}

void settings_store_defaults(AppSettings* s)
{
    if (!s) return;
    s->music_volume = 70;
    s->sfx_volume = 80;
    s->muted = 0;
    s->anim_enabled = 1;
    s->show_quick_messages = 1;
    s->fps_limit_idx = 1;
    s->screen_mode = 0;
    s->resolution_idx = 0;
    s->monitor_idx = -1;
    s->ui_scale_pct = DISPLAY_UI_SCALE_DEF_PCT;
    s->monitor_device[0] = '\0';
    s->avatar_path[0] = '\0';
    generate_user_id(s->user_id, DDZ_SETTINGS_USER_ID_CAP);
    s->res_dir[0] = '\0';
    s->res_policy = 0;
}

void settings_store_sanitize(AppSettings* s)
{
    int i;
    if (!s) return;
    s->music_volume = clamp_int(s->music_volume, 0, 100);
    s->sfx_volume = clamp_int(s->sfx_volume, 0, 100);
    s->muted = s->muted ? 1 : 0;
    s->anim_enabled = s->anim_enabled ? 1 : 0;
    s->show_quick_messages = s->show_quick_messages ? 1 : 0;
    s->fps_limit_idx = clamp_int(s->fps_limit_idx, 0, 4);
    s->screen_mode = clamp_int(s->screen_mode, 0, 2);
    s->resolution_idx = clamp_int(s->resolution_idx, 0, DISPLAY_RESOLUTION_COUNT - 1);
    s->monitor_idx = clamp_int(s->monitor_idx, -1, 7);
    s->ui_scale_pct = display_ui_scale_sanitize_pct(s->ui_scale_pct);
    s->monitor_device[DDZ_SETTINGS_MONITOR_DEV_CAP - 1] = '\0';
    for (i = 0; s->monitor_device[i] != '\0'; ++i) {
        if (s->monitor_device[i] == '\r' || s->monitor_device[i] == '\n') {
            s->monitor_device[i] = '\0';
            break;
        }
    }
    if (s->monitor_idx < 0) {
        s->monitor_device[0] = '\0';
    }
    s->avatar_path[DDZ_SETTINGS_AVATAR_PATH_CAP - 1] = '\0';
    for (i = 0; s->avatar_path[i] != '\0'; ++i) {
        if (s->avatar_path[i] == '\r' || s->avatar_path[i] == '\n') {
            s->avatar_path[i] = '\0';
            break;
        }
    }
    s->user_id[DDZ_SETTINGS_USER_ID_CAP - 1] = '\0';
    if (!is_valid_user_id(s->user_id)) {
        generate_user_id(s->user_id, DDZ_SETTINGS_USER_ID_CAP);
    }
    s->res_dir[DDZ_SETTINGS_RES_DIR_CAP - 1] = '\0';
    for (i = 0; s->res_dir[i] != '\0'; ++i) {
        if (s->res_dir[i] == '\r' || s->res_dir[i] == '\n') {
            s->res_dir[i] = '\0';
            break;
        }
    }
    s->res_policy = clamp_int(s->res_policy, 0, 2);
}

int settings_store_load(AppSettings* s)
{
    wchar_t path[MAX_PATH];
    FILE* fp;
    if (!s) return 0;
    settings_store_defaults(s);
    if (!resolve_default_path(path, MAX_PATH)) return 0;
    fp = _wfopen(path, L"rb");
    if (!fp) return 0;
    load_from_stream(fp, s);
    fclose(fp);
    return 1;
}

int settings_store_save(const AppSettings* s)
{
    wchar_t path[MAX_PATH];
    FILE* fp;
    int ok;
    if (!s) return 0;
    if (!resolve_default_path(path, MAX_PATH)) return 0;
    fp = _wfopen(path, L"wb");
    if (!fp) return 0;
    ok = save_to_stream(fp, s);
    if (fclose(fp) != 0) ok = 0;
    return ok;
}

int settings_store_load_file(AppSettings* s, const char* path)
{
    FILE* fp;
    if (!s) return 0;
    settings_store_defaults(s);
    if (!path || !*path) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    load_from_stream(fp, s);
    fclose(fp);
    return 1;
}

int settings_store_save_file(const AppSettings* s, const char* path)
{
    FILE* fp;
    int ok;
    if (!s || !path || !*path) return 0;
    fp = fopen(path, "wb");
    if (!fp) return 0;
    ok = save_to_stream(fp, s);
    if (fclose(fp) != 0) ok = 0;
    return ok;
}
