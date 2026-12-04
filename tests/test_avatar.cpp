/* ============================================================================
 *  test_avatar.cpp -- Avatar codec, scaling, Base64 magic & protocol v2
 *                     unified dynamic resource (avatar + profile) sync tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "avatar_codec.h"
#include "sha256.h"
#include "res_store.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_AVATAR_PORT_1 19561
#define TEST_AVATAR_PORT_2 19562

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

static void av_remove_dir_recursive(const char* dir)
{
    char pat[512];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    if (!dir || !dir[0]) return;
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char sub[512];
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            snprintf(sub, sizeof(sub), "%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                av_remove_dir_recursive(sub);
            } else {
                DeleteFileA(sub);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

static unsigned char* make_256_bmp(unsigned char r, unsigned char g, unsigned char b,
                                   int pattern_seed, int* out_len)
{
    unsigned char* bgr = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 3));
    unsigned char* bmp = (unsigned char*)malloc((size_t)DDZ_AVATAR_BMP_BYTES);
    int y, x, len;

    if (!bgr || !bmp) {
        free(bgr);
        free(bmp);
        return NULL;
    }

    for (y = 0; y < DDZ_AVATAR_SIZE; ++y) {
        for (x = 0; x < DDZ_AVATAR_SIZE; ++x) {
            int idx = (y * DDZ_AVATAR_SIZE + x) * 3;
            bgr[idx + 0] = (unsigned char)((b + ((x * 3 + pattern_seed) & 0x1F)) & 0xFF);
            bgr[idx + 1] = (unsigned char)((g + ((y * 5 + pattern_seed) & 0x1F)) & 0xFF);
            bgr[idx + 2] = (unsigned char)((r + (((x ^ y) + pattern_seed) & 0x1F)) & 0xFF);
        }
    }

    len = ddz_avatar_encode_rgb24_bmp(bgr, DDZ_AVATAR_SIZE, DDZ_AVATAR_SIZE,
                                      bmp, DDZ_AVATAR_BMP_BYTES);
    free(bgr);
    if (len != DDZ_AVATAR_BMP_BYTES) {
        free(bmp);
        return NULL;
    }
    if (out_len) *out_len = len;
    return bmp;
}

static void write_u16_le_t(unsigned char* p, unsigned short v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
}

static void write_u32_le_t(unsigned char* p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static int write_arbitrary_bmp_file(const char* path, int w, int h, int fill_mode)
{
    int stride = ((w * 24 + 31) / 32) * 4;
    int px_bytes = stride * h;
    int total = 54 + px_bytes;
    unsigned char* buf = (unsigned char*)calloc(1, (size_t)total);
    FILE* fp;
    int y, x;

    if (!buf) return 0;
    buf[0] = 'B';
    buf[1] = 'M';
    write_u32_le_t(buf + 2, (unsigned int)total);
    write_u32_le_t(buf + 10, 54u);
    write_u32_le_t(buf + 14, 40u);
    write_u32_le_t(buf + 18, (unsigned int)w);
    write_u32_le_t(buf + 22, (unsigned int)h);
    write_u16_le_t(buf + 26, 1u);
    write_u16_le_t(buf + 28, 24u);
    write_u32_le_t(buf + 34, (unsigned int)px_bytes);

    for (y = 0; y < h; ++y) {
        int top_y = h - 1 - y;
        unsigned char* row = buf + 54 + y * stride;
        for (x = 0; x < w; ++x) {
            unsigned char b = 20, g = 40, r = 200;
            if (fill_mode == 1) {
                int side = (w < h) ? w : h;
                int x0 = (w - side) / 2;
                int y0 = (h - side) / 2;
                if (x >= x0 && x < x0 + side && top_y >= y0 && top_y < y0 + side) {
                    b = 10; g = 220; r = 10;
                } else {
                    b = 10; g = 10; r = 220;
                }
            }
            row[x * 3 + 0] = b;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = r;
        }
    }

    fp = fopen(path, "wb");
    if (!fp) { free(buf); return 0; }
    fwrite(buf, 1, (size_t)total, fp);
    fclose(fp);
    free(buf);
    return 1;
}

static void test_codec_and_scaling(void)
{
    unsigned char raw_in[64];
    char b64[128];
    unsigned char raw_out[64];
    int i, enc_len, dec_len;
    unsigned char* bmp256;
    int bmp256_len = 0;
    char* bmp_b64;
    int is_magic = -1;

    printf("[avatar] Base64, magic, BMP validation & scaling\n");

    for (i = 0; i < 64; ++i) raw_in[i] = (unsigned char)(i * 7 + 3);
    enc_len = ddz_b64_encode(raw_in, 18, b64, (int)sizeof(b64));
    check(enc_len == 24, "b64 encode 18 bytes == 24 chars");
    dec_len = ddz_b64_decode(b64, enc_len, raw_out, (int)sizeof(raw_out));
    check(dec_len == 18 && memcmp(raw_in, raw_out, 18) == 0, "b64 round-trip 18 bytes");

    enc_len = ddz_b64_encode(raw_in, 19, b64, (int)sizeof(b64));
    check(enc_len == 28, "b64 encode 19 bytes == 28 chars");
    dec_len = ddz_b64_decode(b64, enc_len, raw_out, (int)sizeof(raw_out));
    check(dec_len == 19 && memcmp(raw_in, raw_out, 19) == 0, "b64 round-trip 19 bytes");

    check(ddz_b64_decode("ABC", 3, raw_out, (int)sizeof(raw_out)) < 0,
          "b64 rejects non-multiple-of-4 length");
    check(ddz_b64_decode("AB$=", 4, raw_out, (int)sizeof(raw_out)) < 0,
          "b64 rejects invalid character");
    check(ddz_b64_decode("A=AA", 4, raw_out, (int)sizeof(raw_out)) < 0,
          "b64 rejects misplaced padding");

    /* Magic encoding & recognition */
    enc_len = ddz_avatar_encode_magic_b64(b64, (int)sizeof(b64));
    check(enc_len == 24 && strcmp(b64, "RERaX0RFRkFVTFRfQVZBVEFS") == 0,
          "magic Base64 encodes DDZ_DEFAULT_AVATAR deterministically");
    check(ddz_avatar_validate_b64(b64, enc_len, &is_magic) == 1 && is_magic == 1,
          "ddz_avatar_validate_b64 recognizes magic Base64");
    dec_len = ddz_b64_decode(b64, enc_len, raw_out, (int)sizeof(raw_out));
    check(ddz_avatar_is_magic_raw(raw_out, dec_len) == 1,
          "decoded magic raw matches DDZ_DEFAULT_AVATAR");

    /* Full 256x256 BMP Base64 validation */
    bmp256 = make_256_bmp(200, 100, 50, 11, &bmp256_len);
    check(bmp256 != NULL && bmp256_len == DDZ_AVATAR_BMP_BYTES, "make_256_bmp creates 196662-byte BMP");
    if (bmp256) {
        int b64_cap = ddz_b64_encoded_len(bmp256_len) + 1;
        bmp_b64 = (char*)malloc((size_t)b64_cap);
        check(bmp_b64 != NULL, "alloc b64 buffer for 256x256 BMP");
        if (bmp_b64) {
            int blen = ddz_b64_encode(bmp256, bmp256_len, bmp_b64, b64_cap);
            check(blen > 0 && blen <= DDZ_AVATAR_MAX_B64_LEN, "256x256 BMP Base64 within max len");
            check(ddz_avatar_validate_b64(bmp_b64, blen, &is_magic) == 1 && is_magic == 0,
                  "validate_b64 accepts 256x256 BMP with is_magic==0");
            free(bmp_b64);
        }
        free(bmp256);
    }

    /* Non-256x256 BMP file scaling */
    {
        const char* p64 = "build\\test_av_64.bmp";
        const char* p_land = "build\\test_av_land.bmp";
        const char* p_port = "build\\test_av_port.bmp";
        unsigned char* out_bmp = (unsigned char*)malloc((size_t)DDZ_AVATAR_BMP_BYTES);
        unsigned char* bgra = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4));
        int w = 0, h = 0, bpp = 0, len;

        CreateDirectoryA("build", NULL);
        check(out_bmp != NULL && bgra != NULL, "alloc scaling buffers");
        if (out_bmp && bgra) {
            check(write_arbitrary_bmp_file(p64, 64, 64, 0) == 1, "write 64x64 test BMP");
            len = ddz_avatar_load_bmp_file_to_256(p64, out_bmp, DDZ_AVATAR_BMP_BYTES);
            check(len == DDZ_AVATAR_BMP_BYTES &&
                  ddz_avatar_validate_bmp(out_bmp, len, &w, &h, &bpp) == 1 &&
                  w == 256 && h == 256 && bpp == 24,
                  "64x64 BMP scales to valid 256x256 24-bit BMP");
            check(ddz_avatar_decode_bmp_to_bgra(out_bmp, len, bgra, DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4) == 1 &&
                  bgra[0] == 20 && bgra[1] == 40 && bgra[2] == 200 && bgra[3] == 255,
                  "64x64 solid color preserved after scaling to 256x256");

            check(write_arbitrary_bmp_file(p_land, 512, 256, 1) == 1, "write 512x256 landscape BMP");
            len = ddz_avatar_load_bmp_file_to_256(p_land, out_bmp, DDZ_AVATAR_BMP_BYTES);
            check(len == DDZ_AVATAR_BMP_BYTES &&
                  ddz_avatar_decode_bmp_to_bgra(out_bmp, len, bgra, DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4) == 1,
                  "512x256 landscape BMP scales to 256x256");
            check(bgra[1] >= 200 && bgra[2] <= 30,
                  "512x256 center-crop keeps inner green square and trims side wings");

            check(write_arbitrary_bmp_file(p_port, 300, 500, 1) == 1, "write 300x500 portrait BMP");
            len = ddz_avatar_load_bmp_file_to_256(p_port, out_bmp, DDZ_AVATAR_BMP_BYTES);
            check(len == DDZ_AVATAR_BMP_BYTES &&
                  ddz_avatar_decode_bmp_to_bgra(out_bmp, len, bgra, DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4) == 1,
                  "300x500 portrait BMP scales to 256x256");
            check(bgra[1] >= 200 && bgra[2] <= 30,
                  "300x500 center-crop keeps inner green square and trims top/bottom");
        }
        free(out_bmp);
        free(bgra);
        remove(p64);
        remove(p_land);
        remove(p_port);
    }
}

