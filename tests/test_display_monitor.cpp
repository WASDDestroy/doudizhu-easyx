#include "display_monitor.h"
#include "settings_store.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char* what)
{
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        printf("  FAIL: %s\n", what);
    }
}

static void make_monitor(DisplayMonitorInfo* m,
                         int is_primary,
                         int left, int top, int right, int bottom,
                         int work_bottom_trim,
                         const char* dev)
{
    memset(m, 0, sizeof(*m));
    m->is_primary = is_primary;
    m->monitor_rect.left = left;
    m->monitor_rect.top = top;
    m->monitor_rect.right = right;
    m->monitor_rect.bottom = bottom;
    m->work_rect.left = left;
    m->work_rect.top = top;
    m->work_rect.right = right;
    m->work_rect.bottom = bottom - work_bottom_trim;
    if (dev) {
        strncpy(m->device_name, dev, DISPLAY_DEVICE_NAME_CAP - 1);
        m->device_name[DISPLAY_DEVICE_NAME_CAP - 1] = '\0';
    }
}

static void test_host_enumerate(void)
{
    DisplayMonitorList list;
    int i;

    display_monitor_enumerate(&list);
    check(list.count >= 1 && list.count <= DISPLAY_MAX_MONITORS,
          "host monitor count >= 1");
    check(list.items[0].index == 0, "first item index == 0");
    check(list.items[0].is_primary == 1, "first item is primary");
    for (i = 0; i < list.count; ++i) {
        check(list.items[i].width > 0 && list.items[i].height > 0,
              "monitor dimensions positive");
        check(list.items[i].refresh_hz >= 24 && list.items[i].refresh_hz <= 1000,
              "monitor refresh_hz in sane range");
        check(list.items[i].dpi >= 48 && list.items[i].dpi <= 576,
              "monitor dpi in sane range");
        check(list.items[i].label[0] != L'\0',
              "monitor label non-empty");
    }
    check(display_monitor_query_hwnd_refresh_hz(NULL) >= 24 &&
          display_monitor_query_hwnd_refresh_hz(NULL) <= 1000,
          "null hwnd refresh_hz query in sane range");
    check(display_monitor_query_hwnd_dpi(NULL) >= 48 &&
          display_monitor_query_hwnd_dpi(NULL) <= 576,
          "null hwnd dpi query in sane range");
}

static void test_sort_and_finalize(void)
{
    DisplayMonitorList list;
    memset(&list, 0, sizeof(list));
    list.count = 3;

    /* Put right secondary first, primary second, left secondary third */
    make_monitor(&list.items[0], 0, 1920, 120, 4480, 1560, 40, "\\\\.\\DISPLAY3");
    make_monitor(&list.items[1], 1, 0, 0, 1920, 1080, 40, "\\\\.\\DISPLAY1");
    make_monitor(&list.items[2], 0, -1920, 0, 0, 1080, 40, "\\\\.\\DISPLAY2");

    display_monitor_finalize_list(&list);

    check(list.items[0].is_primary == 1 && list.items[0].index == 0,
          "sorted primary at index 0");
    check(strcmp(list.items[0].device_name, "\\\\.\\DISPLAY1") == 0,
          "sorted index 0 is DISPLAY1");
    check(list.items[1].monitor_rect.left == -1920 && list.items[1].index == 1,
          "sorted left monitor at index 1");
    check(list.items[2].monitor_rect.left == 1920 && list.items[2].index == 2,
          "sorted right monitor at index 2");
    check(list.items[2].width == 2560 && list.items[2].height == 1440,
          "computed dimensions match monitor_rect");
    check(wcsstr(list.items[0].label, L"(主)") != NULL,
          "primary label contains primary tag");
    check(wcsstr(list.items[1].label, L"1920x1080") != NULL,
          "secondary label contains resolution");
}

