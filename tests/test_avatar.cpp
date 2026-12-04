/* ============================================================================
 *  test_avatar.cpp -- Avatar codec, scaling, Base64 magic & TCP sync tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "avatar_codec.h"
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
                /* Center square is green (0,220,0), outer wings are red (220,0,0) */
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

    /* Non-256x256 BMP file scaling (upscale 64x64, landscape 512x256, portrait 300x500) */
    {
        const char* p64 = "build\\test_av_64.bmp";
        const char* p_land = "build\\test_av_land.bmp";
        const char* p_port = "build\\test_av_port.bmp";
        unsigned char* out_bmp = (unsigned char*)malloc((size_t)DDZ_AVATAR_BMP_BYTES);
        unsigned char* bgra = (unsigned char*)malloc((size_t)(DDZ_AVATAR_SIZE * DDZ_AVATAR_SIZE * 4));
        int w = 0, h = 0, bpp = 0, len;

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
            /* Corner (0,0) must be inside center green crop, not red outer wing */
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
    int        avatar_ev_count[DDZ_NUM_SEATS];
    int        last_avatar_val[DDZ_NUM_SEATS];
    int        err_count;
    int        last_err;
} AvatarSpy;

static void reset_avatar_ev(AvatarSpy* sp)
{
    int i;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        sp->avatar_ev_count[i] = 0;
        sp->last_avatar_val[i] = -1;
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
        } else if (ev[i].type == DDZ_EV_AVATAR) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                ++sp->avatar_ev_count[ev[i].seat];
                sp->last_avatar_val[ev[i].seat] = ev[i].value;
            }
        } else if (ev[i].type == DDZ_EV_ERROR) {
            ++sp->err_count;
            sp->last_err = ev[i].value;
        }
    }
}