typedef struct {
    DdzClient* cli;
    int        connected;
    int        seat_seen[DDZ_NUM_SEATS];
    int        avatar_ev_count[DDZ_NUM_SEATS];
    int        last_avatar_val[DDZ_NUM_SEATS];
    int        profile_ev_count[DDZ_NUM_SEATS];
    char       last_uid[DDZ_NUM_SEATS][DDZ_USER_ID_LEN];
    int        err_count;
    int        last_err;
} AvatarSpy;

static void reset_avatar_ev(AvatarSpy* sp)
{
    int i;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        sp->avatar_ev_count[i] = 0;
        sp->last_avatar_val[i] = -1;
        sp->profile_ev_count[i] = 0;
        sp->last_uid[i][0] = '\0';
    }
    sp->err_count = 0;
    sp->last_err = 0;
}

static void poll_avatar_spy(AvatarSpy* sp)
{
    DdzEvent ev[32];
    int n, i;
    if (!sp || !sp->cli) return;
    n = ddz_client_poll(sp->cli, ev, 32);
    if (n <= 0) return;
    for (i = 0; i < n; ++i) {
        if (ev[i].type == DDZ_EV_CONNECTED) {
            sp->connected = 1;
        } else if (ev[i].type == DDZ_EV_SEAT) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                sp->seat_seen[ev[i].seat] = 1;
            }
        } else if (ev[i].type == DDZ_EV_AVATAR) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                ++sp->avatar_ev_count[ev[i].seat];
                sp->last_avatar_val[ev[i].seat] = ev[i].value;
            }
        } else if (ev[i].type == DDZ_EV_PROFILE) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                ++sp->profile_ev_count[ev[i].seat];
                snprintf(sp->last_uid[ev[i].seat], DDZ_USER_ID_LEN, "%s", ev[i].text);
            }
        } else if (ev[i].type == DDZ_EV_ERROR) {
            ++sp->err_count;
            sp->last_err = ev[i].value;
        }
    }
}