static void test_resolve_index(void)
{
    DisplayMonitorList list;
    memset(&list, 0, sizeof(list));
    list.count = 3;
    make_monitor(&list.items[0], 1, 0, 0, 1920, 1080, 40, "\\\\.\\DISPLAY1");
    make_monitor(&list.items[1], 0, -1920, 0, 0, 1080, 40, "\\\\.\\DISPLAY2");
    make_monitor(&list.items[2], 0, 1920, 0, 3840, 1080, 40, "\\\\.\\DISPLAY3");
    display_monitor_finalize_list(&list);

    /* Auto mode follows current window monitor */
    check(display_monitor_resolve_index(&list, -1, "", 1) == 1,
          "auto mode follows current_win_idx 1");
    check(display_monitor_resolve_index(&list, -1, NULL, -1) == 0,
          "auto mode falls back to 0 when current_win_idx invalid");

    /* Explicit device name takes priority over stale index */
    check(display_monitor_resolve_index(&list, 0, "\\\\.\\display3", 0) == 2,
          "explicit device name resolves case-insensitively");

    /* Explicit index when device name is empty */
    check(display_monitor_resolve_index(&list, 1, "", 0) == 1,
          "explicit index resolves when device empty");

    /* Disconnected monitor falls back safely */
    check(display_monitor_resolve_index(&list, 5, "\\\\.\\DISPLAY99", 2) == 2,
          "disconnected monitor falls back to current_win_idx");
    check(display_monitor_resolve_index(&list, 5, "\\\\.\\DISPLAY99", -1) == 0,
          "disconnected monitor falls back to 0 when current_win_idx invalid");
}

static void test_calc_placement(void)
{
    DisplayMonitorList list;
    DisplayWindowPlacement p;

    memset(&list, 0, sizeof(list));
    list.count = 3;
    make_monitor(&list.items[0], 1, 0, 0, 1920, 1080, 40, "\\\\.\\DISPLAY1");
    make_monitor(&list.items[1], 0, -1920, 0, 0, 1080, 40, "\\\\.\\DISPLAY2");
    make_monitor(&list.items[2], 0, 1920, 120, 4480, 1560, 40, "\\\\.\\DISPLAY3");
    display_monitor_finalize_list(&list);

    /* Borderless/fullscreen on left monitor with negative X */
    display_monitor_calc_placement(&list.items[1], 0, 1280, 720, 16, 39, &p);
    check(p.monitor_index == 1, "negative-X fullscreen monitor_index == 1");
    check(p.win_x == -1920 && p.win_y == 0,
          "negative-X fullscreen placed at (-1920, 0), not (0, 0)");
    check(p.win_w == 1920 && p.win_h == 1080,
          "negative-X fullscreen size == 1920x1080");
    check(p.client_w == 1920 && p.client_h == 1080,
          "negative-X fullscreen client size == 1920x1080");

    /* Borderless/fullscreen on right monitor with Y offset */
    display_monitor_calc_placement(&list.items[2], 0, 1280, 720, 16, 39, &p);
    check(p.win_x == 1920 && p.win_y == 120,
          "right monitor fullscreen placed at (1920, 120)");
    check(p.win_w == 2560 && p.win_h == 1440,
          "right monitor fullscreen size == 2560x1440");

    /* Windowed centered on negative-X monitor */
    display_monitor_calc_placement(&list.items[1], 1, 1280, 720, 16, 39, &p);
    check(p.client_w == 1280 && p.client_h == 720,
          "windowed fits natively on 1920x1040 work area");
    check(p.win_w == 1296 && p.win_h == 759,
          "windowed outer size includes frame");
    check(p.win_x == -1920 + (1920 - 1296) / 2,
          "windowed X centered on negative-X monitor");
    check(p.win_y == 0 + (1040 - 759) / 2,
          "windowed Y centered in work area");

    /* Windowed aspect-fit downscale when render resolution exceeds monitor work area */
    display_monitor_calc_placement(&list.items[1], 1, 1920, 1080, 16, 39, &p);
    check(p.client_w <= 1920 - 16 && p.client_h <= 1040 - 39,
          "windowed 1920x1080 downscales to fit 1920x1040 work area");
    check(p.win_x >= -1920 && p.win_y >= 0,
          "downscaled window stays within negative-X monitor work area");

    /* Different aspect ratio monitors (16:10, 3:2, 4:3, 21:9) */
    {
        DisplayMonitorInfo m1610, m32, m43, m219;
        make_monitor(&m1610, 1, 0, 0, 1920, 1200, 48, "\\\\.\\DISP1610");
        make_monitor(&m32,   1, 0, 0, 2160, 1440, 48, "\\\\.\\DISP32");
        make_monitor(&m43,   1, 0, 0, 1024,  768, 40, "\\\\.\\DISP43");
        make_monitor(&m219,  1, 0, 0, 3440, 1440, 48, "\\\\.\\DISP219");

        display_monitor_calc_placement(&m1610, 1, 1440, 900, 16, 39, &p);
        check(p.client_w == 1440 && p.client_h == 900,
              "windowed 1440x900 fits natively on 1920x1200 (16:10) monitor");

        display_monitor_calc_placement(&m32, 0, 2160, 1440, 16, 39, &p);
        check(p.win_w == 2160 && p.win_h == 1440 && p.client_w == 2160 && p.client_h == 1440,
              "fullscreen 2160x1440 matches 3:2 monitor natively");

        display_monitor_calc_placement(&m43, 1, 1024, 768, 16, 39, &p);
        check(p.client_w <= 1024 - 16 && p.client_h <= 728 - 39 &&
              p.client_w * 3 >= p.client_h * 4 - 4 &&
              p.client_w * 3 <= p.client_h * 4 + 4,
              "windowed 1024x768 downscales keeping 4:3 aspect ratio on 1024x768 work area");

        display_monitor_calc_placement(&m219, 1, 2560, 1080, 16, 39, &p);
        check(p.client_w == 2560 && p.client_h == 1080,
              "windowed 2560x1080 fits natively on 3440x1440 (21:9) monitor");
    }
}

