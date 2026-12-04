#include "avatar_gui.h"
#include "avatar_codec.h"

#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static IMAGE g_avatar_imgs[AVATAR_SLOT_COUNT];
static int   g_avatar_valid[AVATAR_SLOT_COUNT];
static char* g_local_b64 = NULL;
static int   g_local_has_custom = 0;

static void set_err_w(wchar_t* err_buf, int err_cap, const wchar_t* msg)
{
    if (!err_buf || err_cap <= 0 || !msg) return;
    wcsncpy(err_buf, msg, (size_t)(err_cap - 1));
    err_buf[err_cap - 1] = L'\0';
}

static COLORREF fallback_palette(int seed)
{
    static const COLORREF cols[6] = {
        RGB(64, 130, 196),
        RGB(184, 92, 68),
        RGB(76, 152, 114),
        RGB(142, 98, 178),
        RGB(196, 144, 54),
        RGB(72, 154, 168)
    };
    int idx = seed % 6;
    if (idx < 0) idx += 6;
    return cols[idx];
}

static int write_bgr24_to_slot_image(int slot, const unsigned char* bgr24_topdown)
{
    DWORD* dst;
    int i;
    int total = DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE;

    if (slot < 0 || slot >= AVATAR_SLOT_COUNT || !bgr24_topdown) return 0;

    Resize(&g_avatar_imgs[slot], DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE);
    dst = GetImageBuffer(&g_avatar_imgs[slot]);
    if (!dst) {
        g_avatar_valid[slot] = 0;
        return 0;
    }

    for (i = 0; i < total; ++i) {
        unsigned char b = bgr24_topdown[i * 3 + 0];
        unsigned char g = bgr24_topdown[i * 3 + 1];
        unsigned char r = bgr24_topdown[i * 3 + 2];
        dst[i] = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
    }
    g_avatar_valid[slot] = 1;
    return 1;
}

static int write_bgra32_to_slot_image(int slot, const unsigned char* bgra_topdown)
{
    DWORD* dst;
    int i;
    int total = DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE;

    if (slot < 0 || slot >= AVATAR_SLOT_COUNT || !bgra_topdown) return 0;

    Resize(&g_avatar_imgs[slot], DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE);
    dst = GetImageBuffer(&g_avatar_imgs[slot]);
    if (!dst) {
        g_avatar_valid[slot] = 0;
        return 0;
    }

    for (i = 0; i < total; ++i) {
        unsigned char b = bgra_topdown[i * 4 + 0];
        unsigned char g = bgra_topdown[i * 4 + 1];
        unsigned char r = bgra_topdown[i * 4 + 2];
        dst[i] = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
    }
    g_avatar_valid[slot] = 1;
    return 1;
}

void avatar_gui_clear_local(void)
{
    char magic_b64[64];
    int len;
    char* copy;

    g_avatar_valid[AVATAR_SLOT_LOCAL] = 0;
    Resize(&g_avatar_imgs[AVATAR_SLOT_LOCAL], 0, 0);
    g_local_has_custom = 0;

    len = ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));
    if (len > 0) {
        copy = (char*)malloc((size_t)len + 1u);
        if (copy) {
            memcpy(copy, magic_b64, (size_t)len + 1u);
            free(g_local_b64);
            g_local_b64 = copy;
        }
    }
}

void avatar_gui_init(void)
{
    int i;
    for (i = 0; i < AVATAR_SLOT_COUNT; ++i) {
        g_avatar_valid[i] = 0;
    }
    free(g_local_b64);
    g_local_b64 = NULL;
    g_local_has_custom = 0;
    avatar_gui_clear_local();
}

void avatar_gui_shutdown(void)
{
    int i;
    for (i = 0; i < AVATAR_SLOT_COUNT; ++i) {
        g_avatar_valid[i] = 0;
        Resize(&g_avatar_imgs[i], 0, 0);
    }
    free(g_local_b64);
    g_local_b64 = NULL;
    g_local_has_custom = 0;
}