static int wait_profile_uid(AvatarSpy* sp, int seat, const char* expected_uid, int timeout_ms)
{
    DWORD start = GetTickCount();
    char cur[DDZ_USER_ID_LEN];
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        cur[0] = '\0';
        ddz_client_seat_user_id(sp->cli, seat, cur, (int)sizeof(cur));
        if (strcmp(cur, expected_uid) == 0) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_connected_one(AvatarSpy* sp, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        if (sp->connected) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_seat_seen(AvatarSpy* sp, int seat, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        if (sp->seat_seen[seat]) return 1;
        Sleep(5);
    }
    return 0;
}

static int check_seat_bmp_eq(DdzClient* cli, int seat, const unsigned char* expected, int expected_len)
{
    unsigned char* got = (unsigned char*)malloc((size_t)DDZ_AVATAR_MAX_RAW_BYTES);
    int len;
    int ok;
    if (!got) return 0;
    len = ddz_client_seat_avatar_bmp(cli, seat, got, DDZ_AVATAR_MAX_RAW_BYTES);
    ok = (len == expected_len && memcmp(got, expected, (size_t)expected_len) == 0) ? 1 : 0;
    free(got);
    return ok;
}

static int wait_seat_custom_bmp(AvatarSpy* sp, int seat,
                                const unsigned char* expected, int expected_len,
                                int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        if (sp->last_avatar_val[seat] == 1 &&
            check_seat_bmp_eq(sp->cli, seat, expected, expected_len) == 1) {
            return 1;
        }
        Sleep(5);
    }
    return 0;
}

static int wait_seat_default_avatar(AvatarSpy* sp, int seat, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        if (sp->last_avatar_val[seat] == 0 &&
            ddz_client_seat_has_avatar(sp->cli, seat) == 0) {
            return 1;
        }
        Sleep(5);
    }
    return 0;
}

static void raw_flush_send(NetConn* c, int timeout_ms)
{
    DWORD t0 = GetTickCount();
    while (net_has_pending(c) && (int)(GetTickCount() - t0) < timeout_ms) {
        if (net_send_pending(c) < 0) break;
        Sleep(2);
    }
}

static int raw_send_res_put(NetConn* c, const char* key,
                            const unsigned char* data, int len)
{
    char sha[65];
    char cmd[256];
    int b64_cap;
    char* b64;
    int blen, off;

    if (len == 0) {
        snprintf(cmd, sizeof(cmd), "RES_PUT_BEGIN %s 0 -", key);
        if (net_send_line(c, cmd) != 0) return -1;
        if (net_send_line(c, "RES_PUT_END") != 0) return -1;
        raw_flush_send(c, 2000);
        return 0;
    }

    ddz_sha256_bytes_hex(data, (size_t)len, sha);
    snprintf(cmd, sizeof(cmd), "RES_PUT_BEGIN %s %d %s", key, len, sha);
    if (net_send_line(c, cmd) != 0) return -1;

    b64_cap = ddz_b64_encoded_len(len) + 1;
    b64 = (char*)malloc((size_t)b64_cap);
    if (!b64) return -1;
    blen = ddz_b64_encode(data, len, b64, b64_cap);
    if (blen < 0) { free(b64); return -1; }

    for (off = 0; off < blen; off += DDZ_RES_CHUNK_B64_LEN) {
        int chunk = blen - off;
        char line[DDZ_RES_LINE_MAX + 1];
        if (chunk > DDZ_RES_CHUNK_B64_LEN) chunk = DDZ_RES_CHUNK_B64_LEN;
        memcpy(line, "RES_PUT_DATA ", 13);
        memcpy(line + 13, b64 + off, (size_t)chunk);
        line[13 + chunk] = '\0';
        if (net_send_line(c, line) != 0) { free(b64); return -1; }
        raw_flush_send(c, 2000);
    }
    free(b64);

    if (net_send_line(c, "RES_PUT_END") != 0) return -1;
    raw_flush_send(c, 2000);
    return 0;
}