static void test_resolution_presets(void)
{
    int count = display_resolution_count();
    int w = 0, h = 0;
    int i, j;
    const wchar_t* expected_aspects[7] = {
        L"16:9", L"16:10", L"3:2", L"4:3", L"5:4", L"21:9", L"32:9"
    };
    int seen_aspect[7];

    memset(seen_aspect, 0, sizeof(seen_aspect));
    check(count == DISPLAY_RESOLUTION_COUNT && count >= 20,
          "resolution preset count matches DISPLAY_RESOLUTION_COUNT and >= 20");

    display_resolution_get(0, &w, &h);
    check(w == 1280 && h == 720, "preset 0 preserves default 1280x720");
    check(wcscmp(display_resolution_aspect(0), L"16:9") == 0,
          "preset 0 aspect is 16:9");

    for (i = 0; i < count; ++i) {
        int wi = 0, hi = 0;
        const wchar_t* lbl = display_resolution_label(i);
        const wchar_t* asp = display_resolution_aspect(i);
        display_resolution_get(i, &wi, &hi);
        check(wi >= 1024 && hi >= 640, "preset dimensions >= 1024x640");
        check(lbl != NULL && lbl[0] != L'\0', "preset label non-empty");
        check(asp != NULL && asp[0] != L'\0', "preset aspect non-empty");

        for (j = i + 1; j < count; ++j) {
            int wj = 0, hj = 0;
            display_resolution_get(j, &wj, &hj);
            check(!(wi == wj && hi == hj), "no duplicate (w, h) resolution presets");
        }
        for (j = 0; j < 7; ++j) {
            if (asp && wcscmp(asp, expected_aspects[j]) == 0) {
                seen_aspect[j] = 1;
            }
        }
    }

    for (j = 0; j < 7; ++j) {
        check(seen_aspect[j] == 1, "expected aspect ratio category is represented");
    }

    /* Out-of-range indices fall back to preset 0 (1280x720) */
    display_resolution_get(-1, &w, &h);
    check(w == 1280 && h == 720, "negative resolution index falls back to 1280x720");
    display_resolution_get(DISPLAY_RESOLUTION_COUNT, &w, &h);
    check(w == 1280 && h == 720, "upper-bound resolution index falls back to 1280x720");
    display_resolution_get(999, &w, &h);
    check(w == 1280 && h == 720, "large resolution index falls back to 1280x720");
    check(wcscmp(display_resolution_label(-1), display_resolution_label(0)) == 0,
          "negative index label falls back to preset 0");
    check(wcscmp(display_resolution_aspect(999), display_resolution_aspect(0)) == 0,
          "large index aspect falls back to preset 0");
}

static int approx_eq_f(float a, float b)
{
    float d = a - b;
    return (d > -0.002f && d < 0.002f) ? 1 : 0;
}

