/* ============================================================================
 *  test_resources.cpp -- Protocol v2 Resource Download Phase end-to-end tests
 *
 *  Covers:
 *   1. SHA-256 FIPS 180-4 vectors & DdzResStore dir scan, limits, determinism,
 *      custom manifest.txt keys, and path-traversal rejection.
 *   2. Policy NONE: skip THEME download, RES_ACK SKIP, dynamic avatar+user_id.
 *   3. Policy REQUIRED (happy path): multi-chunk streaming, monotonic progress,
 *      SHA-256 verification, cache files, custom messages.txt, join & play.
 *   4. Policy REQUIRED (authoritative server gate): ERR 1013 RES_REQUIRED.
 *   5. Policy REQUIRED (persistent corruption): retry up to max, refuse JOIN.
 *   6. Policy REQUIRED (transient corruption): retry from scratch succeeds.
 *   7. Policy OPTIONAL (partial failure): warning, RES_ACK PARTIAL, join OK.
 *   8. Local cache zero-traffic hit & corrupt cache file detection/recovery.
 *   9. Cache stats & clear utilities.
 *  10. Independent user_id sync (DDZ_EV_PROFILE / ddz_client_seat_user_id).
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "ddz_protocol.h"
#include "messages.h"
#include "avatar_codec.h"
#include "sha256.h"
#include "res_store.h"
#include "tcp.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_RES_PORT_NONE_REAL   19611
#define TEST_RES_PORT_NONE_MOCK   19612
#define TEST_RES_PORT_REQ_HAPPY   19613
#define TEST_RES_PORT_REQ_GATE    19614
#define TEST_RES_PORT_REQ_FAIL    19615
#define TEST_RES_PORT_REQ_RETRY   19616
#define TEST_RES_PORT_OPT_WARN    19617
#define TEST_RES_PORT_CACHE_HIT   19618
#define TEST_RES_PORT_PROFILE     19619
#define TEST_RES_PORT_MULTIPACK   19620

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

/* ------------------------------------------------------ File / Dir Helpers */