static int raw_recv_until_pong(NetConn* c, char* out_buf, int out_cap, int timeout_ms)
{
    DWORD t0 = GetTickCount();
    char* line = (char*)malloc((size_t)(DDZ_RES_LINE_MAX + 1));
    int pos = 0;
    int got_pong = 0;

    if (!line) return 0;
    if (out_buf && out_cap > 0) out_buf[0] = '\0';

    net_send_line(c, "PING");
    while ((int)(GetTickCount() - t0) < timeout_ms) {
        int r;
        net_send_pending(c);
        r = net_recv_line(c, line, DDZ_RES_LINE_MAX + 1);
        if (r > 0) {
            if (strcmp(line, "PONG") == 0) {
                got_pong = 1;
                break;
            }
            if (out_buf && pos + r + 2 < out_cap) {
                memcpy(out_buf + pos, line, (size_t)r);
                pos += r;
                out_buf[pos++] = '\n';
                out_buf[pos] = '\0';
            }
        } else if (r < 0) {
            break;
        } else {
            Sleep(5);
        }
    }
    free(line);
    return got_pong;
}

static int raw_res_get_bytes(NetConn* c, const char* key,
                             unsigned char* out_data, int out_cap,
                             int* out_len, int* out_err_code, int timeout_ms)
{
    char cmd[128];
    char* line = (char*)malloc((size_t)(DDZ_RES_LINE_MAX + 1));
    char* b64_buf = NULL;
    int b64_len = 0;
    int b64_cap = 0;
    int in_res = 0;
    int ok = 0;
    DWORD t0 = GetTickCount();

    if (out_len) *out_len = 0;
    if (out_err_code) *out_err_code = 0;
    if (!line) return 0;

    snprintf(cmd, sizeof(cmd), "RES_GET %s", key);
    net_send_line(c, cmd);

    while ((int)(GetTickCount() - t0) < timeout_ms) {
        int r;
        net_send_pending(c);
        r = net_recv_line(c, line, DDZ_RES_LINE_MAX + 1);
        if (r > 0) {
            if (strncmp(line, "ERR ", 4) == 0) {
                if (out_err_code) *out_err_code = atoi(line + 4);
                break;
            } else if (strncmp(line, "RES_BEGIN ", 10) == 0) {
                char rkey[DDZ_RES_KEY_LEN];
                int rsize = 0;
                char rsha[80];
                if (sscanf(line + 10, "%63s %d %79s", rkey, &rsize, rsha) == 3 &&
                    strcmp(rkey, key) == 0 && rsize >= 0) {
                    b64_cap = ddz_b64_encoded_len(rsize) + 16;
                    b64_buf = (char*)malloc((size_t)b64_cap);
                    b64_len = 0;
                    in_res = (b64_buf != NULL) ? 1 : 0;
                }
            } else if (in_res && strncmp(line, "RES_DATA ", 9) == 0) {
                char* sp = strchr(line + 9, ' ');
                if (sp && (size_t)(sp - (line + 9)) == strlen(key) &&
                    strncmp(line + 9, key, strlen(key)) == 0) {
                    const char* chunk = sp + 1;
                    int clen = (int)strlen(chunk);
                    if (b64_len + clen < b64_cap) {
                        memcpy(b64_buf + b64_len, chunk, (size_t)clen);
                        b64_len += clen;
                        b64_buf[b64_len] = '\0';
                    }
                }
            } else if (in_res && strncmp(line, "RES_END ", 8) == 0 &&
                       strcmp(line + 8, key) == 0) {
                int dec = ddz_b64_decode(b64_buf, b64_len, out_data, out_cap);
                if (dec >= 0) {
                    if (out_len) *out_len = dec;
                    ok = 1;
                }
                break;
            }
        } else if (r < 0) {
            break;
        } else {
            Sleep(5);
        }
    }

    free(b64_buf);
    free(line);
    return ok;
}