static void test_ui_scale_and_dp(void)
{
    DisplayUiScaleInfo info;

    /* Sanitize 5% step snapping and [75, 150] clamping */
    check(display_ui_scale_sanitize_pct(-10) == 75, "sanitize negative pct -> 75");
    check(display_ui_scale_sanitize_pct(20) == 75, "sanitize low pct -> 75");
    check(display_ui_scale_sanitize_pct(75) == 75, "sanitize 75 -> 75");
    check(display_ui_scale_sanitize_pct(77) == 75, "sanitize 77 -> 75");
    check(display_ui_scale_sanitize_pct(78) == 80, "sanitize 78 -> 80");
    check(display_ui_scale_sanitize_pct(100) == 100, "sanitize 100 -> 100");
    check(display_ui_scale_sanitize_pct(123) == 125, "sanitize 123 -> 125");
    check(display_ui_scale_sanitize_pct(148) == 150, "sanitize 148 -> 150");
    check(display_ui_scale_sanitize_pct(250) == 150, "sanitize high pct -> 150");

    /* 1280x720 @ 96 DPI (100%) x 100% user */
    display_ui_scale_compute(1280, 720, 96, 100, &info);
    check(info.monitor_dpi == 96 && info.dpi_pct == 100 && info.user_pct == 100,
          "96 DPI x 100% metadata");
    check(approx_eq_f(info.effective_scale, 1.0f) && info.clamped == 0,
          "1280x720 @ 96 DPI x 100% -> 1.0x unclamped");
    check(info.logical_w == 1280 && info.logical_h == 720,
          "1280x720 @ 1.0x logical size 1280x720");

    /* 1280x720 @ 96 DPI x 150% user -> exactly 480dp logical height, NOT clamped */
    display_ui_scale_compute(1280, 720, 96, 150, &info);
    check(approx_eq_f(info.effective_scale, 1.5f) && info.clamped == 0,
          "1280x720 @ 96 DPI x 150% -> 1.5x unclamped");
    check(info.logical_h == 480,
          "1280x720 @ 1.5x logical height 480");

    /* 1024x640 @ 96 DPI x 150% user -> clamped by min logical 840x480 */
    display_ui_scale_compute(1024, 640, 96, 150, &info);
    check(info.clamped == 1 && info.effective_scale < 1.5f &&
          info.logical_w >= DISPLAY_UI_MIN_LOGICAL_W &&
          info.logical_h >= DISPLAY_UI_MIN_LOGICAL_H,
          "1024x640 @ 150% safely clamped above min logical bounds");

    /* 2560x1440 @ 144 DPI (150%) x 120% user -> 1.80x unclamped */
    display_ui_scale_compute(2560, 1440, 144, 120, &info);
    check(info.dpi_pct == 150 && info.clamped == 0 &&
          approx_eq_f(info.effective_scale, 1.80f),
          "2560x1440 @ 144 DPI x 120% -> 1.80x unclamped");

    /* 3840x2160 @ 192 DPI (200%) x 125% user -> 2.50x unclamped */
    display_ui_scale_compute(3840, 2160, 192, 125, &info);
    check(info.dpi_pct == 200 && info.clamped == 0 &&
          approx_eq_f(info.effective_scale, 2.50f),
          "3840x2160 @ 192 DPI x 125% -> 2.50x unclamped");

    /* Invalid DPI falls back to 96 */
    display_ui_scale_compute(1920, 1080, 0, 110, &info);
    check(info.monitor_dpi == 96 && approx_eq_f(info.effective_scale, 1.10f),
          "invalid DPI falls back to 96");

    /* DP <-> PX conversion */
    check(display_dp_to_px(0, 1.5f) == 0, "dp_to_px(0) == 0");
    check(display_dp_to_px(10, 1.25f) == 13, "dp_to_px(10, 1.25) rounds to 13");
    check(display_dp_to_px(-10, 1.25f) == -13, "dp_to_px(-10, 1.25) rounds to -13");
    check(display_dp_to_px_min1(1, 0.5f) == 1, "dp_to_px_min1(1, 0.5) >= 1");
    check(display_dp_to_px_min1(0, 1.5f) == 0, "dp_to_px_min1(0) == 0");
    check(display_px_to_dp(150, 1.5f) == 100, "px_to_dp(150, 1.5) == 100");
}