static void remove_dir_recursive(const char* dir)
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
                remove_dir_recursive(sub);
            } else {
                DeleteFileA(sub);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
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

static int write_bytes_file(const char* path, const unsigned char* data, size_t len)
{
    FILE* fp = fopen(path, "wb");
    if (!fp) return 0;
    if (len > 0u && fwrite(data, 1u, len, fp) != len) {
        fclose(fp);
        return 0;
    }
    fclose(fp);
    return 1;
}

static unsigned char* make_pcm16_wav_bytes(int sample_count, int freq_seed, int* out_len)
{
    uint32_t data_bytes = (uint32_t)(sample_count * 2);
    uint32_t total = 44u + data_bytes;
    unsigned char* buf = (unsigned char*)malloc((size_t)total);
    int i;

    if (!buf) return NULL;
    memcpy(buf + 0, "RIFF", 4);
    write_u32_le(buf + 4, 36u + data_bytes);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    write_u32_le(buf + 16, 16u);
    write_u16_le(buf + 20, 1u);       /* PCM */
    write_u16_le(buf + 22, 1u);       /* mono */
    write_u32_le(buf + 24, 22050u);   /* sample rate */
    write_u32_le(buf + 28, 44100u);   /* byte rate */
    write_u16_le(buf + 32, 2u);       /* block align */
    write_u16_le(buf + 34, 16u);      /* bits per sample */
    memcpy(buf + 36, "data", 4);
    write_u32_le(buf + 40, data_bytes);

    for (i = 0; i < sample_count; ++i) {
        int16_t s = (int16_t)(((i * (17 + freq_seed)) % 16000) - 8000);
        write_u16_le(buf + 44 + i * 2, (uint16_t)s);
    }

    if (out_len) *out_len = (int)total;
    return buf;
}

static int write_pcm16_wav_file(const char* path, int sample_count, int freq_seed)
{
    int len = 0;
    unsigned char* buf = make_pcm16_wav_bytes(sample_count, freq_seed, &len);
    int ok;
    if (!buf) return 0;
    ok = write_bytes_file(path, buf, (size_t)len);
    free(buf);
    return ok;
}

static unsigned char* make_small_bmp_bytes(int w, int h, unsigned char r,
                                           unsigned char g, unsigned char b,
                                           int* out_len)
{
    int stride = ((w * 24 + 31) / 32) * 4;
    int px_bytes = stride * h;
    int total = 54 + px_bytes;
    unsigned char* buf = (unsigned char*)calloc(1, (size_t)total);
    int y, x;

    if (!buf) return NULL;
    buf[0] = 'B';
    buf[1] = 'M';
    write_u32_le(buf + 2, (uint32_t)total);
    write_u32_le(buf + 10, 54u);
    write_u32_le(buf + 14, 40u);
    write_u32_le(buf + 18, (uint32_t)w);
    write_u32_le(buf + 22, (uint32_t)h);
    write_u16_le(buf + 26, 1u);
    write_u16_le(buf + 28, 24u);
    write_u32_le(buf + 34, (uint32_t)px_bytes);

    for (y = 0; y < h; ++y) {
        unsigned char* row = buf + 54 + y * stride;
        for (x = 0; x < w; ++x) {
            row[x * 3 + 0] = (unsigned char)((b + x) & 0xFF);
            row[x * 3 + 1] = (unsigned char)((g + y) & 0xFF);
            row[x * 3 + 2] = r;
        }
    }

    if (out_len) *out_len = total;
    return buf;
}

static int write_small_bmp_file(const char* path, int w, int h,
                                unsigned char r, unsigned char g, unsigned char b)
{
    int len = 0;
    unsigned char* buf = make_small_bmp_bytes(w, h, r, g, b, &len);
    int ok;
    if (!buf) return 0;
    ok = write_bytes_file(path, buf, (size_t)len);
    free(buf);
    return ok;
}

static unsigned char* make_256_avatar_bmp(unsigned char r, unsigned char g, unsigned char b,
                                          int* out_len)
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
            bgr[idx + 0] = (unsigned char)((b + (x & 0x1F)) & 0xFF);
            bgr[idx + 1] = (unsigned char)((g + (y & 0x1F)) & 0xFF);
            bgr[idx + 2] = r;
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

/* Generates a complete synthetic theme resource directory:
   - audio/bgm.wav (~200KB PCM16 WAV for multi-chunk streaming)
   - audio/sfx/play.wav (minimal PCM16 WAV)
   - table/bg.bmp, cards/back.bmp, cards/0.bmp, cards/53.bmp
   - messages.txt (custom UTF-8 messages 101 & 102)
   - extra/banner.bmp + manifest.txt registering custom.banner
   Total = 8 THEME items. */
static int build_temp_theme_dir(const char* dir)
{
    char p[512];
    const char* msg_txt =
        "101\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB5\x8B\xE8\xAF\x95\xE6\xB6\x88\xE6\x81\xAF\xE4\xB8\x80\n"
        "102\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB5\x8B\xE8\xAF\x95\xE6\xB6\x88\xE6\x81\xAF\xE4\xBA\x8C\n";
    const char* manifest_txt =
        "# optional custom extensible resource\n"
        "custom.banner bmp extra/banner.bmp\n";

    remove_dir_recursive(dir);
    if (!CreateDirectoryA(dir, NULL)) return 0;

    snprintf(p, sizeof(p), "%s\\audio", dir);
    if (!CreateDirectoryA(p, NULL)) return 0;
    snprintf(p, sizeof(p), "%s\\audio\\sfx", dir);
    if (!CreateDirectoryA(p, NULL)) return 0;
    snprintf(p, sizeof(p), "%s\\table", dir);
    if (!CreateDirectoryA(p, NULL)) return 0;
    snprintf(p, sizeof(p), "%s\\cards", dir);
    if (!CreateDirectoryA(p, NULL)) return 0;
    snprintf(p, sizeof(p), "%s\\extra", dir);
    if (!CreateDirectoryA(p, NULL)) return 0;

    /* ~200KB synthetic WAV (102400 samples * 2 + 44 = 204844 bytes) */
    snprintf(p, sizeof(p), "%s\\audio\\bgm.wav", dir);
    if (!write_pcm16_wav_file(p, 102400, 3)) return 0;

    /* Minimal PCM16 WAV */
    snprintf(p, sizeof(p), "%s\\audio\\sfx\\play.wav", dir);
    if (!write_pcm16_wav_file(p, 128, 7)) return 0;

    /* Valid minimal BMP images */
    snprintf(p, sizeof(p), "%s\\table\\bg.bmp", dir);
    if (!write_small_bmp_file(p, 16, 16, 30, 120, 60)) return 0;

    snprintf(p, sizeof(p), "%s\\cards\\back.bmp", dir);
    if (!write_small_bmp_file(p, 12, 16, 180, 40, 40)) return 0;

    snprintf(p, sizeof(p), "%s\\cards\\0.bmp", dir);
    if (!write_small_bmp_file(p, 12, 16, 240, 240, 240)) return 0;

    snprintf(p, sizeof(p), "%s\\cards\\53.bmp", dir);
    if (!write_small_bmp_file(p, 12, 16, 220, 180, 20)) return 0;

    /* Custom UTF-8 messages.txt */
    snprintf(p, sizeof(p), "%s\\messages.txt", dir);
    if (!write_bytes_file(p, (const unsigned char*)msg_txt, strlen(msg_txt))) return 0;

    /* Optional manifest.txt custom extensible key */
    snprintf(p, sizeof(p), "%s\\extra\\banner.bmp", dir);
    if (!write_small_bmp_file(p, 24, 8, 50, 90, 200)) return 0;

    snprintf(p, sizeof(p), "%s\\manifest.txt", dir);
    if (!write_bytes_file(p, (const unsigned char*)manifest_txt, strlen(manifest_txt))) return 0;

    return 1;
}

/* ----------------------------------------------------- Tiny Mock TCP Server */

#define MOCK_MAX_ITEMS 4

typedef struct {
    char           key[DDZ_RES_KEY_LEN];
    char           type[DDZ_RES_TYPE_LEN];
    unsigned char* data;
    int            size;
    char           sha256[65];
    int            corrupt_attempts; /* -1 = always corrupt, N = corrupt first N RES_GETs, 0 = valid */
} MockResItem;

typedef struct {
    NetListener*     ln;
    HANDLE           th;
    CRITICAL_SECTION mu;
    volatile LONG    stop;
    int              policy;
    MockResItem      items[MOCK_MAX_ITEMS];
    int              item_count;
    char             manifest_sha256[65];
    uint64_t         total_bytes;

    /* Telemetry protected by mu */
    int              saw_res_hello;
    int              res_get_count;
    int              res_get_item_count[MOCK_MAX_ITEMS];
    int              saw_res_ack;
    char             ack_manifest[65];
    char             ack_status[16];
    int              saw_join;
    int              serve_attempt_item[MOCK_MAX_ITEMS];
} MockResServer;

static int mock_compare_idx(const MockResItem* items, int a, int b)
{
    return strcmp(items[a].key, items[b].key);
}

static void mock_compute_manifest(MockResServer* m)
{
    int order[MOCK_MAX_ITEMS];
    int i, j;
    DdzSha256Ctx ctx;
    unsigned char dig[32];

    m->total_bytes = 0u;
    if (m->item_count == 0 || m->policy == DDZ_RES_POLICY_NONE) {
        snprintf(m->manifest_sha256, sizeof(m->manifest_sha256), "-");
        return;
    }

    for (i = 0; i < m->item_count; ++i) order[i] = i;
    for (i = 0; i < m->item_count; ++i) {
        for (j = i + 1; j < m->item_count; ++j) {
            if (mock_compare_idx(m->items, order[j], order[i]) < 0) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }

    ddz_sha256_init(&ctx);
    for (i = 0; i < m->item_count; ++i) {
        const MockResItem* it = &m->items[order[i]];
        char line[256];
        int n = snprintf(line, sizeof(line), "%s %d %s\n", it->key, it->size, it->sha256);
        if (n > 0) ddz_sha256_update(&ctx, (const unsigned char*)line, (size_t)n);
        m->total_bytes += (uint64_t)it->size;
    }
    ddz_sha256_final(&ctx, dig);
    ddz_sha256_to_hex(dig, m->manifest_sha256);
}

static void mock_flush_conn(NetConn* c, volatile LONG* stop)
{
    DWORD t0 = GetTickCount();
    while (net_has_pending(c) && !(*stop) && (int)(GetTickCount() - t0) < 3000) {
        if (net_send_pending(c) < 0) break;
        Sleep(1);
    }
}

static void mock_send_item(NetConn* c, const MockResItem* it, int corrupt, volatile LONG* stop)
{
    char hdr[256];
    unsigned char* payload = (unsigned char*)malloc((size_t)it->size);
    int b64_cap;
    char* b64;
    int blen, off;

    if (!payload) return;
    memcpy(payload, it->data, (size_t)it->size);
    if (corrupt && it->size > 0) {
        /* Flip bytes while keeping identical size so SHA-256 verification fails */
        payload[0] ^= 0xFFu;
        payload[it->size - 1] ^= 0xAAu;
    }

    snprintf(hdr, sizeof(hdr), "RES_BEGIN %s %d %s", it->key, it->size, it->sha256);
    net_send_line(c, hdr);

    b64_cap = ddz_b64_encoded_len(it->size) + 1;
    b64 = (char*)malloc((size_t)b64_cap);
    if (b64) {
        blen = ddz_b64_encode(payload, it->size, b64, b64_cap);
        for (off = 0; off < blen; off += DDZ_RES_CHUNK_B64_LEN) {
            char line[DDZ_RES_LINE_MAX + 1];
            int chunk = blen - off;
            int prefix_len;
            if (chunk > DDZ_RES_CHUNK_B64_LEN) chunk = DDZ_RES_CHUNK_B64_LEN;
            prefix_len = snprintf(line, sizeof(line), "RES_DATA %s ", it->key);
            if (prefix_len > 0 && prefix_len + chunk < (int)sizeof(line)) {
                memcpy(line + prefix_len, b64 + off, (size_t)chunk);
                line[prefix_len + chunk] = '\0';
                net_send_line(c, line);
                mock_flush_conn(c, stop);
            }
        }
        free(b64);
    }
    free(payload);

    snprintf(hdr, sizeof(hdr), "RES_END %s", it->key);
    net_send_line(c, hdr);
    mock_flush_conn(c, stop);
}

static DWORD WINAPI mock_server_thread(LPVOID arg)
{
    MockResServer* m = (MockResServer*)arg;
    char* line = (char*)malloc((size_t)(DDZ_RES_LINE_MAX + 1));

    if (!line) return 0;

    while (!m->stop) {
        NetConn* c = net_accept(m->ln);
        if (!c) {
            Sleep(5);
            continue;
        }

        while (!m->stop) {
            int r;
            net_send_pending(c);
            r = net_recv_line(c, line, DDZ_RES_LINE_MAX + 1);
            if (r < 0) break;
            if (r == 0) {
                Sleep(2);
                continue;
            }

            if (strcmp(line, "RES_HELLO") == 0) {
                char resp[256];
                int i;
                int emit_count = (m->policy == DDZ_RES_POLICY_NONE) ? 0 : m->item_count;
                uint64_t emit_bytes = (m->policy == DDZ_RES_POLICY_NONE) ? 0u : m->total_bytes;

                EnterCriticalSection(&m->mu);
                ++m->saw_res_hello;
                LeaveCriticalSection(&m->mu);

                snprintf(resp, sizeof(resp), "RES_POLICY %s %s %d %llu",
                         ddz_res_policy_to_str(m->policy),
                         m->manifest_sha256,
                         emit_count,
                         (unsigned long long)emit_bytes);
                net_send_line(c, resp);
                for (i = 0; i < emit_count; ++i) {
                    snprintf(resp, sizeof(resp), "RES_ITEM %s %s THEME %d %s",
                             m->items[i].key, m->items[i].type,
                             m->items[i].size, m->items[i].sha256);
                    net_send_line(c, resp);
                }
                net_send_line(c, "RES_MANIFEST_END");
                mock_flush_conn(c, &m->stop);
            } else if (strncmp(line, "RES_GET ", 8) == 0) {
                const char* key = line + 8;
                int found = -1;
                int i;
                for (i = 0; i < m->item_count; ++i) {
                    if (strcmp(m->items[i].key, key) == 0) {
                        found = i;
                        break;
                    }
                }
                if (found < 0) {
                    net_send_line(c, "ERR 1014 RES_NOT_FOUND");
                    mock_flush_conn(c, &m->stop);
                } else {
                    int attempt;
                    int corrupt = 0;
                    EnterCriticalSection(&m->mu);
                    ++m->res_get_count;
                    ++m->res_get_item_count[found];
                    attempt = m->serve_attempt_item[found]++;
                    LeaveCriticalSection(&m->mu);

                    if (m->items[found].corrupt_attempts < 0) {
                        corrupt = 1;
                    } else if (attempt < m->items[found].corrupt_attempts) {
                        corrupt = 1;
                    }
                    mock_send_item(c, &m->items[found], corrupt, &m->stop);
                }
            } else if (strncmp(line, "RES_ACK ", 8) == 0) {
                char man[65];
                char st[16];
                man[0] = '\0';
                st[0] = '\0';
                if (sscanf(line + 8, "%64s %15s", man, st) == 2) {
                    EnterCriticalSection(&m->mu);
                    ++m->saw_res_ack;
                    snprintf(m->ack_manifest, sizeof(m->ack_manifest), "%s", man);
                    snprintf(m->ack_status, sizeof(m->ack_status), "%s", st);
                    LeaveCriticalSection(&m->mu);
                }
            } else if (strncmp(line, "JOIN ", 5) == 0) {
                char nick[DDZ_NICK_LEN];
                char resp[128];
                snprintf(nick, sizeof(nick), "%s", line + 5);
                EnterCriticalSection(&m->mu);
                ++m->saw_join;
                LeaveCriticalSection(&m->mu);

                net_send_line(c, "HELLO 2 0");
                snprintf(resp, sizeof(resp), "SEAT 0 %s", nick);
                net_send_line(c, resp);
                mock_flush_conn(c, &m->stop);
            } else if (strcmp(line, "PING") == 0) {
                net_send_line(c, "PONG");
                mock_flush_conn(c, &m->stop);
            } else if (strcmp(line, "QUIT") == 0) {
                break;
            }
        }
        net_close(c);
    }

    free(line);
    return 0;
}

static MockResServer* mock_server_new(int port, int policy)
{
    MockResServer* m = (MockResServer*)calloc(1, sizeof(MockResServer));
    if (!m) return NULL;
    m->ln = net_listen(port);
    if (!m->ln) {
        free(m);
        return NULL;
    }
    InitializeCriticalSection(&m->mu);
    m->policy = policy;
    snprintf(m->manifest_sha256, sizeof(m->manifest_sha256), "-");
    return m;
}

static int mock_server_add_item(MockResServer* m, const char* key, const char* type,
                                const unsigned char* data, int size, int corrupt_attempts)
{
    MockResItem* it;
    if (!m || m->item_count >= MOCK_MAX_ITEMS || !data || size <= 0) return -1;
    it = &m->items[m->item_count++];
    memset(it, 0, sizeof(*it));
    snprintf(it->key, sizeof(it->key), "%s", key);
    snprintf(it->type, sizeof(it->type), "%s", type);
    it->data = (unsigned char*)malloc((size_t)size);
    if (!it->data) {
        --m->item_count;
        return -1;
    }
    memcpy(it->data, data, (size_t)size);
    it->size = size;
    ddz_sha256_bytes_hex(data, (size_t)size, it->sha256);
    it->corrupt_attempts = corrupt_attempts;
    mock_compute_manifest(m);
    return 0;
}

static int mock_server_start(MockResServer* m)
{
    mock_compute_manifest(m);
    m->th = CreateThread(NULL, 0, mock_server_thread, m, 0, NULL);
    return (m->th != NULL) ? 0 : -1;
}

static void mock_server_reset_stats(MockResServer* m)
{
    int i;
    EnterCriticalSection(&m->mu);
    m->saw_res_hello = 0;
    m->res_get_count = 0;
    m->saw_res_ack = 0;
    m->ack_manifest[0] = '\0';
    m->ack_status[0] = '\0';
    m->saw_join = 0;
    for (i = 0; i < MOCK_MAX_ITEMS; ++i) {
        m->res_get_item_count[i] = 0;
        m->serve_attempt_item[i] = 0;
    }
    LeaveCriticalSection(&m->mu);
}

static void mock_server_free(MockResServer* m)
{
    int i;
    if (!m) return;
    InterlockedExchange(&m->stop, 1);
    if (m->th) {
        WaitForSingleObject(m->th, 3000);
        CloseHandle(m->th);
    }
    if (m->ln) net_listener_free(m->ln);
    DeleteCriticalSection(&m->mu);
    for (i = 0; i < m->item_count; ++i) {
        free(m->items[i].data);
    }
    free(m);
}

/* ----------------------------------------------------------- Event Collector */

typedef struct {
    int      connected;
    int      disconnected;
    int      res_ready;
    int      res_ready_policy;
    int      res_ready_ack;
    int      progress_events;
    int      progress_monotonic;
    uint64_t prev_done_bytes;
    int      max_retry_seen;
    int      warning_events;
    int      profile_events[DDZ_NUM_SEATS];
    int      avatar_events[DDZ_NUM_SEATS];
    int      started;
    int      hand_n;
    int      err_count;
    int      last_err;
} ResClientSpy;

static void spy_init(ResClientSpy* sp)
{
    memset(sp, 0, sizeof(*sp));
    sp->progress_monotonic = 1;
}

static void spy_poll_once(DdzClient* cli, ResClientSpy* sp)
{
    DdzEvent ev[32];
    int n, i;

    n = ddz_client_poll(cli, ev, 32);
    if (n < 0) {
        sp->disconnected = 1;
        return;
    }
    for (i = 0; i < n; ++i) {
        if (ev[i].type == DDZ_EV_CONNECTED) {
            sp->connected = 1;
        } else if (ev[i].type == DDZ_EV_DISCONNECTED) {
            sp->disconnected = 1;
        } else if (ev[i].type == DDZ_EV_RES_READY) {
            sp->res_ready = 1;
            sp->res_ready_policy = ev[i].value;
            sp->res_ready_ack = ev[i].scope;
        } else if (ev[i].type == DDZ_EV_RES_PROGRESS) {
            DdzResProgress p;
            ++sp->progress_events;
            if (ddz_client_res_progress(cli, &p) == 0) {
                if (p.done_bytes < sp->prev_done_bytes) {
                    sp->progress_monotonic = 0;
                }
                if (p.done_bytes > sp->prev_done_bytes) {
                    sp->prev_done_bytes = p.done_bytes;
                }
                if (p.retry_count > sp->max_retry_seen) {
                    sp->max_retry_seen = p.retry_count;
                }
            }
        } else if (ev[i].type == DDZ_EV_RES_WARNING) {
            ++sp->warning_events;
        } else if (ev[i].type == DDZ_EV_PROFILE) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                ++sp->profile_events[ev[i].seat];
            }
        } else if (ev[i].type == DDZ_EV_AVATAR) {
            if (ev[i].seat >= 0 && ev[i].seat < DDZ_NUM_SEATS) {
                ++sp->avatar_events[ev[i].seat];
            }
        } else if (ev[i].type == DDZ_EV_START) {
            sp->started = 1;
        } else if (ev[i].type == DDZ_EV_HAND) {
            sp->hand_n = ev[i].ncards;
        } else if (ev[i].type == DDZ_EV_ERROR) {
            ++sp->err_count;
            sp->last_err = ev[i].value;
        }
    }
}