int avatar_gui_load_local_file(const wchar_t* wpath, wchar_t* err_buf, int err_cap)
{
    IMAGE src;
    int sw, sh;
    DWORD* src_buf;
    unsigned char* dst256 = NULL;
    unsigned char* bmp_buf = NULL;
    char* b64_buf = NULL;
    int bmp_len;
    int b64_cap;

    if (!wpath || !*wpath) {
        set_err_w(err_buf, err_cap, L"头像路径为空");
        return 0;
    }
    if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) {
        set_err_w(err_buf, err_cap, L"找不到指定的头像文件");
        return 0;
    }

    if (loadimage(&src, wpath) != 0) {
        set_err_w(err_buf, err_cap, L"无法解码该图片（支持 BMP/PNG/JPG）");
        return 0;
    }

    sw = src.getwidth();
    sh = src.getheight();
    src_buf = GetImageBuffer(&src);
    if (sw <= 0 || sh <= 0 || !src_buf) {
        set_err_w(err_buf, err_cap, L"图片尺寸或像素缓冲区无效");
        return 0;
    }

    dst256 = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 3));
    bmp_buf = (unsigned char*)malloc((size_t)DDZ_AVATAR_BMP_BYTES);
    if (!dst256 || !bmp_buf) {
        free(dst256);
        free(bmp_buf);
        set_err_w(err_buf, err_cap, L"内存不足");
        return 0;
    }

    if (!ddz_avatar_scale_bgr_to_256((const unsigned char*)src_buf,
                                     sw, sh, sw * 4, 32, dst256)) {
        free(dst256);
        free(bmp_buf);
        set_err_w(err_buf, err_cap, L"缩放头像至 256x256 失败");
        return 0;
    }

    bmp_len = ddz_avatar_encode_rgb24_bmp(dst256, DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE,
                                          bmp_buf, DDZ_AVATAR_BMP_BYTES);
    if (bmp_len != DDZ_AVATAR_BMP_BYTES) {
        free(dst256);
        free(bmp_buf);
        set_err_w(err_buf, err_cap, L"生成 256x256 BMP 失败");
        return 0;
    }

    b64_cap = ddz_b64_encoded_len(bmp_len) + 1;
    b64_buf = (char*)malloc((size_t)b64_cap);
    if (!b64_buf || ddz_b64_encode(bmp_buf, bmp_len, b64_buf, b64_cap) < 0) {
        free(b64_buf);
        free(dst256);
        free(bmp_buf);
        set_err_w(err_buf, err_cap, L"BASE64 编码头像失败");
        return 0;
    }

    if (!write_bgr24_to_slot_image(AVATAR_SLOT_LOCAL, dst256)) {
        free(b64_buf);
        free(dst256);
        free(bmp_buf);
        set_err_w(err_buf, err_cap, L"写入本地头像缓存失败");
        return 0;
    }

    free(g_local_b64);
    g_local_b64 = b64_buf;
    g_local_has_custom = 1;

    free(dst256);
    free(bmp_buf);
    return 1;
}

int avatar_gui_has_local_custom(void)
{
    return g_local_has_custom ? 1 : 0;
}

const char* avatar_gui_local_b64(void)
{
    if (!g_local_b64) {
        avatar_gui_clear_local();
    }
    return g_local_b64 ? g_local_b64 : "";
}

void avatar_gui_clear_seat(int seat)
{
    int slot;
    if (seat < 0 || seat >= DDZ_NUM_SEATS) return;
    slot = AVATAR_SLOT_SEAT_0 + seat;
    g_avatar_valid[slot] = 0;
    Resize(&g_avatar_imgs[slot], 0, 0);
}

void avatar_gui_clear_all_seats(void)
{
    int s;
    for (s = 0; s < DDZ_NUM_SEATS; ++s) {
        avatar_gui_clear_seat(s);
    }
}

void avatar_gui_sync_seat_from_client(int seat, DdzClient* cli)
{
    unsigned char* bmp;
    unsigned char* bgra;
    int bmp_len;
    int slot;

    if (seat < 0 || seat >= DDZ_NUM_SEATS) return;
    slot = AVATAR_SLOT_SEAT_0 + seat;

    if (!cli || !ddz_client_seat_has_avatar(cli, seat)) {
        avatar_gui_clear_seat(seat);
        return;
    }

    bmp = (unsigned char*)malloc((size_t)DDZ_AVATAR_MAX_RAW_BYTES);
    bgra = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4));
    if (!bmp || !bgra) {
        free(bmp);
        free(bgra);
        avatar_gui_clear_seat(seat);
        return;
    }

    bmp_len = ddz_client_seat_avatar_bmp(cli, seat, bmp, DDZ_AVATAR_MAX_RAW_BYTES);
    if (bmp_len > 0 &&
        ddz_avatar_decode_bmp_to_bgra(bmp, bmp_len, bgra,
                                       DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4)) {
        write_bgra32_to_slot_image(slot, bgra);
    } else {
        avatar_gui_clear_seat(seat);
    }

    free(bmp);
    free(bgra);
}

