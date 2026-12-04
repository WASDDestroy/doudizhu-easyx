#include "avatar_codec.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char k_b64_table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_val(unsigned char ch)
{
    if (ch >= 'A' && ch <= 'Z') return (int)(ch - 'A');
    if (ch >= 'a' && ch <= 'z') return (int)(ch - 'a' + 26);
    if (ch >= '0' && ch <= '9') return (int)(ch - '0' + 52);
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

static uint16_t read_u16_le(const unsigned char* p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const unsigned char* p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int32_t read_i32_le(const unsigned char* p)
{
    uint32_t u = read_u32_le(p);
    int32_t v;
    memcpy(&v, &u, sizeof(v));
    return v;
}

static void write_u16_le(unsigned char* p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
}

static void write_u32_le(unsigned char* p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static void write_i32_le(unsigned char* p, int32_t v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof(u));
    write_u32_le(p, u);
}

int ddz_b64_encoded_len(int raw_len)
{
    if (raw_len < 0) return -1;
    if (raw_len == 0) return 0;
    return ((raw_len + 2) / 3) * 4;
}

int ddz_b64_encode(const unsigned char* src, int src_len, char* out, int out_cap)
{
    int need;
    int i = 0;
    int j = 0;

    if (src_len < 0 || !out) return -1;
    if (src_len > 0 && !src) return -1;

    need = ddz_b64_encoded_len(src_len);
    if (need < 0 || out_cap < need + 1) return -1;

    while (i + 2 < src_len) {
        uint32_t v = ((uint32_t)src[i] << 16) |
                     ((uint32_t)src[i + 1] << 8) |
                     (uint32_t)src[i + 2];
        out[j++] = k_b64_table[(v >> 18) & 0x3Fu];
        out[j++] = k_b64_table[(v >> 12) & 0x3Fu];
        out[j++] = k_b64_table[(v >> 6) & 0x3Fu];
        out[j++] = k_b64_table[v & 0x3Fu];
        i += 3;
    }

    if (i < src_len) {
        int rem = src_len - i;
        uint32_t v = ((uint32_t)src[i] << 16);
        if (rem == 2) v |= ((uint32_t)src[i + 1] << 8);
        out[j++] = k_b64_table[(v >> 18) & 0x3Fu];
        out[j++] = k_b64_table[(v >> 12) & 0x3Fu];
        out[j++] = (rem == 2) ? k_b64_table[(v >> 6) & 0x3Fu] : '=';
        out[j++] = '=';
    }

    out[j] = '\0';
    return j;
}

int ddz_b64_decode(const char* b64, int b64_len, unsigned char* out, int out_cap)
{
    int i;
    int j = 0;
    int pad = 0;
    int dec_len;

    if (!b64 || b64_len < 0) return -1;
    if (b64_len == 0) return 0;
    if ((b64_len % 4) != 0) return -1;

    if (b64[b64_len - 1] == '=') ++pad;
    if (b64[b64_len - 2] == '=') ++pad;
    if (pad == 1 && b64[b64_len - 2] == '=') return -1;

    dec_len = (b64_len / 4) * 3 - pad;
    if (dec_len > 0 && (!out || out_cap < dec_len)) return -1;

    for (i = 0; i < b64_len; i += 4) {
        int is_last = (i + 4 == b64_len) ? 1 : 0;
        int v0 = b64_val((unsigned char)b64[i]);
        int v1 = b64_val((unsigned char)b64[i + 1]);
        int v2 = (is_last && pad >= 2) ? 0 : b64_val((unsigned char)b64[i + 2]);
        int v3 = (is_last && pad >= 1) ? 0 : b64_val((unsigned char)b64[i + 3]);

        if (v0 < 0 || v1 < 0) return -1;
        if (!(is_last && pad >= 2) && v2 < 0) return -1;
        if (!(is_last && pad >= 1) && v3 < 0) return -1;
        if (is_last && pad == 2 && (v1 & 0x0F) != 0) return -1;
        if (is_last && pad == 1 && (v2 & 0x03) != 0) return -1;

        out[j++] = (unsigned char)((v0 << 2) | (v1 >> 4));
        if (!(is_last && pad >= 2)) {
            out[j++] = (unsigned char)(((v1 & 0x0F) << 4) | (v2 >> 2));
        }
        if (!(is_last && pad >= 1)) {
            out[j++] = (unsigned char)(((v2 & 0x03) << 6) | v3);
        }
    }

    return j;
}

int ddz_b64_is_valid_chunk(const char* s, int len)
{
    int i;
    if (!s || len <= 0) return 0;
    for (i = 0; i < len; ++i) {
        unsigned char ch = (unsigned char)s[i];
        if (b64_val(ch) < 0 && ch != '=') return 0;
    }
    return 1;
}

int ddz_avatar_encode_magic_b64(char* out, int out_cap)
{
    return ddz_b64_encode((const unsigned char*)DDZ_AVATAR_NONE_MAGIC,
                          DDZ_AVATAR_NONE_MAGIC_LEN,
                          out, out_cap);
}

int ddz_avatar_is_magic_raw(const unsigned char* raw, int raw_len)
{
    if (!raw || raw_len != DDZ_AVATAR_NONE_MAGIC_LEN) return 0;
    return (memcmp(raw, DDZ_AVATAR_NONE_MAGIC, DDZ_AVATAR_NONE_MAGIC_LEN) == 0) ? 1 : 0;
}

static int parse_bmp_header(const unsigned char* bmp, int bmp_len,
                            uint32_t* out_off, int* out_w, int* out_h,
                            int* out_topdown, int* out_bpp, int* out_stride)
{
    uint32_t bf_off;
    uint32_t bi_size;
    int32_t w;
    int32_t h_raw;
    int h;
    int topdown;
    uint16_t planes;
    uint16_t bpp;
    uint32_t comp;
    uint64_t row_stride;
    uint64_t need_bytes;

    if (!bmp || bmp_len < 54) return 0;
    if (bmp[0] != 'B' || bmp[1] != 'M') return 0;

    bf_off  = read_u32_le(bmp + 10);
    bi_size = read_u32_le(bmp + 14);
    w       = read_i32_le(bmp + 18);
    h_raw   = read_i32_le(bmp + 22);
    planes  = read_u16_le(bmp + 26);
    bpp     = read_u16_le(bmp + 28);
    comp    = read_u32_le(bmp + 30);

    if (bi_size < 40u || bi_size > 1024u) return 0;
    if (bf_off < 14u + bi_size || bf_off >= (uint32_t)bmp_len) return 0;
    if (w <= 0 || w > 16384) return 0;
    if (h_raw == 0 || h_raw < -16384 || h_raw > 16384) return 0;
    topdown = (h_raw < 0) ? 1 : 0;
    h = topdown ? (int)(-h_raw) : (int)h_raw;

    if (planes != 1u) return 0;
    if (bpp != 24u && bpp != 32u) return 0;
    if (comp != 0u) return 0;

    row_stride = (((uint64_t)w * (uint64_t)bpp + 31u) / 32u) * 4u;
    need_bytes = (uint64_t)bf_off + row_stride * (uint64_t)h;
    if (need_bytes > (uint64_t)bmp_len) return 0;

    if (out_off) *out_off = bf_off;
    if (out_w) *out_w = (int)w;
    if (out_h) *out_h = h;
    if (out_topdown) *out_topdown = topdown;
    if (out_bpp) *out_bpp = (int)bpp;
    if (out_stride) *out_stride = (int)row_stride;
    return 1;
}

int ddz_avatar_validate_bmp(const unsigned char* bmp, int bmp_len,
                            int* out_w, int* out_h, int* out_bpp)
{
    int w = 0, h = 0, bpp = 0;
    if (!bmp || bmp_len <= 0 || bmp_len > DDZ_AVATAR_MAX_RAW_BYTES) return 0;
    if (!parse_bmp_header(bmp, bmp_len, NULL, &w, &h, NULL, &bpp, NULL)) return 0;
    if (w != DDZ_AVATAR_SIZE || h != DDZ_AVATAR_SIZE) return 0;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_bpp) *out_bpp = bpp;
    return 1;
}

int ddz_avatar_validate_b64(const char* b64, int b64_len, int* out_is_magic)
{
    unsigned char* raw;
    int raw_len;
    int ok = 0;

    if (out_is_magic) *out_is_magic = 0;
    if (!b64 || b64_len <= 0 || b64_len > DDZ_AVATAR_MAX_B64_LEN) return 0;
    if ((b64_len % 4) != 0) return 0;

    raw = (unsigned char*)malloc(DDZ_AVATAR_MAX_RAW_BYTES);
    if (!raw) return 0;

    raw_len = ddz_b64_decode(b64, b64_len, raw, DDZ_AVATAR_MAX_RAW_BYTES);
    if (raw_len > 0) {
        if (ddz_avatar_is_magic_raw(raw, raw_len)) {
            if (out_is_magic) *out_is_magic = 1;
            ok = 1;
        } else if (ddz_avatar_validate_bmp(raw, raw_len, NULL, NULL, NULL)) {
            if (out_is_magic) *out_is_magic = 0;
            ok = 1;
        }
    }

    free(raw);
    return ok;
}

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int ddz_avatar_scale_bgr_to_256(const unsigned char* src_bgr,
                                int src_w, int src_h, int src_stride, int src_bpp,
                                unsigned char* dst_bgr24_topdown)
{
    int bytes_pp;
    int side;
    int crop_x;
    int crop_y;
    int dy, dx;

    if (!src_bgr || !dst_bgr24_topdown) return 0;
    if (src_w <= 0 || src_h <= 0) return 0;
    if (src_bpp != 24 && src_bpp != 32) return 0;
    bytes_pp = src_bpp / 8;
    if (src_stride < src_w * bytes_pp) return 0;

    side = (src_w < src_h) ? src_w : src_h;
    crop_x = (src_w - side) / 2;
    crop_y = (src_h - side) / 2;

    for (dy = 0; dy < DDZ_AVATAR_SIZE; ++dy) {
        double fy = ((double)dy + 0.5) * (double)side / (double)DDZ_AVATAR_SIZE - 0.5;
        int y0;
        int y1;
        double wy;
        const unsigned char* row0;
        const unsigned char* row1;
        unsigned char* dst_row = dst_bgr24_topdown + dy * DDZ_AVATAR_SIZE * 3;

        if (fy < 0.0) fy = 0.0;
        if (fy > (double)(side - 1)) fy = (double)(side - 1);
        y0 = (int)fy;
        y1 = (y0 + 1 < side) ? (y0 + 1) : y0;
        wy = fy - (double)y0;

        row0 = src_bgr + (crop_y + y0) * src_stride;
        row1 = src_bgr + (crop_y + y1) * src_stride;

        for (dx = 0; dx < DDZ_AVATAR_SIZE; ++dx) {
            double fx = ((double)dx + 0.5) * (double)side / (double)DDZ_AVATAR_SIZE - 0.5;
            int x0;
            int x1;
            double wx;
            const unsigned char* p00;
            const unsigned char* p10;
            const unsigned char* p01;
            const unsigned char* p11;
            double w00, w10, w01, w11;
            int ch;

            if (fx < 0.0) fx = 0.0;
            if (fx > (double)(side - 1)) fx = (double)(side - 1);
            x0 = (int)fx;
            x1 = (x0 + 1 < side) ? (x0 + 1) : x0;
            wx = fx - (double)x0;

            p00 = row0 + (crop_x + x0) * bytes_pp;
            p10 = row0 + (crop_x + x1) * bytes_pp;
            p01 = row1 + (crop_x + x0) * bytes_pp;
            p11 = row1 + (crop_x + x1) * bytes_pp;

            w00 = (1.0 - wx) * (1.0 - wy);
            w10 = wx * (1.0 - wy);
            w01 = (1.0 - wx) * wy;
            w11 = wx * wy;

            for (ch = 0; ch < 3; ++ch) {
                double val = (double)p00[ch] * w00 +
                             (double)p10[ch] * w10 +
                             (double)p01[ch] * w01 +
                             (double)p11[ch] * w11 + 0.5;
                dst_row[dx * 3 + ch] = (unsigned char)clamp_int((int)val, 0, 255);
            }
        }
    }

    return 1;
}

int ddz_avatar_encode_rgb24_bmp(const unsigned char* bgr24_topdown,
                                int width, int height,
                                unsigned char* out_bmp, int out_cap)
{
    int row_stride;
    int pixel_bytes;
    int total_bytes;
    int y;

    if (!bgr24_topdown || !out_bmp || width <= 0 || height <= 0) return -1;
    row_stride = ((width * 24 + 31) / 32) * 4;
    pixel_bytes = row_stride * height;
    total_bytes = 54 + pixel_bytes;
    if (out_cap < total_bytes) return -1;

    memset(out_bmp, 0, 54);
    out_bmp[0] = 'B';
    out_bmp[1] = 'M';
    write_u32_le(out_bmp + 2, (uint32_t)total_bytes);
    write_u32_le(out_bmp + 10, 54u);
    write_u32_le(out_bmp + 14, 40u);
    write_i32_le(out_bmp + 18, (int32_t)width);
    write_i32_le(out_bmp + 22, (int32_t)height);
    write_u16_le(out_bmp + 26, 1u);
    write_u16_le(out_bmp + 28, 24u);
    write_u32_le(out_bmp + 30, 0u);
    write_u32_le(out_bmp + 34, (uint32_t)pixel_bytes);

    for (y = 0; y < height; ++y) {
        const unsigned char* src_row = bgr24_topdown + (height - 1 - y) * width * 3;
        unsigned char* dst_row = out_bmp + 54 + y * row_stride;
        if (row_stride > width * 3) {
            memset(dst_row + width * 3, 0, (size_t)(row_stride - width * 3));
        }
        memcpy(dst_row, src_row, (size_t)(width * 3));
    }

    return total_bytes;
}

int ddz_avatar_decode_bmp_to_bgra(const unsigned char* bmp, int bmp_len,
                                  unsigned char* out_bgra, int out_cap)
{
    uint32_t bf_off = 0;
    int w = 0, h = 0, topdown = 0, bpp = 0, stride = 0;
    int dy, dx;

    if (!out_bgra || out_cap < DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4) return 0;
    if (!bmp || bmp_len <= 0 || bmp_len > DDZ_AVATAR_MAX_RAW_BYTES) return 0;
    if (!parse_bmp_header(bmp, bmp_len, &bf_off, &w, &h, &topdown, &bpp, &stride)) return 0;
    if (w != DDZ_AVATAR_SIZE || h != DDZ_AVATAR_SIZE) return 0;

    {
        int bytes_pp = bpp / 8;
        const unsigned char* pixels = bmp + bf_off;
        for (dy = 0; dy < DDZ_AVATAR_SIZE; ++dy) {
            int sy = topdown ? dy : (DDZ_AVATAR_SIZE - 1 - dy);
            const unsigned char* src_row = pixels + sy * stride;
            unsigned char* dst_row = out_bgra + dy * DDZ_AVATAR_SIZE * 4;
            for (dx = 0; dx < DDZ_AVATAR_SIZE; ++dx) {
                const unsigned char* sp = src_row + dx * bytes_pp;
                unsigned char* dp = dst_row + dx * 4;
                dp[0] = sp[0];
                dp[1] = sp[1];
                dp[2] = sp[2];
                dp[3] = 0xFFu;
            }
        }
    }
    return 1;
}

int ddz_avatar_load_bmp_file_to_256(const char* path,
                                    unsigned char* out_bmp, int out_cap)
{
    FILE* fp;
    long fsize;
    unsigned char* file_buf = NULL;
    unsigned char* top_buf = NULL;
    unsigned char* dst256 = NULL;
    uint32_t bf_off = 0;
    int w = 0, h = 0, topdown = 0, bpp = 0, stride = 0;
    int res = -1;

    if (!path || !*path || !out_bmp || out_cap < DDZ_AVATAR_BMP_BYTES) return -1;

    fp = fopen(path, "rb");
    if (!fp) return -1;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return -1; }
    fsize = ftell(fp);
    if (fsize < 54 || fsize > 64L * 1024L * 1024L) { fclose(fp); return -1; }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return -1; }

    file_buf = (unsigned char*)malloc((size_t)fsize);
    if (!file_buf) { fclose(fp); return -1; }
    if (fread(file_buf, 1, (size_t)fsize, fp) != (size_t)fsize) {
        free(file_buf);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    if (!parse_bmp_header(file_buf, (int)fsize, &bf_off, &w, &h, &topdown, &bpp, &stride)) {
        free(file_buf);
        return -1;
    }

    if (topdown) {
        dst256 = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 3));
        if (dst256 &&
            ddz_avatar_scale_bgr_to_256(file_buf + bf_off, w, h, stride, bpp, dst256)) {
            res = ddz_avatar_encode_rgb24_bmp(dst256, DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE,
                                              out_bmp, out_cap);
        }
    } else {
        int y;
        top_buf = (unsigned char*)malloc((size_t)stride * (size_t)h);
        dst256 = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 3));
        if (top_buf && dst256) {
            const unsigned char* src_pixels = file_buf + bf_off;
            for (y = 0; y < h; ++y) {
                memcpy(top_buf + y * stride,
                       src_pixels + (h - 1 - y) * stride,
                       (size_t)stride);
            }
            if (ddz_avatar_scale_bgr_to_256(top_buf, w, h, stride, bpp, dst256)) {
                res = ddz_avatar_encode_rgb24_bmp(dst256, DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE,
                                                  out_bmp, out_cap);
            }
        }
    }

    free(dst256);
    free(top_buf);
    free(file_buf);
    return res;
}