static int wait_connected_or_disc(DdzClient* cli, ResClientSpy* sp, int timeout_ms)
{
    DWORD t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < timeout_ms) {
        spy_poll_once(cli, sp);
        if (sp->connected || sp->disconnected) return 1;
        Sleep(5);
    }
    return 0;
}

/* ------------------------------------------- Scenario 1: SHA-256 & res_store */

static void test_scenario_1_sha256_and_store(const char* theme_dir)
{
    char hex[65];
    DdzSha256Ctx ctx;
    unsigned char dig[32];
    DdzResStore* st1;
    DdzResStore* st2;
    DdzMessageCatalog cat;
    char err[256];
    int tcount = 0;
    uint64_t tbytes = 0;
    char bad_dir[256];
    char bad_path[320];

    printf("[resources 1] SHA-256 vectors & res_store scan/limits/determinism\n");

    /* FIPS 180-4 test vectors */
    ddz_sha256_bytes_hex((const unsigned char*)"", 0u, hex);
    check(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
          "SHA-256 empty string vector");

    ddz_sha256_bytes_hex((const unsigned char*)"abc", 3u, hex);
    check(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
          "SHA-256 'abc' vector");

    ddz_sha256_init(&ctx);
    ddz_sha256_update(&ctx, (const unsigned char*)"abcdbcdecdefdefgefghfghighij", 28u);
    ddz_sha256_update(&ctx, (const unsigned char*)"hijkijkljklmklmnlmnomnopnopq", 28u);
    ddz_sha256_final(&ctx, dig);
    ddz_sha256_to_hex(dig, hex);
    check(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
          "SHA-256 incremental multi-chunk 56-byte vector");

    check(ddz_sha256_is_valid_hex(hex) == 1, "valid lowercase 64-hex accepted");
    check(ddz_sha256_is_valid_hex("ABCDEF") == 0, "short/uppercase hex rejected");
    check(ddz_sha256_is_valid_hex("-") == 0, "dash rejected as sha256 hex");

    /* res_store load on generated theme_dir */
    st1 = ddz_res_store_new();
    st2 = ddz_res_store_new();
    check(st1 != NULL && st2 != NULL, "ddz_res_store_new succeeds");
    check(strcmp(ddz_res_store_manifest_sha256(st1), "-") == 0,
          "empty store manifest_sha256 is '-'");

    check(ddz_res_store_load_dir(st1, theme_dir, &cat, err, (int)sizeof(err)) == 0,
          "res_store loads generated theme directory cleanly");
    check(ddz_res_store_load_dir(st2, theme_dir, NULL, err, (int)sizeof(err)) == 0,
          "second res_store loads same directory cleanly");

    ddz_res_store_theme_totals(st1, &tcount, &tbytes);
    check(tcount == 8, "res_store scanned all 8 THEME items (bgm, sfx, 4 bmp, messages, custom.banner)");
    check(tbytes > 200000u, "res_store total_bytes includes ~200KB bgm.wav");
    check(ddz_res_store_find(st1, "audio.bgm") != NULL &&
          ddz_res_store_find(st1, "audio.sfx.play") != NULL &&
          ddz_res_store_find(st1, "table.bg") != NULL &&
          ddz_res_store_find(st1, "cards.back") != NULL &&
          ddz_res_store_find(st1, "cards.0") != NULL &&
          ddz_res_store_find(st1, "cards.53") != NULL &&
          ddz_res_store_find(st1, "messages") != NULL &&
          ddz_res_store_find(st1, "custom.banner") != NULL,
          "all conventional + manifest.txt extensible keys present");

    check(ddz_sha256_is_valid_hex(ddz_res_store_manifest_sha256(st1)) == 1,
          "non-empty store has valid 64-hex manifest_sha256");
    check(strcmp(ddz_res_store_manifest_sha256(st1), ddz_res_store_manifest_sha256(st2)) == 0,
          "manifest_sha256 is deterministic across loads");
    check(ddz_msg_catalog_count(&cat) == 2 &&
          ddz_msg_catalog_is_valid_id(&cat, 101) == 1 &&
          ddz_msg_catalog_is_valid_id(&cat, 102) == 1,
          "res_store populates custom DdzMessageCatalog from messages.txt");

    /* Path traversal in manifest.txt MUST be rejected without disturbing loaded store */
    snprintf(bad_dir, sizeof(bad_dir), "build\\test_res_bad_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(bad_dir);
    CreateDirectoryA(bad_dir, NULL);
    snprintf(bad_path, sizeof(bad_path), "%s\\manifest.txt", bad_dir);
    {
        const char* evil = "custom.evil bmp ../escape.bmp\n";
        write_bytes_file(bad_path, (const unsigned char*)evil, strlen(evil));
    }
    err[0] = '\0';
    check(ddz_res_store_load_dir(st1, bad_dir, NULL, err, (int)sizeof(err)) == -1,
          "manifest.txt path traversal '../escape.bmp' rejected");
    check(err[0] != '\0', "rejected manifest.txt writes ASCII error message");
    check(ddz_res_store_count(st1) == 8,
          "failed res_store_load_dir leaves existing store items intact");

    /* Invalid WAV header rejection */
    DeleteFileA(bad_path);
    snprintf(bad_path, sizeof(bad_path), "%s\\audio", bad_dir);
    CreateDirectoryA(bad_path, NULL);
    snprintf(bad_path, sizeof(bad_path), "%s\\audio\\bgm.wav", bad_dir);
    {
        const unsigned char not_wav[16] = "NOT_A_RIFF_WAV!";
        write_bytes_file(bad_path, not_wav, 15u);
    }
    check(ddz_res_store_load_dir(st1, bad_dir, NULL, err, (int)sizeof(err)) == -1,
          "invalid non-PCM16 WAV rejected by res_store_load_dir");

    remove_dir_recursive(bad_dir);
    ddz_res_store_free(st1);
    ddz_res_store_free(st2);
}

/* ------------------------------------------- Scenario 2: Policy NONE */

static void test_scenario_2_policy_none(const char* theme_dir)
{
    char cache_dir[256];
    DdzServerConfig cfg;
    DdzServer* srv;
    DdzClient* cliA;
    DdzClient* cliB;
    ResClientSpy spyA, spyB;
    unsigned char* bmpA;
    int lenA = 0;
    char uid_buf[DDZ_USER_ID_LEN];
    MockResServer* mock;
    DdzClient* cliM;
    ResClientSpy spyM;
    unsigned char dummy[32];
    int i;
    DWORD t0;

    printf("[resources 2] policy NONE: skips THEME, sends RES_ACK SKIP, syncs avatar+user_id\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache2_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    /* 2a. Mock server confirms exact wire behavior: RES_ACK - SKIP, 0 RES_GET, immediate JOIN */
    for (i = 0; i < 32; ++i) dummy[i] = (unsigned char)(i + 1);
    mock = mock_server_new(TEST_RES_PORT_NONE_MOCK, DDZ_RES_POLICY_NONE);
    check(mock != NULL, "NONE mock server created");
    if (mock) {
        mock_server_add_item(mock, "table.bg", "bmp", dummy, 32, 0);
        check(mock_server_start(mock) == 0, "NONE mock server started");
        Sleep(20);

        cliM = ddz_client_new();
        spy_init(&spyM);
        ddz_client_set_cache_dir(cliM, cache_dir);
        check(ddz_client_connect(cliM, "127.0.0.1", TEST_RES_PORT_NONE_MOCK, "SkipClient") == 0,
              "client connects to NONE mock server");
        check(wait_connected_or_disc(cliM, &spyM, 3000) == 1 && spyM.connected == 1,
              "client joins NONE mock server immediately");
        check(spyM.res_ready == 1 &&
              spyM.res_ready_policy == DDZ_RES_POLICY_NONE &&
              spyM.res_ready_ack == DDZ_RES_ACK_SKIP,
              "DDZ_EV_RES_READY reports policy=NONE and ack=SKIP");

        EnterCriticalSection(&mock->mu);
        check(mock->saw_res_hello >= 1, "client sent RES_HELLO");
        check(mock->res_get_count == 0, "policy NONE skips all THEME RES_GET downloads");
        check(mock->saw_res_ack >= 1 && strcmp(mock->ack_status, "SKIP") == 0,
              "client sent RES_ACK ... SKIP under policy NONE");
        check(mock->saw_join >= 1, "client sent JOIN immediately after RES_ACK SKIP");
        LeaveCriticalSection(&mock->mu);

        ddz_client_free(cliM);
        mock_server_free(mock);
    }

    /* 2b. Real DdzServer with policy NONE still syncs dynamic avatar + user_id */
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_RES_PORT_NONE_REAL;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 2020u;
    cfg.res_policy = DDZ_RES_POLICY_NONE;
    snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s", theme_dir);

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "real NONE server created");
    if (srv) {
        check(ddz_server_start_async(srv) == 0, "real NONE server started");
        Sleep(30);

        bmpA = make_256_avatar_bmp(200, 60, 80, &lenA);
        cliA = ddz_client_new();
        cliB = ddz_client_new();
        spy_init(&spyA);
        spy_init(&spyB);
        ddz_client_set_cache_dir(cliA, cache_dir);
        ddz_client_set_cache_dir(cliB, cache_dir);
        check(ddz_client_set_avatar_bmp(cliA, bmpA, lenA) == 0, "cliA sets avatar");
        check(ddz_client_set_user_id(cliA, "none_uid_A") == 0, "cliA sets user_id");
        check(ddz_client_set_user_id(cliB, "none_uid_B") == 0, "cliB sets user_id");

        check(ddz_client_connect(cliA, "127.0.0.1", TEST_RES_PORT_NONE_REAL, "NoneA") == 0,
              "cliA connects to real NONE server");
        check(wait_connected_or_disc(cliA, &spyA, 3000) == 1 && spyA.connected == 1,
              "cliA joins real NONE server");
        check(ddz_client_res_policy(cliA) == DDZ_RES_POLICY_NONE,
              "cliA reports policy NONE");
        check(ddz_client_res_count(cliA) == 0,
              "cliA downloaded 0 THEME items under policy NONE");

        check(ddz_client_connect(cliB, "127.0.0.1", TEST_RES_PORT_NONE_REAL, "NoneB") == 0,
              "cliB connects to real NONE server");
        check(wait_connected_or_disc(cliB, &spyB, 3000) == 1 && spyB.connected == 1,
              "cliB joins real NONE server");

        t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 3000) {
            spy_poll_once(cliA, &spyA);
            spy_poll_once(cliB, &spyB);
            uid_buf[0] = '\0';
            ddz_client_seat_user_id(cliB, 0, uid_buf, (int)sizeof(uid_buf));
            if (ddz_client_seat_has_avatar(cliB, 0) == 1 && strcmp(uid_buf, "none_uid_A") == 0) {
                char uid_b[DDZ_USER_ID_LEN];
                uid_b[0] = '\0';
                ddz_client_seat_user_id(cliA, 1, uid_b, (int)sizeof(uid_b));
                if (strcmp(uid_b, "none_uid_B") == 0) break;
            }
            Sleep(5);
        }
        check(ddz_client_seat_has_avatar(cliB, 0) == 1,
              "under policy NONE, cliB still receives cliA custom avatar");
        uid_buf[0] = '\0';
        ddz_client_seat_user_id(cliB, 0, uid_buf, (int)sizeof(uid_buf));
        check(strcmp(uid_buf, "none_uid_A") == 0,
              "under policy NONE, cliB still receives cliA user_id");
        uid_buf[0] = '\0';
        ddz_client_seat_user_id(cliA, 1, uid_buf, (int)sizeof(uid_buf));
        check(strcmp(uid_buf, "none_uid_B") == 0,
              "under policy NONE, cliA still receives cliB user_id");

        ddz_client_free(cliA);
        ddz_client_free(cliB);
        free(bmpA);
        ddz_server_stop(srv);
        ddz_server_free(srv);
    }

    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 3: REQUIRED happy path */

static void test_scenario_3_required_happy(const char* theme_dir)
{
    char cache_dir[256];
    DdzServerConfig cfg;
    DdzServer* srv;
    DdzClient* cli;
    ResClientSpy spy;
    DdzResProgress prog;
    const char* keys[8] = {
        "audio.bgm", "audio.sfx.play", "table.bg", "cards.back",
        "cards.0", "cards.53", "messages", "custom.banner"
    };
    const char* orig_rels[8] = {
        "audio\\bgm.wav", "audio\\sfx\\play.wav", "table\\bg.bmp", "cards\\back.bmp",
        "cards\\0.bmp", "cards\\53.bmp", "messages.txt", "extra\\banner.bmp"
    };
    const char* expect_m101 = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB5\x8B\xE8\xAF\x95\xE6\xB6\x88\xE6\x81\xAF\xE4\xB8\x80";
    char msg_buf[DDZ_MSG_TEXT_CAP];
    int i;
    DWORD t0;

    printf("[resources 3] policy REQUIRED happy path: multi-chunk, progress, SHA-256, cache, play\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache3_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_RES_PORT_REQ_HAPPY;
    cfg.bot_seats = 6; /* seats 1 & 2 are bots so 1 human can READY and play */
    cfg.first_bidder = 0;
    cfg.seed = 3030u;
    cfg.res_policy = DDZ_RES_POLICY_REQUIRED;
    snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s", theme_dir);

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "REQUIRED happy server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "REQUIRED happy server started");
    Sleep(30);

    cli = ddz_client_new();
    spy_init(&spy);
    check(ddz_client_set_cache_dir(cli, cache_dir) == 0, "client sets isolated cache dir");
    check(ddz_client_connect_async(cli, "127.0.0.1", TEST_RES_PORT_REQ_HAPPY, "HappyPlayer", 8000) == 0,
          "client starts async connect to REQUIRED server");

    check(wait_connected_or_disc(cli, &spy, 10000) == 1 && spy.connected == 1,
          "client completes REQUIRED download and receives DDZ_EV_CONNECTED");
    check(spy.res_ready == 1 &&
          spy.res_ready_policy == DDZ_RES_POLICY_REQUIRED &&
          spy.res_ready_ack == DDZ_RES_ACK_OK,
          "DDZ_EV_RES_READY reports policy=REQUIRED, ack=OK");
    check(spy.progress_events >= 2,
          "multiple DDZ_EV_RES_PROGRESS events emitted during multi-chunk download");
    check(spy.progress_monotonic == 1,
          "DDZ_EV_RES_PROGRESS done_bytes increases monotonically");
    check(spy.warning_events == 0 && ddz_client_res_warning_count(cli) == 0,
          "zero resource warnings on clean REQUIRED download");

    memset(&prog, 0, sizeof(prog));
    check(ddz_client_res_progress(cli, &prog) == 0, "ddz_client_res_progress succeeds");
    check(prog.stage == DDZ_RES_STAGE_DONE, "final resource stage == DDZ_RES_STAGE_DONE");
    check(prog.total_items == 8 && prog.done_items == 8 && prog.failed_items == 0,
          "final progress done_items == total_items == 8, failed == 0");
    check(prog.total_bytes > 200000u && prog.done_bytes == prog.total_bytes,
          "final progress done_bytes == total_bytes (>200KB)");

    /* Verify every cached file matches original file's SHA-256 */
    check(ddz_client_res_count(cli) == 8, "ddz_client_res_count == 8");
    for (i = 0; i < 8; ++i) {
        char cached_path[DDZ_RES_PATH_MAX];
        char orig_path[512];
        char h_cached[65], h_orig[65];
        uint64_t sz_c = 0, sz_o = 0;

        cached_path[0] = '\0';
        check(ddz_client_res_path(cli, keys[i], cached_path, (int)sizeof(cached_path)) > 0,
              "ddz_client_res_path finds downloaded key");
        snprintf(orig_path, sizeof(orig_path), "%s\\%s", theme_dir, orig_rels[i]);
        check(ddz_sha256_file_hex(cached_path, h_cached, &sz_c) == 0 &&
              ddz_sha256_file_hex(orig_path, h_orig, &sz_o) == 0 &&
              sz_c == sz_o && strcmp(h_cached, h_orig) == 0,
              "cached file on disk matches original SHA-256 and size");
    }

    /* Verify enumeration via ddz_client_res_key_at */
    {
        char kbuf[DDZ_RES_KEY_LEN];
        char pbuf[DDZ_RES_PATH_MAX];
        check(ddz_client_res_key_at(cli, 0, kbuf, (int)sizeof(kbuf),
                                    pbuf, (int)sizeof(pbuf)) == 1 &&
              kbuf[0] != '\0' && pbuf[0] != '\0',
              "ddz_client_res_key_at(0) returns key and path");
        check(ddz_client_res_key_at(cli, 8, kbuf, (int)sizeof(kbuf),
                                    pbuf, (int)sizeof(pbuf)) == 0,
              "ddz_client_res_key_at(out-of-bounds) returns 0");
    }

    /* Verify custom messages catalog loaded */
    check(ddz_client_msg_count(cli) == 2, "client loaded 2 custom room messages");
    msg_buf[0] = '\0';
    check(ddz_client_msg_text(cli, 101, msg_buf, (int)sizeof(msg_buf)) > 0 &&
          strcmp(msg_buf, expect_m101) == 0,
          "client resolves custom message 101 UTF-8 text");

    /* Verify client can READY and start a game cleanly after REQUIRED resource download */
    check(ddz_client_ready(cli) == 0, "client sends READY after resource phase");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 3000) {
        spy_poll_once(cli, &spy);
        if (spy.started && spy.hand_n == 17) break;
        Sleep(5);
    }
    check(spy.started == 1 && spy.hand_n == 17,
          "game starts cleanly with 17 cards dealt after REQUIRED resource download");

    ddz_client_free(cli);
    ddz_server_stop(srv);
    ddz_server_free(srv);
    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 4: REQUIRED server gate */

static int raw_expect_1013_and_close(int port, const char* pre_ack_line, const char* nick)
{
    NetConn* c = net_connect("127.0.0.1", port);
    char line[DDZ_LINE_MAX + 1];
    char join_cmd[64];
    int got_1013 = 0;
    int closed = 0;
    DWORD t0 = GetTickCount();

    if (!c) return 0;
    if (pre_ack_line && pre_ack_line[0]) {
        net_send_line(c, pre_ack_line);
    }
    snprintf(join_cmd, sizeof(join_cmd), "JOIN %s", nick);
    net_send_line(c, join_cmd);

    while ((int)(GetTickCount() - t0) < 2000) {
        int r;
        net_send_pending(c);
        r = net_recv_line(c, line, (int)sizeof(line));
        if (r > 0) {
            if (strcmp(line, "ERR 1013 RES_REQUIRED") == 0) got_1013 = 1;
        } else if (r < 0) {
            closed = 1;
            break;
        } else {
            Sleep(5);
        }
    }
    net_close(c);
    return (got_1013 && closed) ? 1 : 0;
}

static void test_scenario_4_required_gate(const char* theme_dir)
{
    DdzServerConfig cfg;
    DdzServer* srv;
    char real_manifest[65];
    char ack_line[128];
    NetConn* raw;
    char line[DDZ_LINE_MAX + 1];
    DWORD t0;
    int got_hello = 0;

    printf("[resources 4] policy REQUIRED authoritative server gate (ERR 1013 RES_REQUIRED)\n");

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_RES_PORT_REQ_GATE;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 4040u;
    cfg.res_policy = DDZ_RES_POLICY_REQUIRED;
    snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s", theme_dir);

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "REQUIRED gate server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "REQUIRED gate server started");
    Sleep(30);

    /* Query real manifest_sha256 via RES_HELLO */
    real_manifest[0] = '\0';
    raw = net_connect("127.0.0.1", TEST_RES_PORT_REQ_GATE);
    check(raw != NULL, "raw probe client connects for RES_HELLO");
    if (raw) {
        net_send_line(raw, "RES_HELLO");
        t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 2000) {
            int r;
            net_send_pending(raw);
            r = net_recv_line(raw, line, (int)sizeof(line));
            if (r > 0) {
                if (strncmp(line, "RES_POLICY ", 11) == 0) {
                    char pol[16];
                    if (sscanf(line + 11, "%15s %64s", pol, real_manifest) == 2) {
                        check(strcmp(pol, "REQUIRED") == 0, "RES_POLICY reports REQUIRED");
                    }
                } else if (strcmp(line, "RES_MANIFEST_END") == 0) {
                    break;
                }
            } else if (r < 0) {
                break;
            } else {
                Sleep(5);
            }
        }
        net_close(raw);
    }
    check(ddz_sha256_is_valid_hex(real_manifest) == 1, "received valid manifest_sha256");

    /* 4a. JOIN without RES_ACK -> ERR 1013 + close */
    check(raw_expect_1013_and_close(TEST_RES_PORT_REQ_GATE, NULL, "NoAck") == 1,
          "JOIN without RES_ACK gets ERR 1013 RES_REQUIRED and connection closed");

    /* 4b. JOIN with wrong manifest SHA-256 -> ERR 1013 + close */
    check(raw_expect_1013_and_close(
              TEST_RES_PORT_REQ_GATE,
              "RES_ACK 0000000000000000000000000000000000000000000000000000000000000000 OK",
              "WrongSha") == 1,
          "JOIN with wrong manifest SHA-256 gets ERR 1013 RES_REQUIRED and close");

    /* 4c. JOIN with RES_ACK <real_manifest> PARTIAL -> ERR 1013 + close */
    snprintf(ack_line, sizeof(ack_line), "RES_ACK %s PARTIAL", real_manifest);
    check(raw_expect_1013_and_close(TEST_RES_PORT_REQ_GATE, ack_line, "PartialAck") == 1,
          "JOIN with RES_ACK PARTIAL under REQUIRED gets ERR 1013 RES_REQUIRED and close");

    /* 4d. PROBE confirms 0 seats occupied after all rejected JOINs */
    raw = net_connect("127.0.0.1", TEST_RES_PORT_REQ_GATE);
    if (raw) {
        char expect_room[128];
        snprintf(expect_room, sizeof(expect_room), "ROOM 2 %d 0 0 3 0 - REQUIRED",
                 TEST_RES_PORT_REQ_GATE);
        net_send_line(raw, "PROBE");
        line[0] = '\0';
        t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 2000) {
            int r;
            net_send_pending(raw);
            r = net_recv_line(raw, line, (int)sizeof(line));
            if (r > 0) break;
            if (r < 0) break;
            Sleep(5);
        }
        check(strcmp(line, expect_room) == 0,
              "rejected JOINs occupied 0 seats (PROBE shows 0/3 REQUIRED)");
        net_close(raw);
    }

    /* 4e. Valid RES_ACK <real_manifest> OK followed by JOIN succeeds */
    raw = net_connect("127.0.0.1", TEST_RES_PORT_REQ_GATE);
    if (raw) {
        snprintf(ack_line, sizeof(ack_line), "RES_ACK %s OK", real_manifest);
        net_send_line(raw, ack_line);
        net_send_line(raw, "JOIN ValidGate");
        t0 = GetTickCount();
        while ((int)(GetTickCount() - t0) < 2000) {
            int r;
            net_send_pending(raw);
            r = net_recv_line(raw, line, (int)sizeof(line));
            if (r > 0) {
                if (strcmp(line, "HELLO 2 0") == 0) {
                    got_hello = 1;
                    break;
                }
            } else if (r < 0) {
                break;
            } else {
                Sleep(5);
            }
        }
        net_close(raw);
    }
    check(got_hello == 1, "valid RES_ACK <manifest> OK allows JOIN -> HELLO 2 0");

    ddz_server_stop(srv);
    ddz_server_free(srv);
}