int avatar_gui_slot_valid(int slot)
{
    if (slot < 0 || slot >= AVATAR_SLOT_COUNT) return 0;
    return g_avatar_valid[slot] ? 1 : 0;
}

int avatar_gui_pick_file_dialog(wchar_t* out_path, int out_cap)
{
    OPENFILENAMEW ofn;
    wchar_t file_buf[512];
    int ok;

    if (!out_path || out_cap <= 0) return 0;
    out_path[0] = L'\0';
    memset(file_buf, 0, sizeof(file_buf));
    memset(&ofn, 0, sizeof(ofn));

    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetHWnd();
    ofn.lpstrFilter = L"图片文件 (*.bmp;*.png;*.jpg;*.jpeg)\0*.bmp;*.png;*.jpg;*.jpeg\0"
                      L"位图文件 (*.bmp)\0*.bmp\0"
                      L"所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = (DWORD)(sizeof(file_buf) / sizeof(file_buf[0]));
    ofn.lpstrTitle = L"选择头像图片（将自动缩放为 256x256 位图）";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    ok = GetOpenFileNameW(&ofn) ? 1 : 0;
    flushmessage(EX_MOUSE | EX_KEY);

    if (ok && file_buf[0] != L'\0') {
        wcsncpy(out_path, file_buf, (size_t)(out_cap - 1));
        out_path[out_cap - 1] = L'\0';
        return 1;
    }
    return 0;
}

int avatar_gui_draw_slot(int slot, const UiRect* rect, int corner_r_dp)
{
    HDC dst_dc;
    HDC src_dc;
    int sw, sh;
    int rpx;
    int saved;
    HRGN rgn = NULL;

    if (!rect || rect->w <= 0 || rect->h <= 0) return 0;
    if (slot < 0 || slot >= AVATAR_SLOT_COUNT || !g_avatar_valid[slot]) return 0;

    dst_dc = GetImageHDC(GetWorkingImage());
    src_dc = GetImageHDC(&g_avatar_imgs[slot]);
    sw = g_avatar_imgs[slot].getwidth();
    sh = g_avatar_imgs[slot].getheight();
    if (!dst_dc || !src_dc || sw <= 0 || sh <= 0) return 0;

    saved = SaveDC(dst_dc);
    rpx = (corner_r_dp > 0) ? ui_dp(corner_r_dp) : 0;
    if (rpx > 0) {
        rgn = CreateRoundRectRgn(rect->x, rect->y,
                                 rect->x + rect->w + 1, rect->y + rect->h + 1,
                                 rpx, rpx);
        if (rgn) {
            ExtSelectClipRgn(dst_dc, rgn, RGN_AND);
        }
    }

    SetStretchBltMode(dst_dc, HALFTONE);
    SetBrushOrgEx(dst_dc, 0, 0, NULL);
    StretchBlt(dst_dc, rect->x, rect->y, rect->w, rect->h,
               src_dc, 0, 0, sw, sh, SRCCOPY);

    if (saved) RestoreDC(dst_dc, saved);
    if (rgn) DeleteObject(rgn);
    return 1;
}

void avatar_gui_draw_preview_box(int slot, const UiRect* rect,
                                 const wchar_t* fallback_name, int seed,
                                 COLORREF border_col, int corner_r_dp)
{
    wchar_t initial[2];
    int rpx;
    int font_dp;

    if (!rect || rect->w <= 0 || rect->h <= 0) return;

    if (slot >= 0 && avatar_gui_draw_slot(slot, rect, corner_r_dp)) {
        rpx = (corner_r_dp > 0) ? ui_dp(corner_r_dp) : 0;
        setlinecolor(border_col);
        setlinestyle(PS_SOLID, ui_dp_min1(2));
        if (rpx > 0) {
            roundrect(rect->x, rect->y, rect->x + rect->w, rect->y + rect->h, rpx, rpx);
        } else {
            rectangle(rect->x, rect->y, rect->x + rect->w, rect->y + rect->h);
        }
        return;
    }

    ui_draw_panel_box(rect, fallback_palette(seed), border_col, corner_r_dp);
    if (fallback_name && fallback_name[0] != L'\0') {
        initial[0] = fallback_name[0];
    } else {
        initial[0] = L'玩';
    }
    initial[1] = L'\0';
    font_dp = ui_px_to_dp(rect->h) / 2;
    if (font_dp < 16) font_dp = 16;
    if (font_dp > 36) font_dp = 36;
    ui_draw_text_rect(rect, initial, UI_COL_TEXT, font_dp, 1,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