static void test_settings_roundtrip(void)
{
    const char* tmp_path = "build\\test_display_settings.ini";
    const char* legacy_path = "build\\test_legacy_settings.ini";
    AppSettings s1, s2;
    FILE* fp;

    settings_store_defaults(&s1);
    check(s1.monitor_idx == -1 && s1.monitor_device[0] == '\0',
          "default monitor preference is auto");
    check(s1.fps_limit_idx == 1,
          "default fps_limit_idx is 1 (60 FPS)");
    check(s1.ui_scale_pct == 100,
          "default ui_scale_pct is 100");
    check(s1.show_quick_messages == 1,
          "default show_quick_messages is 1");

    s1.fps_limit_idx = 4;
    s1.screen_mode = 1;
    s1.resolution_idx = DISPLAY_RESOLUTION_COUNT - 1;
    s1.monitor_idx = 1;
    s1.ui_scale_pct = 135;
    s1.show_quick_messages = 0;
    strncpy(s1.monitor_device, "\\\\.\\DISPLAY2", DDZ_SETTINGS_MONITOR_DEV_CAP - 1);
    s1.monitor_device[DDZ_SETTINGS_MONITOR_DEV_CAP - 1] = '\0';
    strncpy(s1.avatar_path, "C:\\avatars\\hero_avatar.bmp", DDZ_SETTINGS_AVATAR_PATH_CAP - 1);
    s1.avatar_path[DDZ_SETTINGS_AVATAR_PATH_CAP - 1] = '\0';
    s1.res_pack_count = 2;
    strncpy(s1.res_packs[0], "C:\\packs\\high_theme", DDZ_SETTINGS_RES_DIR_CAP - 1);
    strncpy(s1.res_packs[1], "D:\\packs\\low_theme", DDZ_SETTINGS_RES_DIR_CAP - 1);
    s1.lan_use_res_packs = 1;
    s1.res_policy = 2;

    check(settings_store_save_file(&s1, tmp_path) == 1,
          "save settings with monitor preference");
    check(settings_store_load_file(&s2, tmp_path) == 1,
          "load settings with monitor preference");
    check(s2.fps_limit_idx == 4,
          "fps_limit_idx round-trip");
    check(s2.screen_mode == 1 && s2.resolution_idx == DISPLAY_RESOLUTION_COUNT - 1,
          "screen_mode and max resolution_idx round-trip");
    check(s2.ui_scale_pct == 135,
          "ui_scale_pct round-trip");
    check(s2.show_quick_messages == 0,
          "show_quick_messages=0 round-trip");
    check(s2.monitor_idx == 1 && strcmp(s2.monitor_device, "\\\\.\\DISPLAY2") == 0,
          "monitor_idx and monitor_device round-trip");
    check(strcmp(s2.avatar_path, "C:\\avatars\\hero_avatar.bmp") == 0,
          "avatar_path round-trip");
    check(s2.res_pack_count == 2 &&
          strcmp(s2.res_packs[0], "C:\\packs\\high_theme") == 0 &&
          strcmp(s2.res_packs[1], "D:\\packs\\low_theme") == 0,
          "res_packs priority order round-trip");
    check(s2.lan_use_res_packs == 1 && s2.res_policy == 2,
          "lan_use_res_packs and res_policy round-trip");

    /* Legacy INI without monitor keys defaults to auto and migrates res_dir */
    fp = fopen(legacy_path, "wb");
    if (fp) {
        fprintf(fp,
                "music_volume=55\nsfx_volume=66\nscreen_mode=2\n"
                "res_dir=C:\\old_pack\\\nres_policy=2\n");
        fclose(fp);
    }
    check(settings_store_load_file(&s2, legacy_path) == 1,
          "load legacy settings file");
    check(s2.fps_limit_idx == 1,
          "legacy settings default fps_limit_idx to 1");
    check(s2.ui_scale_pct == 100,
          "legacy settings default ui_scale_pct to 100");
    check(s2.show_quick_messages == 1,
          "legacy settings default show_quick_messages to 1");
    check(s2.monitor_idx == -1 && s2.monitor_device[0] == '\0',
          "legacy settings default to auto monitor");
    check(s2.screen_mode == 2 && s2.music_volume == 55,
          "legacy settings preserve other fields");
    check(s2.res_pack_count == 1 &&
          strcmp(s2.res_packs[0], "C:\\old_pack") == 0 &&
          s2.lan_use_res_packs == 1 && s2.res_policy == 2,
          "legacy res_dir and res_policy migrate cleanly");

    /* Sanitize res_packs deduplication, CRLF stripping, and res_policy bounds */
    s2.res_pack_count = 3;
    strncpy(s2.res_packs[0], "C:\\Packs\\ThemeA\\", DDZ_SETTINGS_RES_DIR_CAP - 1);
    strncpy(s2.res_packs[1], "c:/packs/themea\r\njunk=1", DDZ_SETTINGS_RES_DIR_CAP - 1);
    strncpy(s2.res_packs[2], "D:\\Packs\\ThemeB", DDZ_SETTINGS_RES_DIR_CAP - 1);
    s2.res_policy = 0;
    s2.lan_use_res_packs = 7;
    settings_store_sanitize(&s2);
    check(s2.res_pack_count == 2 &&
          strcmp(s2.res_packs[0], "C:\\Packs\\ThemeA") == 0 &&
          strcmp(s2.res_packs[1], "D:\\Packs\\ThemeB") == 0 &&
          s2.res_packs[2][0] == '\0',
          "sanitize deduplicates res_packs case-insensitively keeping highest priority");
    check(s2.res_policy == 1 && s2.lan_use_res_packs == 1,
          "sanitize clamps res_policy to [1,2] and normalizes lan_use_res_packs");

    /* Sanitize out-of-range ui_scale_pct */
    s2.ui_scale_pct = 20;
    settings_store_sanitize(&s2);
    check(s2.ui_scale_pct == 75, "sanitize clamps low ui_scale_pct to 75");

    s2.ui_scale_pct = 250;
    settings_store_sanitize(&s2);
    check(s2.ui_scale_pct == 150, "sanitize clamps high ui_scale_pct to 150");

    s2.ui_scale_pct = 123;
    settings_store_sanitize(&s2);
    check(s2.ui_scale_pct == 125, "sanitize snaps ui_scale_pct 123 to 125");

    /* Sanitize out-of-range fps_limit_idx */
    s2.fps_limit_idx = -5;
    settings_store_sanitize(&s2);
    check(s2.fps_limit_idx == 0, "sanitize clamps negative fps_limit_idx to 0");

    s2.fps_limit_idx = 99;
    settings_store_sanitize(&s2);
    check(s2.fps_limit_idx == 4, "sanitize clamps high fps_limit_idx to 4");

    /* Sanitize out-of-range monitor_idx and clears device when auto */
    s2.monitor_idx = -99;
    strncpy(s2.monitor_device, "\\\\.\\DISPLAY2\n", DDZ_SETTINGS_MONITOR_DEV_CAP - 1);
    settings_store_sanitize(&s2);
    check(s2.monitor_idx == -1 && s2.monitor_device[0] == '\0',
          "sanitize clamps negative monitor_idx to -1 and clears device");

    s2.monitor_idx = 99;
    settings_store_sanitize(&s2);
    check(s2.monitor_idx == 7, "sanitize clamps high monitor_idx to 7");

    s2.resolution_idx = -5;
    settings_store_sanitize(&s2);
    check(s2.resolution_idx == 0, "sanitize clamps negative resolution_idx to 0");

    s2.resolution_idx = 999;
    settings_store_sanitize(&s2);
    check(s2.resolution_idx == DISPLAY_RESOLUTION_COUNT - 1,
          "sanitize clamps high resolution_idx to DISPLAY_RESOLUTION_COUNT - 1");

    strncpy(s2.avatar_path, "C:\\avatars\\my.bmp\r\ninjected=1", DDZ_SETTINGS_AVATAR_PATH_CAP - 1);
    settings_store_sanitize(&s2);
    check(strcmp(s2.avatar_path, "C:\\avatars\\my.bmp") == 0,
          "sanitize strips CR/LF from avatar_path");

    s2.show_quick_messages = 42;
    settings_store_sanitize(&s2);
    check(s2.show_quick_messages == 1,
          "sanitize normalizes non-zero show_quick_messages to 1");

    remove(tmp_path);
    remove(legacy_path);
}

int main(void)
{
    printf("=== test_display_monitor ===\n");
    test_host_enumerate();
    test_sort_and_finalize();
    test_resolve_index();
    test_calc_placement();
    test_resolution_presets();
    test_ui_scale_and_dp();
    test_settings_roundtrip();

    printf("Passed: %d, Failed: %d\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