/* ------------------------------------------- Scenario 5: REQUIRED corrupt fail */

static void test_scenario_5_required_corrupt_fail(void)
{
    char cache_dir[256];
    MockResServer* mock;
    DdzClient* cli;
    ResClientSpy spy;
    unsigned char* wav_data;
    int wav_len = 0;
    int get_cnt = 0;
    int saw_join = 0;

    printf("[resources 5] policy REQUIRED persistent corruption -> retry & refuse JOIN\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache5_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    wav_data = make_pcm16_wav_bytes(256, 5, &wav_len);
    mock = mock_server_new(TEST_RES_PORT_REQ_FAIL, DDZ_RES_POLICY_REQUIRED);
    check(mock != NULL && wav_data != NULL, "corrupt-fail mock server setup");
    if (!mock || !wav_data) {
        free(wav_data);
        mock_server_free(mock);
        return;
    }

    mock_server_add_item(mock, "audio.sfx.play", "wav", wav_data, wav_len, -1); /* always corrupt */
    check(mock_server_start(mock) == 0, "corrupt-fail mock server started");
    Sleep(20);

    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect_async(cli, "127.0.0.1", TEST_RES_PORT_REQ_FAIL, "StrictUser", 5000) == 0,
          "client starts connect to corrupt REQUIRED mock server");
    check(wait_connected_or_disc(cli, &spy, 6000) == 1,
          "client finishes retry loop within timeout");
    check(spy.disconnected == 1 && spy.connected == 0,
          "REQUIRED persistent corruption fails with DDZ_EV_DISCONNECTED (never connected)");
    check(spy.max_retry_seen >= 1,
          "progress reported retry_count > 0 during corruption retries");

    EnterCriticalSection(&mock->mu);
    get_cnt = mock->res_get_item_count[0];
    saw_join = mock->saw_join;
    LeaveCriticalSection(&mock->mu);

    check(get_cnt >= DDZ_RES_MAX_RETRIES && get_cnt <= DDZ_RES_MAX_RETRIES + 1,
          "client retried corrupted item from scratch up to DDZ_RES_MAX_RETRIES");
    check(saw_join == 0,
          "client refused to send JOIN after REQUIRED resource verification failed");

    ddz_client_free(cli);
    mock_server_free(mock);
    free(wav_data);
    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 6: REQUIRED transient retry */

static void test_scenario_6_required_transient_retry(void)
{
    char cache_dir[256];
    MockResServer* mock;
    DdzClient* cli;
    ResClientSpy spy;
    unsigned char* wav_data;
    int wav_len = 0;
    char cached_path[DDZ_RES_PATH_MAX];
    char h_cached[65];
    char h_orig[65];
    int get_cnt = 0;
    int saw_join = 0;

    printf("[resources 6] policy REQUIRED transient corruption -> 2nd attempt succeeds\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache6_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    wav_data = make_pcm16_wav_bytes(256, 9, &wav_len);
    mock = mock_server_new(TEST_RES_PORT_REQ_RETRY, DDZ_RES_POLICY_REQUIRED);
    check(mock != NULL && wav_data != NULL, "transient-retry mock server setup");
    if (!mock || !wav_data) {
        free(wav_data);
        mock_server_free(mock);
        return;
    }

    /* Corrupt 1st RES_GET, serve valid bytes on 2nd RES_GET */
    mock_server_add_item(mock, "audio.sfx.play", "wav", wav_data, wav_len, 1);
    check(mock_server_start(mock) == 0, "transient-retry mock server started");
    Sleep(20);

    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect_async(cli, "127.0.0.1", TEST_RES_PORT_REQ_RETRY, "RetryUser", 5000) == 0,
          "client connects to transient-corruption mock server");
    check(wait_connected_or_disc(cli, &spy, 6000) == 1 && spy.connected == 1,
          "client recovers on 2nd attempt and reaches DDZ_EV_CONNECTED");
    check(spy.res_ready == 1 && spy.res_ready_ack == DDZ_RES_ACK_OK,
          "DDZ_EV_RES_READY reports OK after transient retry success");
    check(spy.max_retry_seen >= 1,
          "progress tracked retry_count >= 1 on transient retry");

    EnterCriticalSection(&mock->mu);
    get_cnt = mock->res_get_item_count[0];
    saw_join = mock->saw_join;
    LeaveCriticalSection(&mock->mu);

    check(get_cnt == 2, "mock server received exactly 2 RES_GET attempts (1 bad + 1 good)");
    check(saw_join == 1, "client sent JOIN after 2nd attempt verified SHA-256");

    ddz_sha256_bytes_hex(wav_data, (size_t)wav_len, h_orig);
    cached_path[0] = '\0';
    check(ddz_client_res_path(cli, "audio.sfx.play", cached_path, (int)sizeof(cached_path)) > 0 &&
          ddz_sha256_file_hex(cached_path, h_cached, NULL) == 0 &&
          strcmp(h_cached, h_orig) == 0,
          "cached file after retry matches valid SHA-256");

    ddz_client_free(cli);
    mock_server_free(mock);
    free(wav_data);
    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 7: OPTIONAL partial warn */

static void test_scenario_7_optional_warning_fallback(void)
{
    char cache_dir[256];
    MockResServer* mock;
    DdzClient* cli;
    ResClientSpy spy;
    unsigned char* bmp_data;
    unsigned char* wav_data;
    int bmp_len = 0, wav_len = 0;
    char path_buf[DDZ_RES_PATH_MAX];
    char warn_buf[128];
    char ack_status[16];
    int get_bad = 0, saw_join = 0;

    printf("[resources 7] policy OPTIONAL partial corruption -> warning, RES_ACK PARTIAL, join OK\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache7_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    bmp_data = make_small_bmp_bytes(16, 16, 40, 150, 90, &bmp_len);
    wav_data = make_pcm16_wav_bytes(128, 11, &wav_len);
    mock = mock_server_new(TEST_RES_PORT_OPT_WARN, DDZ_RES_POLICY_OPTIONAL);
    check(mock != NULL && bmp_data != NULL && wav_data != NULL, "OPTIONAL mock server setup");
    if (!mock || !bmp_data || !wav_data) {
        free(bmp_data);
        free(wav_data);
        mock_server_free(mock);
        return;
    }

    mock_server_add_item(mock, "table.bg", "bmp", bmp_data, bmp_len, 0);          /* valid */
    mock_server_add_item(mock, "audio.sfx.play", "wav", wav_data, wav_len, -1);   /* always corrupt */
    check(mock_server_start(mock) == 0, "OPTIONAL mock server started");
    Sleep(20);

    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect_async(cli, "127.0.0.1", TEST_RES_PORT_OPT_WARN, "OptUser", 5000) == 0,
          "client connects to OPTIONAL partial-corrupt server");
    check(wait_connected_or_disc(cli, &spy, 6000) == 1 && spy.connected == 1,
          "OPTIONAL client STILL joins successfully despite 1 failed item");
    check(spy.warning_events >= 1 && ddz_client_res_warning_count(cli) >= 1,
          "OPTIONAL client emits DDZ_EV_RES_WARNING and records warning count");
    warn_buf[0] = '\0';
    check(ddz_client_res_warning_text(cli, 0, warn_buf, (int)sizeof(warn_buf)) > 0,
          "ddz_client_res_warning_text(0) returns non-empty warning");
    check(spy.res_ready == 1 &&
          spy.res_ready_policy == DDZ_RES_POLICY_OPTIONAL &&
          spy.res_ready_ack == DDZ_RES_ACK_PARTIAL,
          "DDZ_EV_RES_READY reports policy=OPTIONAL and ack=PARTIAL");

    EnterCriticalSection(&mock->mu);
    get_bad = mock->res_get_item_count[1];
    saw_join = mock->saw_join;
    snprintf(ack_status, sizeof(ack_status), "%s", mock->ack_status);
    LeaveCriticalSection(&mock->mu);

    check(get_bad >= DDZ_RES_MAX_RETRIES,
          "OPTIONAL client retried bad item before falling back");
    check(strcmp(ack_status, "PARTIAL") == 0,
          "OPTIONAL client sent RES_ACK <manifest> PARTIAL");
    check(saw_join == 1, "OPTIONAL client sent JOIN after PARTIAL ack");

    check(ddz_client_res_path(cli, "table.bg", path_buf, (int)sizeof(path_buf)) > 0,
          "valid item table.bg is available in client resource map");
    check(ddz_client_res_path(cli, "audio.sfx.play", path_buf, (int)sizeof(path_buf)) == 0,
          "failed item audio.sfx.play falls back to built-in (not in resource map)");

    ddz_client_free(cli);
    mock_server_free(mock);
    free(bmp_data);
    free(wav_data);
    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 8 & 9: Cache Hit/Recovery & Stats/Clear */

static void test_scenario_8_and_9_cache(void)
{
    char cache_dir[256];
    char def_dir[DDZ_RES_PATH_MAX];
    MockResServer* mock;
    DdzClient* cli;
    ResClientSpy spy;
    unsigned char* bmp_data;
    unsigned char* wav_data;
    int bmp_len = 0, wav_len = 0;
    char bg_cached_path[DDZ_RES_PATH_MAX];
    char h_orig[65], h_after[65];
    uint64_t stat_bytes = 0;
    int stat_files = 0;
    int get_total = 0, get_bg = 0, get_wav = 0;

    printf("[resources 8 & 9] cache zero-traffic hit, corrupt cache recovery, stats & clear\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache8_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    bmp_data = make_small_bmp_bytes(16, 16, 80, 40, 200, &bmp_len);
    wav_data = make_pcm16_wav_bytes(128, 13, &wav_len);
    mock = mock_server_new(TEST_RES_PORT_CACHE_HIT, DDZ_RES_POLICY_REQUIRED);
    check(mock != NULL && bmp_data != NULL && wav_data != NULL, "cache test mock server setup");
    if (!mock || !bmp_data || !wav_data) {
        free(bmp_data);
        free(wav_data);
        mock_server_free(mock);
        return;
    }

    mock_server_add_item(mock, "table.bg", "bmp", bmp_data, bmp_len, 0);
    mock_server_add_item(mock, "audio.sfx.play", "wav", wav_data, wav_len, 0);
    check(mock_server_start(mock) == 0, "cache test mock server started");
    Sleep(20);

    /* 8a. First client populates cache (2 RES_GETs) */
    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect(cli, "127.0.0.1", TEST_RES_PORT_CACHE_HIT, "CacheWarm") == 0,
          "client 1 connects to warm cache");
    check(wait_connected_or_disc(cli, &spy, 5000) == 1 && spy.connected == 1,
          "client 1 finishes initial download and joins");

    EnterCriticalSection(&mock->mu);
    get_total = mock->res_get_count;
    LeaveCriticalSection(&mock->mu);
    check(get_total == 2, "cold cache downloads both items (res_get_count == 2)");
    ddz_client_free(cli);
    Sleep(30);

    /* 8b. Second client using SAME cache_dir -> ZERO RES_GET traffic! */
    mock_server_reset_stats(mock);
    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect(cli, "127.0.0.1", TEST_RES_PORT_CACHE_HIT, "CacheHit") == 0,
          "client 2 connects with warm cache");
    check(wait_connected_or_disc(cli, &spy, 5000) == 1 && spy.connected == 1,
          "client 2 joins immediately from local cache");
    check(spy.res_ready == 1 && spy.res_ready_ack == DDZ_RES_ACK_OK,
          "client 2 emits instant DDZ_EV_RES_READY (OK)");

    EnterCriticalSection(&mock->mu);
    get_total = mock->res_get_count;
    LeaveCriticalSection(&mock->mu);
    check(get_total == 0, "warm cache skips ALL RES_GET calls (zero-traffic hit)");

    bg_cached_path[0] = '\0';
    check(ddz_client_res_path(cli, "table.bg", bg_cached_path, (int)sizeof(bg_cached_path)) > 0,
          "client 2 resolves cached table.bg path");
    ddz_client_free(cli);
    Sleep(30);

    /* 8c. Corrupt table.bg on disk -> Client 3 detects SHA-256 mismatch, deletes & re-downloads ONLY table.bg */
    {
        const unsigned char garbage[16] = "CORRUPT_CACHE!!";
        check(write_bytes_file(bg_cached_path, garbage, 15u) == 1,
              "corrupted cached table.bg on disk");
    }
    mock_server_reset_stats(mock);
    cli = ddz_client_new();
    spy_init(&spy);
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect(cli, "127.0.0.1", TEST_RES_PORT_CACHE_HIT, "CacheHeal") == 0,
          "client 3 connects with 1 corrupted cache file");
    check(wait_connected_or_disc(cli, &spy, 5000) == 1 && spy.connected == 1,
          "client 3 heals corrupted cache file and joins");

    EnterCriticalSection(&mock->mu);
    get_bg = mock->res_get_item_count[0];
    get_wav = mock->res_get_item_count[1];
    LeaveCriticalSection(&mock->mu);
    check(get_bg == 1 && get_wav == 0,
          "client 3 re-downloaded ONLY corrupted table.bg and kept healthy audio.sfx.play cached");

    ddz_sha256_bytes_hex(bmp_data, (size_t)bmp_len, h_orig);
    check(ddz_sha256_file_hex(bg_cached_path, h_after, NULL) == 0 &&
          strcmp(h_after, h_orig) == 0,
          "healed table.bg cache file matches original SHA-256 on disk");
    ddz_client_free(cli);

    /* Scenario 9: Cache stats & clear */
    check(ddz_res_default_cache_dir(def_dir, (int)sizeof(def_dir)) > 0 && def_dir[0] != '\0',
          "ddz_res_default_cache_dir resolves non-empty path");

    check(ddz_res_cache_stats(cache_dir, &stat_bytes, &stat_files) == 0,
          "ddz_res_cache_stats succeeds on populated temp cache dir");
    check(stat_files == 2 && stat_bytes == (uint64_t)(bmp_len + wav_len),
          "cache stats report exact file count (2) and exact byte size");

    check(ddz_res_cache_clear(cache_dir) == 0, "ddz_res_cache_clear succeeds");
    check(ddz_res_cache_stats(cache_dir, &stat_bytes, &stat_files) == 0 &&
          stat_files == 0 && stat_bytes == 0u,
          "cache stats report 0 files and 0 bytes after clear");

    mock_server_free(mock);
    free(bmp_data);
    free(wav_data);
    remove_dir_recursive(cache_dir);
}

/* ------------------------------------------- Scenario 10: Independent user_id */

static void test_scenario_10_independent_user_id(void)
{
    char cache_dir[256];
    DdzServerConfig cfg;
    DdzServer* srv;
    DdzClient* cliA;
    DdzClient* cliB;
    ResClientSpy spyA, spyB;
    char uid[DDZ_USER_ID_LEN];
    DWORD t0;

    printf("[resources 10] independent user_id sync (DDZ_EV_PROFILE / ddz_client_seat_user_id)\n");

    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache10_%lu",
             (unsigned long)GetCurrentProcessId());
    remove_dir_recursive(cache_dir);

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_RES_PORT_PROFILE;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 1010u;
    cfg.res_policy = DDZ_RES_POLICY_OPTIONAL;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "profile test server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "profile test server started");
    Sleep(30);

    cliA = ddz_client_new();
    cliB = ddz_client_new();
    spy_init(&spyA);
    spy_init(&spyB);
    ddz_client_set_cache_dir(cliA, cache_dir);
    ddz_client_set_cache_dir(cliB, cache_dir);

    /* Validate bad user_ids rejected locally */
    check(ddz_client_set_user_id(cliA, "bad space") == -1, "user_id with space rejected");
    check(ddz_client_set_user_id(cliA, "bad/slash") == -1, "user_id with slash rejected");
    check(ddz_client_set_user_id(cliA, "12345678901234567890123456789012") == -1,
          "32-char user_id (>= DDZ_USER_ID_LEN) rejected");

    /* Valid independent user_ids (no custom avatars set!) */
    check(ddz_client_set_user_id(cliA, "player_A.100") == 0, "cliA sets valid user_id");
    check(ddz_client_set_user_id(cliB, "player-B_200") == 0, "cliB sets valid user_id");

    check(ddz_client_connect(cliA, "127.0.0.1", TEST_RES_PORT_PROFILE, "NickA") == 0,
          "cliA connects");
    check(wait_connected_or_disc(cliA, &spyA, 3000) == 1 && spyA.connected == 1,
          "cliA joined");

    check(ddz_client_connect(cliB, "127.0.0.1", TEST_RES_PORT_PROFILE, "NickB") == 0,
          "cliB connects");
    check(wait_connected_or_disc(cliB, &spyB, 3000) == 1 && spyB.connected == 1,
          "cliB joined");

    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 3000) {
        char u0[DDZ_USER_ID_LEN];
        char u1[DDZ_USER_ID_LEN];
        spy_poll_once(cliA, &spyA);
        spy_poll_once(cliB, &spyB);
        u0[0] = '\0';
        u1[0] = '\0';
        ddz_client_seat_user_id(cliB, 0, u0, (int)sizeof(u0));
        ddz_client_seat_user_id(cliA, 1, u1, (int)sizeof(u1));
        if (strcmp(u0, "player_A.100") == 0 && strcmp(u1, "player-B_200") == 0) break;
        Sleep(5);
    }
    uid[0] = '\0';
    check(ddz_client_seat_user_id(cliB, 0, uid, (int)sizeof(uid)) == 12 &&
          strcmp(uid, "player_A.100") == 0,
          "cliB synced seat 0 independent user_id without avatar");
    check(spyB.profile_events[0] >= 1, "cliB received DDZ_EV_PROFILE for seat 0");

    uid[0] = '\0';
    check(ddz_client_seat_user_id(cliA, 1, uid, (int)sizeof(uid)) == 12 &&
          strcmp(uid, "player-B_200") == 0,
          "cliA synced seat 1 independent user_id without avatar");
    check(spyA.profile_events[1] >= 1, "cliA received DDZ_EV_PROFILE for seat 1");

    /* Live mid-session user_id update and clear */
    check(ddz_client_set_user_id(cliA, "player_A_v2") == 0, "cliA updates user_id live");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 2000) {
        spy_poll_once(cliB, &spyB);
        uid[0] = '\0';
        ddz_client_seat_user_id(cliB, 0, uid, (int)sizeof(uid));
        if (strcmp(uid, "player_A_v2") == 0) break;
        Sleep(5);
    }
    check(strcmp(uid, "player_A_v2") == 0, "cliB sees live user_id update to player_A_v2");

    check(ddz_client_set_user_id(cliA, "") == 0, "cliA clears user_id live");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 2000) {
        spy_poll_once(cliB, &spyB);
        if (ddz_client_seat_user_id(cliB, 0, uid, (int)sizeof(uid)) == 0) break;
        Sleep(5);
    }
    check(ddz_client_seat_user_id(cliB, 0, uid, (int)sizeof(uid)) == 0,
          "cliB sees cleared user_id");

    ddz_client_free(cliA);
    ddz_client_free(cliB);
    ddz_server_stop(srv);
    ddz_server_free(srv);
    remove_dir_recursive(cache_dir);
}