static void test_tcp_avatar_and_profile_sync(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    AvatarSpy sp[DDZ_NUM_SEATS];
    unsigned char* bmpA = NULL;
    unsigned char* bmpB = NULL;
    unsigned char* bmpC = NULL;
    unsigned char* bmpD = NULL;
    int lenA = 0, lenB = 0, lenC = 0, lenD = 0;
    char cache_dir[256];
    char uid_buf[DDZ_USER_ID_LEN];
    char magic_b64[64];
    char q_b64[64];
    int i;

    printf("[avatar] protocol v2 dynamic avatar + user_id sync (policy NONE)\n");
    ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));

    CreateDirectoryA("build", NULL);
    snprintf(cache_dir, sizeof(cache_dir), "build\\test_avatar_cache_%lu",
             (unsigned long)GetCurrentProcessId());
    av_remove_dir_recursive(cache_dir);

    bmpA = make_256_bmp(220, 40, 40, 1, &lenA);
    bmpB = make_256_bmp(40, 220, 40, 2, &lenB);
    bmpC = make_256_bmp(40, 40, 220, 3, &lenC);
    bmpD = make_256_bmp(220, 220, 40, 4, &lenD);
    check(bmpA && bmpB && bmpC && bmpD, "allocate 4 distinct 256x256 test BMPs");

    memset(sp, 0, sizeof(sp));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_AVATAR_PORT_1;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 10101u;
    cfg.res_policy = DDZ_RES_POLICY_NONE; /* Dynamic avatar/profile MUST work even under NONE */
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "avatar test server created (policy NONE)");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "avatar test server started");
    Sleep(30);

    /* 1. Client A joins with custom bmpA + user_id */
    sp[0].cli = ddz_client_new();
    check(ddz_client_set_cache_dir(sp[0].cli, cache_dir) == 0, "client A sets cache dir");
    check(ddz_client_set_avatar_bmp(sp[0].cli, bmpA, lenA) == 0, "client A sets bmpA before connect");
    check(ddz_client_set_user_id(sp[0].cli, "uid_alice_01") == 0, "client A sets user_id before connect");
    check(ddz_client_connect(sp[0].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Alice") == 0, "client A connects");
    check(wait_connected_one(&sp[0], 3000) == 1, "client A connected");
    check(wait_seat_custom_bmp(&sp[0], 0, bmpA, lenA, 3000) == 1,
          "client A receives own DDZ_EV_AVATAR (custom) and mirror holds exact bmpA");
    check(wait_profile_uid(&sp[0], 0, "uid_alice_01", 3000) == 1,
          "client A receives own profile user_id even under policy NONE");

    /* 2. Client B joins with custom bmpB + user_id -> B gets A, A gets B */
    sp[1].cli = ddz_client_new();
    check(ddz_client_set_cache_dir(sp[1].cli, cache_dir) == 0, "client B sets cache dir");
    check(ddz_client_set_avatar_bmp(sp[1].cli, bmpB, lenB) == 0, "client B sets bmpB before connect");
    check(ddz_client_set_user_id(sp[1].cli, "uid_bob.2") == 0, "client B sets user_id before connect");
    check(ddz_client_connect(sp[1].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Bob") == 0, "client B connects");
    check(wait_connected_one(&sp[1], 3000) == 1, "client B connected");
    check(wait_seat_custom_bmp(&sp[1], 0, bmpA, lenA, 3000) == 1,
          "newly joined B receives existing player A's exact bmpA");
    check(wait_profile_uid(&sp[1], 0, "uid_alice_01", 3000) == 1,
          "newly joined B receives existing player A's user_id");
    check(wait_seat_custom_bmp(&sp[1], 1, bmpB, lenB, 3000) == 1,
          "B holds exact bmpB for seat 1");
    check(wait_seat_custom_bmp(&sp[0], 1, bmpB, lenB, 3000) == 1,
          "existing client A receives newly joined B's exact bmpB");
    check(wait_profile_uid(&sp[0], 1, "uid_bob.2", 3000) == 1,
          "existing client A receives newly joined B's user_id");

    /* 3. Client C joins with NO avatar and NO user_id -> gets A & B; A & B see C fallback */
    sp[2].cli = ddz_client_new();
    check(ddz_client_set_cache_dir(sp[2].cli, cache_dir) == 0, "client C sets cache dir");
    check(ddz_client_connect(sp[2].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Carol") == 0,
          "client C connects without custom avatar");
    check(wait_connected_one(&sp[2], 3000) == 1, "client C connected");
    check(wait_seat_custom_bmp(&sp[2], 0, bmpA, lenA, 3000) == 1,
          "newly joined C receives A's exact bmpA");
    check(wait_seat_custom_bmp(&sp[2], 1, bmpB, lenB, 3000) == 1,
          "newly joined C receives B's exact bmpB");
    check(wait_profile_uid(&sp[2], 0, "uid_alice_01", 3000) == 1 &&
          wait_profile_uid(&sp[2], 1, "uid_bob.2", 3000) == 1,
          "newly joined C receives A & B profiles");
    check(wait_seat_seen(&sp[0], 2, 2000) == 1 && wait_seat_seen(&sp[1], 2, 2000) == 1,
          "A and B see C seated");
    Sleep(80);
    poll_avatar_spy(&sp[0]);
    poll_avatar_spy(&sp[1]);
    poll_avatar_spy(&sp[2]);
    check(ddz_client_seat_has_avatar(sp[2].cli, 2) == 0 &&
          ddz_client_seat_has_avatar(sp[0].cli, 2) == 0 &&
          ddz_client_seat_has_avatar(sp[1].cli, 2) == 0,
          "C without custom avatar falls back to default (has_avatar == 0 on all clients)");
    {
        int blen = ddz_client_seat_avatar_b64(sp[0].cli, 2, q_b64, (int)sizeof(q_b64));
        check(blen == 0 || (blen == (int)strlen(magic_b64) && strcmp(q_b64, magic_b64) == 0),
              "C default avatar b64 is empty or magic DDZ_DEFAULT_AVATAR");
    }
    check(ddz_client_seat_user_id(sp[0].cli, 2, uid_buf, (int)sizeof(uid_buf)) == 0,
          "C without user_id has empty seat user_id");

    /* 4. Mid-session update: C uploads bmpC + user_id, then clears both */
    reset_avatar_ev(&sp[0]);
    reset_avatar_ev(&sp[1]);
    reset_avatar_ev(&sp[2]);
    check(ddz_client_set_avatar_bmp(sp[2].cli, bmpC, lenC) == 0, "C updates avatar to bmpC mid-session");
    check(ddz_client_set_user_id(sp[2].cli, "uid_carol-3") == 0, "C updates user_id mid-session");
    check(wait_seat_custom_bmp(&sp[0], 2, bmpC, lenC, 3000) == 1,
          "A receives C's mid-session bmpC update");
    check(wait_seat_custom_bmp(&sp[1], 2, bmpC, lenC, 3000) == 1,
          "B receives C's mid-session bmpC update");
    check(wait_profile_uid(&sp[0], 2, "uid_carol-3", 3000) == 1 &&
          wait_profile_uid(&sp[1], 2, "uid_carol-3", 3000) == 1,
          "A and B receive C's mid-session user_id update");

    check(ddz_client_set_avatar_b64(sp[2].cli, NULL) == 0, "C clears avatar back to default mid-session");
    check(ddz_client_set_user_id(sp[2].cli, "") == 0, "C clears user_id mid-session");
    check(wait_seat_default_avatar(&sp[0], 2, 3000) == 1,
          "A receives C's avatar reset to default fallback");
    check(wait_profile_uid(&sp[0], 2, "", 3000) == 1,
          "A receives C's cleared user_id");

    /* 5. B disconnects -> seat 1 cleared -> Dave joins seat 1 with bmpD + user_id */
    ddz_client_free(sp[1].cli);
    sp[1].cli = NULL;
    {
        DWORD t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 1500) {
            poll_avatar_spy(&sp[0]);
            poll_avatar_spy(&sp[2]);
            if (ddz_client_seat_has_avatar(sp[0].cli, 1) == 0 &&
                ddz_client_seat_user_id(sp[0].cli, 1, uid_buf, (int)sizeof(uid_buf)) == 0) {
                break;
            }
            Sleep(5);
        }
    }
    check(ddz_client_seat_has_avatar(sp[0].cli, 1) == 0,
          "seat 1 avatar cleared on disconnect");
    check(ddz_client_seat_user_id(sp[0].cli, 1, uid_buf, (int)sizeof(uid_buf)) == 0,
          "seat 1 user_id cleared on disconnect");

    reset_avatar_ev(&sp[0]);
    reset_avatar_ev(&sp[2]);
    memset(&sp[1], 0, sizeof(sp[1]));
    sp[1].cli = ddz_client_new();
    check(ddz_client_set_cache_dir(sp[1].cli, cache_dir) == 0, "Dave sets cache dir");
    check(ddz_client_set_avatar_bmp(sp[1].cli, bmpD, lenD) == 0, "Dave sets bmpD");
    check(ddz_client_set_user_id(sp[1].cli, "uid_dave") == 0, "Dave sets user_id");
    check(ddz_client_connect(sp[1].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Dave") == 0,
          "Dave connects to seat 1");
    check(wait_connected_one(&sp[1], 3000) == 1, "Dave connected");
    check(wait_seat_custom_bmp(&sp[1], 0, bmpA, lenA, 3000) == 1,
          "Dave receives A's bmpA");
    check(wait_profile_uid(&sp[1], 0, "uid_alice_01", 3000) == 1,
          "Dave receives A's user_id");
    check(ddz_client_seat_has_avatar(sp[1].cli, 2) == 0,
          "Dave sees C has default avatar");
    check(wait_seat_custom_bmp(&sp[0], 1, bmpD, lenD, 3000) == 1,
          "A receives Dave's bmpD");
    check(wait_seat_custom_bmp(&sp[2], 1, bmpD, lenD, 3000) == 1,
          "C receives Dave's bmpD");
    check(wait_profile_uid(&sp[0], 1, "uid_dave", 3000) == 1 &&
          wait_profile_uid(&sp[2], 1, "uid_dave", 3000) == 1,
          "A and C receive Dave's user_id");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (sp[i].cli) ddz_client_free(sp[i].cli);
        sp[i].cli = NULL;
    }
    Sleep(40);

    /* 6. Raw TCP protocol v2 RES_PUT_* / RES_NOTIFY / RES_GET & zero side effects on errors */
    printf("[avatar] raw TCP v2 RES_PUT_* validation & zero side effects\n");
    {
        NetConn* raw = net_connect("127.0.0.1", TEST_AVATAR_PORT_1);
        char* resp = (char*)malloc(16384);
        unsigned char* fetched = (unsigned char*)malloc((size_t)DDZ_AVATAR_MAX_RAW_BYTES);
        char prof_buf[128];
        int prof_len;
        char sha_bmp[65];
        char sha_prof[65];
        char expect_notify[256];
        int flen = 0, ferr = 0;

        check(raw != NULL && resp != NULL && fetched != NULL, "raw TCP v2 test setup");
        if (raw && resp && fetched) {
            /* 6a. Pre-JOIN RES_PUT_BEGIN -> ERR 1003 NOT_JOINED */
            net_send_line(raw, "RES_PUT_BEGIN seat.0.avatar 0 -");
            check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1, "pre-JOIN pong received");
            check(strstr(resp, "ERR 1003 NOT_JOINED") != NULL,
                  "RES_PUT_BEGIN before JOIN returns ERR 1003 NOT_JOINED");

            /* 6b. JOIN seat 0 and upload valid bmpA + valid profile */
            net_send_line(raw, "JOIN RawTester");
            check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1, "JOIN pong received");
            check(strstr(resp, "HELLO 2 0") != NULL, "raw client receives HELLO 2 0");

            ddz_sha256_bytes_hex(bmpA, (size_t)lenA, sha_bmp);
            check(raw_send_res_put(raw, "seat.0.avatar", bmpA, lenA) == 0,
                  "raw RES_PUT_* sends valid 256x256 BMP");
            check(raw_recv_until_pong(raw, resp, 16384, 3000) == 1, "avatar upload pong");
            snprintf(expect_notify, sizeof(expect_notify),
                     "RES_NOTIFY seat.0.avatar bmp DYNAMIC %d %s", lenA, sha_bmp);
            check(strstr(resp, expect_notify) != NULL,
                  "server broadcasts RES_NOTIFY for uploaded seat.0.avatar");

            prof_len = ddz_profile_format("raw_user_1", "RawTester", prof_buf, (int)sizeof(prof_buf));
            check(prof_len > 0, "ddz_profile_format produces valid profile");
            ddz_sha256_bytes_hex((const unsigned char*)prof_buf, (size_t)prof_len, sha_prof);
            check(raw_send_res_put(raw, "seat.0.profile", (const unsigned char*)prof_buf, prof_len) == 0,
                  "raw RES_PUT_* sends valid profile");
            check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1, "profile upload pong");
            snprintf(expect_notify, sizeof(expect_notify),
                     "RES_NOTIFY seat.0.profile profile DYNAMIC %d %s", prof_len, sha_prof);
            check(strstr(resp, expect_notify) != NULL,
                  "server broadcasts RES_NOTIFY for uploaded seat.0.profile");

            /* 6c. Invalid RES_PUT_* & removed legacy AVATAR_BEGIN: zero side effects */
            {
                char bad_cmd[256];
                /* Removed legacy AVATAR_BEGIN command */
                net_send_line(raw, "AVATAR_BEGIN 4");
                check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                      strstr(resp, "ERR 1002 BAD_COMMAND") != NULL,
                      "legacy AVATAR_BEGIN after JOIN returns ERR 1002 BAD_COMMAND in protocol v2");

                /* Cross-seat write */
                snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_BEGIN seat.1.avatar 10 %s", sha_prof);
                net_send_line(raw, bad_cmd);
                check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                      strstr(resp, "ERR 1015 RES_INVALID") != NULL,
                      "cross-seat RES_PUT_BEGIN seat.1.avatar rejected with ERR 1015");

                /* Non-dynamic key */
                snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_BEGIN audio.bgm 10 %s", sha_prof);
                net_send_line(raw, bad_cmd);
                check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                      strstr(resp, "ERR 1015 RES_INVALID") != NULL,
                      "non-dynamic key RES_PUT_BEGIN audio.bgm rejected with ERR 1015");

                /* Oversize avatar */
                snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_BEGIN seat.0.avatar %d %s",
                         DDZ_AVATAR_MAX_RAW_BYTES + 1, sha_bmp);
                net_send_line(raw, bad_cmd);
                check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                      strstr(resp, "ERR 1016 RES_TOO_LARGE") != NULL,
                      "oversize avatar rejected with ERR 1016 RES_TOO_LARGE");

                /* Corrupted BMP / hash mismatch */
                {
                    const unsigned char bogus[16] = "NOT_A_VALID_BMP";
                    char sha_bogus[65];
                    ddz_sha256_bytes_hex(bogus, 15, sha_bogus);
                    snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_BEGIN seat.0.avatar 15 %s", sha_bogus);
                    net_send_line(raw, bad_cmd);
                    net_send_line(raw, "RES_PUT_DATA Tk9UX0FfVkFMSURfQk1Q");
                    net_send_line(raw, "RES_PUT_END");
                    check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                          strstr(resp, "ERR 1015 RES_INVALID") != NULL,
                          "non-BMP avatar payload rejected with ERR 1015 RES_INVALID");
                }

                /* Invalid profile (illegal space/bang in user_id) */
                {
                    const char* bad_prof = "user_id=bad id!\nnick=RawTester\n";
                    char bad_b64[128];
                    char sha_bad[65];
                    int bad_len = (int)strlen(bad_prof);
                    ddz_sha256_bytes_hex((const unsigned char*)bad_prof, (size_t)bad_len, sha_bad);
                    ddz_b64_encode((const unsigned char*)bad_prof, bad_len, bad_b64, (int)sizeof(bad_b64));
                    snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_BEGIN seat.0.profile %d %s", bad_len, sha_bad);
                    net_send_line(raw, bad_cmd);
                    snprintf(bad_cmd, sizeof(bad_cmd), "RES_PUT_DATA %s", bad_b64);
                    net_send_line(raw, bad_cmd);
                    net_send_line(raw, "RES_PUT_END");
                    check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                          strstr(resp, "ERR 1015 RES_INVALID") != NULL,
                          "malformed profile rejected with ERR 1015 RES_INVALID");
                }
            }

            /* 6d. Verify ZERO side effects: original bmpA and profile are still intact on server! */
            check(raw_res_get_bytes(raw, "seat.0.avatar", fetched, DDZ_AVATAR_MAX_RAW_BYTES,
                                    &flen, &ferr, 3000) == 1 &&
                  flen == lenA && memcmp(fetched, bmpA, (size_t)lenA) == 0,
                  "invalid RES_PUT_* had zero side effects on existing seat.0.avatar");
            check(raw_res_get_bytes(raw, "seat.0.profile", fetched, 1024,
                                    &flen, &ferr, 2000) == 1 &&
                  flen == prof_len && memcmp(fetched, prof_buf, (size_t)prof_len) == 0,
                  "invalid RES_PUT_* had zero side effects on existing seat.0.profile");

            /* 6e. Clear avatar slot via size=0 sha256=- */
            check(raw_send_res_put(raw, "seat.0.avatar", NULL, 0) == 0,
                  "raw RES_PUT_BEGIN seat.0.avatar 0 - clears slot");
            check(raw_recv_until_pong(raw, resp, 16384, 2000) == 1 &&
                  strstr(resp, "RES_NOTIFY seat.0.avatar bmp DYNAMIC 0 -") != NULL,
                  "clearing seat.0.avatar broadcasts RES_NOTIFY ... DYNAMIC 0 -");
            check(raw_res_get_bytes(raw, "seat.0.avatar", fetched, 1024,
                                    &flen, &ferr, 2000) == 0 &&
                  ferr == DDZ_ERR_RES_NOT_FOUND,
                  "RES_GET after clearing seat.0.avatar returns ERR 1014 RES_NOT_FOUND");
        }
        if (raw) net_close(raw);
        free(resp);
        free(fetched);
    }

    ddz_server_stop(srv);
    ddz_server_free(srv);

    /* 7. Bot room (preset bot + fill_bots) has default avatar & empty profile */
    printf("[avatar] bot room default avatar & profile\n");
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_AVATAR_PORT_2;
    cfg.bot_seats = 4; /* seat 2 is Bot3 */
    cfg.first_bidder = 0;
    cfg.seed = 20202u;
    cfg.res_policy = DDZ_RES_POLICY_NONE;
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "bot avatar test server created");
    if (srv) {
        AvatarSpy human;
        memset(&human, 0, sizeof(human));
        check(ddz_server_start_async(srv) == 0, "bot avatar test server started");
        Sleep(30);

        human.cli = ddz_client_new();
        check(ddz_client_set_cache_dir(human.cli, cache_dir) == 0, "human sets cache dir");
        check(ddz_client_set_avatar_bmp(human.cli, bmpA, lenA) == 0, "human sets bmpA");
        check(ddz_client_set_user_id(human.cli, "solo_human") == 0, "human sets user_id");
        check(ddz_client_connect(human.cli, "127.0.0.1", TEST_AVATAR_PORT_2, "Solo") == 0,
              "human connects");
        check(wait_connected_one(&human, 3000) == 1, "human connected to bot server");
        check(wait_seat_seen(&human, 2, 2000) == 1, "human sees preset Bot3 on seat 2");
        Sleep(60);
        poll_avatar_spy(&human);
        check(ddz_client_seat_has_avatar(human.cli, 2) == 0,
              "preset Bot3 uses default avatar (has_avatar == 0)");
        check(ddz_client_seat_user_id(human.cli, 2, uid_buf, (int)sizeof(uid_buf)) == 0,
              "preset Bot3 has empty user_id profile");

        check(ddz_server_fill_bots(srv) == 0, "fill_bots fills seat 1");
        check(wait_seat_seen(&human, 1, 2000) == 1, "human sees filled Bot2 on seat 1");
        Sleep(60);
        poll_avatar_spy(&human);
        check(ddz_client_seat_has_avatar(human.cli, 1) == 0,
              "filled Bot2 uses default avatar (has_avatar == 0)");
        check(ddz_client_seat_user_id(human.cli, 1, uid_buf, (int)sizeof(uid_buf)) == 0,
              "filled Bot2 has empty user_id profile");

        ddz_client_free(human.cli);
        ddz_server_stop(srv);
        ddz_server_free(srv);
    }

    av_remove_dir_recursive(cache_dir);
    free(bmpA);
    free(bmpB);
    free(bmpC);
    free(bmpD);
}

int main(void)
{
    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    test_codec_and_scaling();
    test_tcp_avatar_and_profile_sync();

    net_shutdown();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