static int wait_avatar_event(AvatarSpy* sp, int seat, int target_cnt, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        poll_avatar_spy(sp);
        if (sp->avatar_ev_count[seat] >= target_cnt) return 1;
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

static void test_tcp_avatar_sync(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    AvatarSpy sp[DDZ_NUM_SEATS];
    unsigned char* bmpA = NULL;
    unsigned char* bmpB = NULL;
    unsigned char* bmpC = NULL;
    unsigned char* bmpD = NULL;
    int lenA = 0, lenB = 0, lenC = 0, lenD = 0;
    char magic_b64[64];
    char q_b64[64];
    int i;

    printf("[avatar] end-to-end TCP avatar broadcast & join sync\n");
    ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));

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
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "avatar test server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "avatar test server started");
    Sleep(30);

    /* 1. Client A joins with custom bmpA */
    sp[0].cli = ddz_client_new();
    check(ddz_client_set_avatar_bmp(sp[0].cli, bmpA, lenA) == 0, "client A sets bmpA before connect");
    check(ddz_client_connect(sp[0].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Alice") == 0, "client A connects");
    check(wait_connected_one(&sp[0], 3000) == 1, "client A connected");
    check(wait_avatar_event(&sp[0], 0, 1, 3000) == 1 && sp[0].last_avatar_val[0] == 1,
          "client A receives own DDZ_EV_AVATAR (custom)");
    check(check_seat_bmp_eq(sp[0].cli, 0, bmpA, lenA) == 1, "client A mirror holds exact bmpA");

    /* 2. Client B joins with custom bmpB -> B gets A, A gets B */
    sp[1].cli = ddz_client_new();
    check(ddz_client_set_avatar_bmp(sp[1].cli, bmpB, lenB) == 0, "client B sets bmpB before connect");
    check(ddz_client_connect(sp[1].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Bob") == 0, "client B connects");
    check(wait_connected_one(&sp[1], 3000) == 1, "client B connected");
    check(wait_avatar_event(&sp[1], 0, 1, 3000) == 1 && sp[1].last_avatar_val[0] == 1,
          "newly joined B receives existing player A's avatar");
    check(check_seat_bmp_eq(sp[1].cli, 0, bmpA, lenA) == 1, "B holds exact bmpA for seat 0");
    check(wait_avatar_event(&sp[1], 1, 1, 3000) == 1 &&
          check_seat_bmp_eq(sp[1].cli, 1, bmpB, lenB) == 1,
          "B holds exact bmpB for seat 1");
    check(wait_avatar_event(&sp[0], 1, 1, 3000) == 1 && sp[0].last_avatar_val[1] == 1 &&
          check_seat_bmp_eq(sp[0].cli, 1, bmpB, lenB) == 1,
          "existing client A receives newly joined B's exact bmpB");

    /* 3. Client C joins with NO avatar -> sends magic Base64; gets A & B; A & B get C's magic */
    sp[2].cli = ddz_client_new();
    check(ddz_client_connect(sp[2].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Carol") == 0, "client C connects without custom avatar");
    check(wait_connected_one(&sp[2], 3000) == 1, "client C connected");
    check(wait_avatar_event(&sp[2], 0, 1, 3000) == 1 && check_seat_bmp_eq(sp[2].cli, 0, bmpA, lenA) == 1,
          "newly joined C receives A's exact bmpA");
    check(wait_avatar_event(&sp[2], 1, 1, 3000) == 1 && check_seat_bmp_eq(sp[2].cli, 1, bmpB, lenB) == 1,
          "newly joined C receives B's exact bmpB");
    check(wait_avatar_event(&sp[2], 2, 1, 3000) == 1 && sp[2].last_avatar_val[2] == 0 &&
          ddz_client_seat_has_avatar(sp[2].cli, 2) == 0,
          "client C receives own magic fallback event");

    check(wait_avatar_event(&sp[0], 2, 1, 3000) == 1 && sp[0].last_avatar_val[2] == 0 &&
          ddz_client_seat_has_avatar(sp[0].cli, 2) == 0,
          "A sees C fell back to default text avatar (has_avatar == 0)");
    check(ddz_client_seat_avatar_b64(sp[0].cli, 2, q_b64, (int)sizeof(q_b64)) == (int)strlen(magic_b64) &&
          strcmp(q_b64, magic_b64) == 0,
          "A stores Base64 magic DDZ_DEFAULT_AVATAR for C");
    check(wait_avatar_event(&sp[1], 2, 1, 3000) == 1 && sp[1].last_avatar_val[2] == 0 &&
          ddz_client_seat_has_avatar(sp[1].cli, 2) == 0,
          "B sees C fell back to default text avatar");

    /* 4. Mid-session update: C uploads bmpC, then clears back to magic */
    reset_avatar_ev(&sp[0]);
    reset_avatar_ev(&sp[1]);
    reset_avatar_ev(&sp[2]);
    check(ddz_client_set_avatar_bmp(sp[2].cli, bmpC, lenC) == 0, "C updates avatar to bmpC mid-session");
    check(wait_avatar_event(&sp[0], 2, 1, 3000) == 1 && sp[0].last_avatar_val[2] == 1 &&
          check_seat_bmp_eq(sp[0].cli, 2, bmpC, lenC) == 1,
          "A receives C's mid-session bmpC update");
    check(wait_avatar_event(&sp[1], 2, 1, 3000) == 1 && sp[1].last_avatar_val[2] == 1 &&
          check_seat_bmp_eq(sp[1].cli, 2, bmpC, lenC) == 1,
          "B receives C's mid-session bmpC update");

    check(ddz_client_set_avatar_b64(sp[2].cli, NULL) == 0, "C clears avatar back to magic mid-session");
    check(wait_avatar_event(&sp[0], 2, 2, 3000) == 1 && sp[0].last_avatar_val[2] == 0 &&
          ddz_client_seat_has_avatar(sp[0].cli, 2) == 0,
          "A receives C's reset to magic fallback");

    /* 5. B disconnects -> seat 1 cleared -> Dave joins seat 1 with bmpD -> A & C get bmpD, Dave gets A & magic C */
    ddz_client_free(sp[1].cli);
    sp[1].cli = NULL;
    {
        DWORD t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 1000) {
            poll_avatar_spy(&sp[0]);
            poll_avatar_spy(&sp[2]);
            if (ddz_client_seat_has_avatar(sp[0].cli, 1) == 0) break;
            Sleep(5);
        }
    }
    check(ddz_client_seat_has_avatar(sp[0].cli, 1) == 0, "seat 1 avatar cleared on disconnect");

    reset_avatar_ev(&sp[0]);
    reset_avatar_ev(&sp[2]);
    memset(&sp[1], 0, sizeof(sp[1]));
    sp[1].cli = ddz_client_new();
    check(ddz_client_set_avatar_bmp(sp[1].cli, bmpD, lenD) == 0, "Dave sets bmpD");
    check(ddz_client_connect(sp[1].cli, "127.0.0.1", TEST_AVATAR_PORT_1, "Dave") == 0, "Dave connects to seat 1");
    check(wait_connected_one(&sp[1], 3000) == 1, "Dave connected");
    check(wait_avatar_event(&sp[1], 0, 1, 3000) == 1 && check_seat_bmp_eq(sp[1].cli, 0, bmpA, lenA) == 1,
          "Dave receives A's bmpA");
    check(wait_avatar_event(&sp[1], 2, 1, 3000) == 1 && sp[1].last_avatar_val[2] == 0,
          "Dave receives C's magic fallback");
    check(wait_avatar_event(&sp[0], 1, 1, 3000) == 1 && check_seat_bmp_eq(sp[0].cli, 1, bmpD, lenD) == 1,
          "A receives Dave's bmpD");
    check(wait_avatar_event(&sp[2], 1, 1, 3000) == 1 && check_seat_bmp_eq(sp[2].cli, 1, bmpD, lenD) == 1,
          "C receives Dave's bmpD");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (sp[i].cli) ddz_client_free(sp[i].cli);
        sp[i].cli = NULL;
    }

    /* 6. Raw TCP invalid avatar command handling (zero side effects) */
    {
        NetConn* raw = net_connect("127.0.0.1", TEST_AVATAR_PORT_1);
        char line[DDZ_LINE_MAX + 1];
        int got_hello = 0, got_err1 = 0, got_err2 = 0, got_err3 = 0;
        DWORD t0 = GetTickCount();

        check(raw != NULL, "raw TCP test connection succeeds");
        if (raw) {
            net_send_line(raw, "JOIN RawTester");
            net_send_line(raw, "AVATAR_BEGIN -5");
            net_send_line(raw, "AVATAR_BEGIN 4");
            net_send_line(raw, "AVATAR_DATA $$$$");
            net_send_line(raw, "AVATAR_END");
            net_send_line(raw, "PING");

            while ((int)(GetTickCount() - t0) < 2000) {
                int r;
                net_send_pending(raw);
                r = net_recv_line(raw, line, sizeof(line));
                if (r > 0) {
                    if (strncmp(line, "HELLO ", 6) == 0) got_hello = 1;
                    else if (strcmp(line, "ERR 1002 BAD_COMMAND") == 0) {
                        if (!got_err1) got_err1 = 1;
                        else if (!got_err2) got_err2 = 1;
                        else got_err3 = 1;
                    } else if (strcmp(line, "PONG") == 0) {
                        break;
                    }
                }
                Sleep(5);
            }
            net_close(raw);
        }
        check(got_hello && got_err1 && got_err2 && got_err3,
              "invalid AVATAR_BEGIN/DATA/END return ERR 1002 BAD_COMMAND and connection stays alive");
    }

    ddz_server_stop(srv);
    ddz_server_free(srv);

    /* 7. Bot room (preset bot + fill_bots) sends magic fallback avatars */
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_AVATAR_PORT_2;
    cfg.bot_seats = 4; /* seat 2 is Bot3 */
    cfg.first_bidder = 0;
    cfg.seed = 20202u;
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "bot avatar test server created");
    if (srv) {
        AvatarSpy human;
        memset(&human, 0, sizeof(human));
        check(ddz_server_start_async(srv) == 0, "bot avatar test server started");
        Sleep(30);

        human.cli = ddz_client_new();
        check(ddz_client_set_avatar_bmp(human.cli, bmpA, lenA) == 0, "human sets bmpA");
        check(ddz_client_connect(human.cli, "127.0.0.1", TEST_AVATAR_PORT_2, "Solo") == 0, "human connects");
        check(wait_connected_one(&human, 3000) == 1, "human connected to bot server");
        check(wait_avatar_event(&human, 2, 1, 3000) == 1 && human.last_avatar_val[2] == 0 &&
              ddz_client_seat_has_avatar(human.cli, 2) == 0,
              "human receives magic default avatar for preset Bot3");

        check(ddz_server_fill_bots(srv) == 0, "fill_bots fills seat 1");
        check(wait_avatar_event(&human, 1, 1, 3000) == 1 && human.last_avatar_val[1] == 0 &&
              ddz_client_seat_has_avatar(human.cli, 1) == 0,
              "human receives magic default avatar for filled Bot2");

        ddz_client_free(human.cli);
        ddz_server_stop(srv);
        ddz_server_free(srv);
    }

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
    test_tcp_avatar_sync();

    net_shutdown();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