static void test_scenario_11_multipack_priority(void)
{
    char pack_high[256];
    char pack_low[256];
    char pack_missing[256];
    char cache_dir[256];
    char sub[512];
    char err[256];
    const char* dirs_hl[2];
    const char* dirs_lh[2];
    const char* dirs_with_missing[2];
    DdzResStore* store;
    DdzMessageCatalog cat;
    const DdzResEntry* e_bg;
    const DdzResEntry* e_c0;
    const DdzResEntry* e_c1;
    const DdzResEntry* e_sfx;
    char sha_hl[DDZ_RES_SHA256_HEX_LEN + 1];
    char sha_lh[DDZ_RES_SHA256_HEX_LEN + 1];
    int probe_items = 0;
    uint64_t probe_bytes = 0u;
    DdzResLocalItem* local_items;
    int local_cnt = 0;
    int i;
    int saw_bg_from_high = 0;
    int saw_c1_from_low = 0;
    DdzServerConfig cfg;
    DdzServer* srv;
    DdzClient* cli;
    DWORD t0;
    char msg_buf[128];

    printf("[resources 11] multi-pack priority stacking, probe, resolve & server sync\n");

    snprintf(pack_high, sizeof(pack_high), "build\\test_res_pack_high_%lu",
             (unsigned long)GetCurrentProcessId());
    snprintf(pack_low, sizeof(pack_low), "build\\test_res_pack_low_%lu",
             (unsigned long)GetCurrentProcessId());
    snprintf(pack_missing, sizeof(pack_missing), "build\\test_res_pack_missing_%lu",
             (unsigned long)GetCurrentProcessId());
    snprintf(cache_dir, sizeof(cache_dir), "build\\test_res_cache_mp_%lu",
             (unsigned long)GetCurrentProcessId());

    remove_dir_recursive(pack_high);
    remove_dir_recursive(pack_low);
    remove_dir_recursive(pack_missing);
    remove_dir_recursive(cache_dir);

    CreateDirectoryA(pack_high, NULL);
    snprintf(sub, sizeof(sub), "%s\\table", pack_high); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\cards", pack_high); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\table\\bg.bmp", pack_high);
    check(write_small_bmp_file(sub, 16, 16, 200, 10, 10) == 1, "high pack table/bg.bmp");
    snprintf(sub, sizeof(sub), "%s\\cards\\0.bmp", pack_high);
    check(write_small_bmp_file(sub, 12, 16, 220, 40, 40) == 1, "high pack cards/0.bmp");
    snprintf(sub, sizeof(sub), "%s\\messages.txt", pack_high);
    check(write_bytes_file(sub, (const unsigned char*)"1\tHighMsg\n", 10u) == 1,
          "high pack messages.txt");

    CreateDirectoryA(pack_low, NULL);
    snprintf(sub, sizeof(sub), "%s\\table", pack_low); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\cards", pack_low); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\audio", pack_low); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\audio\\sfx", pack_low); CreateDirectoryA(sub, NULL);
    snprintf(sub, sizeof(sub), "%s\\table\\bg.bmp", pack_low);
    check(write_small_bmp_file(sub, 20, 20, 10, 200, 10) == 1, "low pack table/bg.bmp");
    snprintf(sub, sizeof(sub), "%s\\cards\\1.bmp", pack_low);
    check(write_small_bmp_file(sub, 12, 16, 20, 220, 40) == 1, "low pack cards/1.bmp");
    snprintf(sub, sizeof(sub), "%s\\audio\\sfx\\play.wav", pack_low);
    check(write_pcm16_wav_file(sub, 256, 3) == 1, "low pack audio/sfx/play.wav");
    snprintf(sub, sizeof(sub), "%s\\messages.txt", pack_low);
    check(write_bytes_file(sub, (const unsigned char*)"1\tLowMsg\n", 9u) == 1,
          "low pack messages.txt");

    /* 1. Probe valid & missing dirs */
    check(ddz_res_store_probe_dir(pack_high, &probe_items, &probe_bytes, err, (int)sizeof(err)) == 0,
          "probe valid pack_high succeeds");
    check(probe_items == 3 && probe_bytes > 0u, "probe pack_high reports 3 items and >0 bytes");
    check(ddz_res_store_probe_dir(pack_missing, &probe_items, &probe_bytes, err, (int)sizeof(err)) != 0,
          "probe missing pack fails");

    /* 2. High -> Low merge */
    store = ddz_res_store_new();
    check(store != NULL, "res_store_new for multipack");
    dirs_hl[0] = pack_high;
    dirs_hl[1] = pack_low;
    check(ddz_res_store_load_dirs(store, dirs_hl, 2, 1, &cat, err, (int)sizeof(err)) == 0,
          "load_dirs [high, low] succeeds");

    e_bg = ddz_res_store_find(store, "table.bg");
    e_c0 = ddz_res_store_find(store, "cards.0");
    e_c1 = ddz_res_store_find(store, "cards.1");
    e_sfx = ddz_res_store_find(store, "audio.sfx.play");
    check(e_bg != NULL && e_bg->size == (uint64_t)(54 + 16 * 16 * 3),
          "high pack table.bg overrides low pack table.bg");
    check(e_c0 != NULL && e_c1 != NULL && e_sfx != NULL,
          "merged store retains unique keys from both packs");
    check(strcmp(ddz_msg_catalog_text(&cat, 1), "HighMsg") == 0,
          "high pack messages.txt wins");
    snprintf(sha_hl, sizeof(sha_hl), "%s", ddz_res_store_manifest_sha256(store));

    /* 3. Reversed priority Low -> High flips winners and manifest SHA */
    dirs_lh[0] = pack_low;
    dirs_lh[1] = pack_high;
    check(ddz_res_store_load_dirs(store, dirs_lh, 2, 1, &cat, err, (int)sizeof(err)) == 0,
          "load_dirs [low, high] succeeds");
    e_bg = ddz_res_store_find(store, "table.bg");
    check(e_bg != NULL && e_bg->size == (uint64_t)(54 + 20 * 20 * 3),
          "swapped priority lets low pack table.bg win");
    check(strcmp(ddz_msg_catalog_text(&cat, 1), "LowMsg") == 0,
          "swapped priority lets low pack messages.txt win");
    snprintf(sha_lh, sizeof(sha_lh), "%s", ddz_res_store_manifest_sha256(store));
    check(strcmp(sha_hl, sha_lh) != 0, "swapping pack priority changes manifest_sha256");

    /* 4. strict_all=1 fails on missing pack without mutating store; strict_all=0 skips missing pack */
    dirs_with_missing[0] = pack_missing;
    dirs_with_missing[1] = pack_high;
    check(ddz_res_store_load_dirs(store, dirs_with_missing, 2, 1, &cat, err, (int)sizeof(err)) != 0,
          "strict_all=1 fails when a pack is missing");
    check(strcmp(ddz_res_store_manifest_sha256(store), sha_lh) == 0,
          "failed strict load_dirs leaves store untouched");
    check(ddz_res_store_load_dirs(store, dirs_with_missing, 2, 0, &cat, err, (int)sizeof(err)) == 0,
          "strict_all=0 skips missing pack and loads valid pack");
    check(ddz_res_store_find(store, "cards.0") != NULL &&
          ddz_res_store_find(store, "cards.1") == NULL,
          "strict_all=0 merged only surviving valid pack");

    /* 5. ddz_res_resolve_local_dirs */
    local_items = (DdzResLocalItem*)calloc(DDZ_RES_MAX_ITEMS, sizeof(DdzResLocalItem));
    check(local_items != NULL, "alloc local_items");
    check(ddz_res_resolve_local_dirs(dirs_hl, 2, local_items, DDZ_RES_MAX_ITEMS, &local_cnt) == 0,
          "resolve_local_dirs succeeds");
    check(local_cnt == 5, "resolve_local_dirs yields 5 unique merged keys");
    for (i = 0; i < local_cnt; ++i) {
        if (strcmp(local_items[i].key, "table.bg") == 0 &&
            strstr(local_items[i].path, "pack_high") != NULL) {
            saw_bg_from_high = 1;
        }
        if (strcmp(local_items[i].key, "cards.1") == 0 &&
            strstr(local_items[i].path, "pack_low") != NULL) {
            saw_c1_from_low = 1;
        }
    }
    check(saw_bg_from_high && saw_c1_from_low,
          "resolve_local_dirs attributes winning paths to right packs");
    free(local_items);
    ddz_res_store_free(store);

    /* 6. End-to-end server + client sync with multi-pack DdzServerConfig */
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_RES_PORT_MULTIPACK;
    cfg.bot_seats = 6;
    cfg.res_policy = DDZ_RES_POLICY_REQUIRED;
    cfg.res_dir_count = 2;
    snprintf(cfg.res_dirs[0], sizeof(cfg.res_dirs[0]), "%s", pack_high);
    snprintf(cfg.res_dirs[1], sizeof(cfg.res_dirs[1]), "%s", pack_low);

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "server starts with multi-pack DdzServerConfig");
    check(ddz_server_start_async(srv) == 0, "multi-pack server start_async");
    Sleep(40);

    cli = ddz_client_new();
    check(cli != NULL, "client_new for multipack");
    ddz_client_set_cache_dir(cli, cache_dir);
    check(ddz_client_connect_async(cli, "127.0.0.1", TEST_RES_PORT_MULTIPACK, "mpUser", 4000) == 0,
          "client connect_async to multipack server");

    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 5000) {
        DdzEvent ev[8];
        int n = ddz_client_poll(cli, ev, 8);
        if (n < 0) break;
        if (ddz_client_my_seat(cli) >= 0) break;
        Sleep(10);
    }
    check(ddz_client_my_seat(cli) >= 0, "client joined multipack REQUIRED server");
    check(ddz_client_res_path(cli, "table.bg", msg_buf, (int)sizeof(msg_buf)) > 0 &&
          ddz_client_res_path(cli, "cards.0", msg_buf, (int)sizeof(msg_buf)) > 0 &&
          ddz_client_res_path(cli, "cards.1", msg_buf, (int)sizeof(msg_buf)) > 0 &&
          ddz_client_res_path(cli, "audio.sfx.play", msg_buf, (int)sizeof(msg_buf)) > 0,
          "client received merged resources from both packs");
    msg_buf[0] = '\0';
    check(ddz_client_msg_text(cli, 1, msg_buf, (int)sizeof(msg_buf)) > 0 &&
          strcmp(msg_buf, "HighMsg") == 0,
          "client adopted HighMsg from higher-priority pack");

    ddz_client_free(cli);
    ddz_server_stop(srv);
    ddz_server_free(srv);
    remove_dir_recursive(pack_high);
    remove_dir_recursive(pack_low);
    remove_dir_recursive(pack_missing);
    remove_dir_recursive(cache_dir);
}

int main(void)
{
    char theme_dir[256];

    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    CreateDirectoryA("build", NULL);
    snprintf(theme_dir, sizeof(theme_dir), "build\\test_res_theme_%lu",
             (unsigned long)GetCurrentProcessId());
    check(build_temp_theme_dir(theme_dir) == 1, "generate temporary test resource directory");

    test_scenario_1_sha256_and_store(theme_dir);
    test_scenario_2_policy_none(theme_dir);
    test_scenario_3_required_happy(theme_dir);
    test_scenario_4_required_gate(theme_dir);
    test_scenario_5_required_corrupt_fail();
    test_scenario_6_required_transient_retry();
    test_scenario_7_optional_warning_fallback();
    test_scenario_8_and_9_cache();
    test_scenario_10_independent_user_id();
    test_scenario_11_multipack_priority();

    remove_dir_recursive(theme_dir);
    net_shutdown();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
