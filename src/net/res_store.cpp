/* ============================================================================
 *  res_store.cpp -- Server resource store, profile/policy helpers, and
 *                   client content-addressed cache utilities (protocol v2)
 * ========================================================================== */
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#endif

#include "res_store.h"
#include "sha256.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DDZ_RES_STORE_CAP (DDZ_RES_MAX_ITEMS + 32)

struct DdzResStore {
    DdzResEntry entries[DDZ_RES_STORE_CAP];
    int         count;
    char        manifest_sha256[DDZ_RES_SHA256_HEX_LEN + 1];
    int         theme_count;
    uint64_t    theme_bytes;
};

static volatile LONG g_tmp_seq = 0;

/* ----------------------------------------------------------- Error helper */

static void set_err_fmt(char* err, int err_cap, const char* fmt, ...)
{
    va_list ap;
    if (!err || err_cap <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)err_cap, fmt, ap);
    va_end(ap);
    err[err_cap - 1] = '\0';
}

/* ------------------------------------------------------ ASCII string utils */

static char ascii_tolower(char c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int ascii_strcasecmp(const char* a, const char* b)
{
    if (!a || !b) return (a == b) ? 0 : (a ? 1 : -1);
    while (*a && *b) {
        char ca = ascii_tolower(*a);
        char cb = ascii_tolower(*b);
        if (ca != cb) return (int)(unsigned char)ca - (int)(unsigned char)cb;
        ++a;
        ++b;
    }
    return (int)(unsigned char)ascii_tolower(*a) - (int)(unsigned char)ascii_tolower(*b);
}

/* --------------------------------------------------------- Win32 UTF-8 IO */

#ifdef _WIN32
static int utf8_to_wide(const char* s, wchar_t* out, int cap)
{
    int n;
    if (!s || !out || cap <= 0) return 0;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap);
    if (n <= 0 || n > cap) {
        out[0] = L'\0';
        return 0;
    }
    return n - 1;
}

static int wide_to_utf8(const wchar_t* ws, char* out, int cap)
{
    int n;
    if (!ws || !out || cap <= 0) return 0;
    n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, out, cap, NULL, NULL);
    if (n <= 0 || n > cap) {
        out[0] = '\0';
        return 0;
    }
    return n - 1;
}

static int is_dir_utf8(const char* path)
{
    wchar_t wpath[1024];
    DWORD attr;
    if (!utf8_to_wide(path, wpath, 1024)) return 0;
    attr = GetFileAttributesW(wpath);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static int is_regular_file_utf8(const char* path, uint64_t* out_size)
{
    wchar_t wpath[1024];
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!utf8_to_wide(path, wpath, 1024)) return 0;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &fad)) return 0;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    if (out_size) {
        *out_size = (((uint64_t)fad.nFileSizeHigh) << 32) | (uint64_t)fad.nFileSizeLow;
    }
    return 1;
}

static FILE* fopen_utf8(const char* path, const wchar_t* wmode)
{
    wchar_t wpath[1024];
    if (!utf8_to_wide(path, wpath, 1024)) return NULL;
    return _wfopen(wpath, wmode);
}

static int ensure_dir_recursive_w(const wchar_t* dir)
{
    wchar_t buf[1024];
    size_t len;
    size_t i;
    DWORD attr;

    if (!dir || !dir[0]) return -1;
    len = wcslen(dir);
    if (len >= 1023u) return -1;
    memcpy(buf, dir, (len + 1u) * sizeof(wchar_t));

    /* Strip trailing separators (except root like C:\). */
    while (len > 1u && (buf[len - 1u] == L'\\' || buf[len - 1u] == L'/')) {
        if (len == 3u && buf[1] == L':') break;
        buf[--len] = L'\0';
    }

    attr = GetFileAttributesW(buf);
    if (attr != INVALID_FILE_ATTRIBUTES) {
        return (attr & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1;
    }

    for (i = 0; i < len; ++i) {
        if (buf[i] == L'\\' || buf[i] == L'/') {
            wchar_t saved;
            if (i == 0u) continue;
            if (i == 2u && buf[1] == L':') continue;
            saved = buf[i];
            buf[i] = L'\0';
            attr = GetFileAttributesW(buf);
            if (attr == INVALID_FILE_ATTRIBUTES) {
                if (!CreateDirectoryW(buf, NULL)) {
                    DWORD e = GetLastError();
                    if (e != ERROR_ALREADY_EXISTS) return -1;
                }
            } else if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                return -1;
            }
            buf[i] = saved;
        }
    }

    if (!CreateDirectoryW(buf, NULL)) {
        DWORD e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS) return -1;
        attr = GetFileAttributesW(buf);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return -1;
        }
    }
    return 0;
}
#endif

static int join_path_utf8(char* out, int cap, const char* base, const char* rel)
{
    size_t blen;
    size_t rlen;
    int need_sep;
    int total;

    if (!out || cap <= 0 || !base || !base[0] || !rel || !rel[0]) return -1;
    blen = strlen(base);
    rlen = strlen(rel);
    need_sep = (base[blen - 1u] != '\\' && base[blen - 1u] != '/') ? 1 : 0;
    total = (int)blen + need_sep + (int)rlen;
    if (total >= cap) return -1;

    memcpy(out, base, blen);
    if (need_sep) out[blen++] = '\\';
    memcpy(out + blen, rel, rlen + 1u);

    /* Normalize forward slashes to backslashes on Windows. */
    {
        int i;
        for (i = 0; out[i] != '\0'; ++i) {
            if (out[i] == '/') out[i] = '\\';
        }
    }
    return 0;
}

static int read_entire_file_bounded(const char* path,
                                    uint64_t max_bytes,
                                    unsigned char** out_data,
                                    uint64_t* out_size,
                                    char* err, int err_cap)
{
    uint64_t fsize = 0;
    FILE* fp;
    unsigned char* buf;
    size_t nread;

    if (!path || !out_data || !out_size) return -1;
    *out_data = NULL;
    *out_size = 0;

    if (!is_regular_file_utf8(path, &fsize)) {
        set_err_fmt(err, err_cap, "resource file not found: %s", path);
        return -1;
    }
    if (fsize == 0u) {
        set_err_fmt(err, err_cap, "resource file is empty: %s", path);
        return -1;
    }
    if (fsize > max_bytes) {
        set_err_fmt(err, err_cap, "resource file exceeds max size (%llu > %llu): %s",
                    (unsigned long long)fsize, (unsigned long long)max_bytes, path);
        return -1;
    }

    fp = fopen_utf8(path, L"rb");
    if (!fp) {
        set_err_fmt(err, err_cap, "failed to open resource file: %s", path);
        return -1;
    }

    buf = (unsigned char*)malloc((size_t)fsize);
    if (!buf) {
        fclose(fp);
        set_err_fmt(err, err_cap, "out of memory reading: %s", path);
        return -1;
    }

    nread = fread(buf, 1u, (size_t)fsize, fp);
    fclose(fp);
    if (nread != (size_t)fsize) {
        free(buf);
        set_err_fmt(err, err_cap, "short read on resource file: %s", path);
        return -1;
    }

    *out_data = buf;
    *out_size = fsize;
    return 0;
}

/* ------------------------------------------- Validation & Policy & Profile */

int ddz_user_id_is_valid(const char* uid)
{
    size_t i;
    size_t len;
    if (!uid) return 0;
    len = strlen(uid);
    if (len == 0u || len >= (size_t)DDZ_USER_ID_LEN) return 0;
    for (i = 0; i < len; ++i) {
        char c = uid[i];
        int ok = (c >= 'A' && c <= 'Z') ||
                 (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') ||
                 c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

int ddz_res_key_is_valid(const char* key)
{
    size_t i;
    size_t len;
    if (!key) return 0;
    len = strlen(key);
    if (len == 0u || len >= (size_t)DDZ_RES_KEY_LEN) return 0;
    if (!((key[0] >= 'A' && key[0] <= 'Z') ||
          (key[0] >= 'a' && key[0] <= 'z') ||
          (key[0] >= '0' && key[0] <= '9'))) {
        return 0;
    }
    if (key[len - 1u] == '.') return 0;
    for (i = 0; i < len; ++i) {
        char c = key[i];
        int ok = (c >= 'A' && c <= 'Z') ||
                 (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') ||
                 c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
        if (c == '.' && i + 1u < len && key[i + 1u] == '.') return 0;
    }
    return 1;
}

int ddz_res_type_is_valid(const char* type)
{
    size_t i;
    size_t len;
    if (!type) return 0;
    len = strlen(type);
    if (len == 0u || len >= (size_t)DDZ_RES_TYPE_LEN) return 0;
    for (i = 0; i < len; ++i) {
        char c = type[i];
        int ok = (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') ||
                 c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

static uint16_t read_le16(const unsigned char* p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const unsigned char* p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int ddz_res_validate_wav_pcm16(const unsigned char* data, size_t len)
{
    size_t off;
    int have_fmt = 0;
    int have_data = 0;

    if (!data || len < 44u) return 0;
    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        return 0;
    }

    off = 12u;
    while (off + 8u <= len) {
        const unsigned char* cid = data + off;
        uint32_t csz = read_le32(data + off + 4u);
        off += 8u;
        if ((uint64_t)csz > (uint64_t)(len - off)) return 0;

        if (memcmp(cid, "fmt ", 4) == 0) {
            uint16_t fmt_tag;
            uint16_t channels;
            uint32_t sample_rate;
            uint16_t bits_per_sample;
            if (csz < 16u) return 0;
            fmt_tag = read_le16(data + off);
            channels = read_le16(data + off + 2u);
            sample_rate = read_le32(data + off + 4u);
            bits_per_sample = read_le16(data + off + 14u);
            if (fmt_tag != 1u) return 0;           /* WAVE_FORMAT_PCM */
            if (channels < 1u || channels > 2u) return 0;
            if (sample_rate < 4000u || sample_rate > 192000u) return 0;
            if (bits_per_sample != 16u) return 0;
            have_fmt = 1;
        } else if (memcmp(cid, "data", 4) == 0) {
            if (csz < 2u || (csz & 1u) != 0u) return 0;
            have_data = 1;
        }

        off += (size_t)csz;
        if ((csz & 1u) != 0u && off < len) ++off;
    }

    return (have_fmt && have_data) ? 1 : 0;
}

static int nick_is_valid_for_profile(const char* nick, size_t len)
{
    size_t i;
    if (len >= (size_t)DDZ_NICK_LEN) return 0;
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)nick[i];
        if (c <= 0x20u || c == 0x7Fu) return 0;
    }
    return 1;
}

int ddz_profile_format(const char* user_id, const char* nick,
                       char* out, int out_cap)
{
    const char* u = user_id ? user_id : "";
    const char* n = nick ? nick : "";
    int written;

    if (!out || out_cap <= 0) return -1;
    if (u[0] != '\0' && !ddz_user_id_is_valid(u)) return -1;
    if (n[0] != '\0' && !nick_is_valid_for_profile(n, strlen(n))) return -1;

    written = snprintf(out, (size_t)out_cap, "user_id=%s\nnick=%s\n", u, n);
    if (written <= 0 || written >= out_cap) {
        out[0] = '\0';
        return -1;
    }
    return written;
}

int ddz_profile_parse(const char* data, int len,
                      char* user_id_out, int uid_cap,
                      char* nick_out, int nick_cap)
{
    char uid_tmp[DDZ_USER_ID_LEN];
    char nick_tmp[DDZ_NICK_LEN];
    int saw_uid = 0;
    int saw_nick = 0;
    int pos = 0;

    if (user_id_out && uid_cap > 0) user_id_out[0] = '\0';
    if (nick_out && nick_cap > 0) nick_out[0] = '\0';
    if (!data || len <= 0) return -1;
    if (memchr(data, '\0', (size_t)len) != NULL) return -1;

    uid_tmp[0] = '\0';
    nick_tmp[0] = '\0';

    while (pos < len) {
        int line_start = pos;
        int line_end;
        int eq_pos = -1;
        int i;

        while (pos < len && data[pos] != '\n') ++pos;
        line_end = pos;
        if (pos < len && data[pos] == '\n') ++pos;
        if (line_end > line_start && data[line_end - 1] == '\r') --line_end;
        if (line_end == line_start) continue;

        for (i = line_start; i < line_end; ++i) {
            if (data[i] == '=') {
                eq_pos = i;
                break;
            }
        }
        if (eq_pos <= line_start) return -1;

        {
            int klen = eq_pos - line_start;
            int vlen = line_end - (eq_pos + 1);
            const char* k = data + line_start;
            const char* v = data + eq_pos + 1;

            if (klen == 7 && memcmp(k, "user_id", 7) == 0) {
                if (vlen >= DDZ_USER_ID_LEN) return -1;
                if (vlen > 0) memcpy(uid_tmp, v, (size_t)vlen);
                uid_tmp[vlen] = '\0';
                if (vlen > 0 && !ddz_user_id_is_valid(uid_tmp)) return -1;
                saw_uid = 1;
            } else if (klen == 4 && memcmp(k, "nick", 4) == 0) {
                if (vlen >= DDZ_NICK_LEN) return -1;
                if (vlen > 0) {
                    if (!nick_is_valid_for_profile(v, (size_t)vlen)) return -1;
                    memcpy(nick_tmp, v, (size_t)vlen);
                }
                nick_tmp[vlen] = '\0';
                saw_nick = 1;
            } else {
                return -1;
            }
        }
    }

    if (!saw_uid && !saw_nick) return -1;

    if (user_id_out && uid_cap > 0) {
        if ((int)strlen(uid_tmp) >= uid_cap) return -1;
        snprintf(user_id_out, (size_t)uid_cap, "%s", uid_tmp);
    }
    if (nick_out && nick_cap > 0) {
        if ((int)strlen(nick_tmp) >= nick_cap) return -1;
        snprintf(nick_out, (size_t)nick_cap, "%s", nick_tmp);
    }
    return 0;
}

const char* ddz_res_policy_to_str(int policy)
{
    switch (policy) {
    case DDZ_RES_POLICY_OPTIONAL: return "OPTIONAL";
    case DDZ_RES_POLICY_REQUIRED: return "REQUIRED";
    case DDZ_RES_POLICY_NONE:
    default:                      return "NONE";
    }
}

int ddz_res_policy_from_str(const char* s, int* out_policy)
{
    int p;
    if (!s || !*s) return -1;
    if (ascii_strcasecmp(s, "NONE") == 0) {
        p = DDZ_RES_POLICY_NONE;
    } else if (ascii_strcasecmp(s, "OPTIONAL") == 0) {
        p = DDZ_RES_POLICY_OPTIONAL;
    } else if (ascii_strcasecmp(s, "REQUIRED") == 0) {
        p = DDZ_RES_POLICY_REQUIRED;
    } else {
        return -1;
    }
    if (out_policy) *out_policy = p;
    return 0;
}

const char* ddz_res_scope_to_str(int scope)
{
    return (scope == DDZ_RES_SCOPE_DYNAMIC) ? "DYNAMIC" : "THEME";
}

int ddz_res_scope_from_str(const char* s, int* out_scope)
{
    int sc;
    if (!s || !*s) return -1;
    if (ascii_strcasecmp(s, "THEME") == 0) {
        sc = DDZ_RES_SCOPE_THEME;
    } else if (ascii_strcasecmp(s, "DYNAMIC") == 0) {
        sc = DDZ_RES_SCOPE_DYNAMIC;
    } else {
        return -1;
    }
    if (out_scope) *out_scope = sc;
    return 0;
}

const char* ddz_res_ack_to_str(int status)
{
    switch (status) {
    case DDZ_RES_ACK_OK:      return "OK";
    case DDZ_RES_ACK_PARTIAL: return "PARTIAL";
    case DDZ_RES_ACK_SKIP:
    default:                  return "SKIP";
    }
}

int ddz_res_ack_from_str(const char* s, int* out_status)
{
    int st;
    if (!s || !*s) return -1;
    if (ascii_strcasecmp(s, "OK") == 0) {
        st = DDZ_RES_ACK_OK;
    } else if (ascii_strcasecmp(s, "PARTIAL") == 0) {
        st = DDZ_RES_ACK_PARTIAL;
    } else if (ascii_strcasecmp(s, "SKIP") == 0) {
        st = DDZ_RES_ACK_SKIP;
    } else {
        return -1;
    }
    if (out_status) *out_status = st;
    return 0;
}

/* ----------------------------------------------------- Server resource store */

static int rel_path_is_safe(const char* rel)
{
    const char* p;
    if (!rel || !rel[0]) return 0;
    if (rel[0] == '/' || rel[0] == '\\') return 0;
    if (strchr(rel, ':') != NULL) return 0;

    p = rel;
    while (*p) {
        const char* seg_start = p;
        size_t seg_len;
        while (*p && *p != '/' && *p != '\\') {
            unsigned char c = (unsigned char)*p;
            if (c < 0x20u || c == 0x7Fu) return 0;
            ++p;
        }
        seg_len = (size_t)(p - seg_start);
        if (seg_len == 0u) return 0;
        if (seg_len == 2u && seg_start[0] == '.' && seg_start[1] == '.') return 0;
        if (*p == '/' || *p == '\\') {
            ++p;
            if (!*p) return 0; /* trailing slash = directory, not file */
        }
    }
    return 1;
}

static void free_entry_array(DdzResEntry* arr, int count)
{
    int i;
    for (i = 0; i < count; ++i) {
        free(arr[i].data);
        arr[i].data = NULL;
    }
}

static int compare_res_entry_key(const void* a, const void* b)
{
    const DdzResEntry* ea = (const DdzResEntry*)a;
    const DdzResEntry* eb = (const DdzResEntry*)b;
    return strcmp(ea->key, eb->key);
}

static void recompute_manifest(DdzResStore* store)
{
    DdzSha256Ctx ctx;
    unsigned char digest[32];
    int i;
    int tcount = 0;
    uint64_t tbytes = 0;

    if (!store) return;

    /* Keep THEME entries sorted by key at the front for deterministic order. */
    if (store->count > 1) {
        /* Partition THEME before DYNAMIC while preserving relative order, then sort THEME. */
        int theme_n = 0;
        for (i = 0; i < store->count; ++i) {
            if (store->entries[i].scope == DDZ_RES_SCOPE_THEME) {
                if (i != theme_n) {
                    DdzResEntry tmp = store->entries[theme_n];
                    store->entries[theme_n] = store->entries[i];
                    store->entries[i] = tmp;
                }
                ++theme_n;
            }
        }
        if (theme_n > 1) {
            qsort(store->entries, (size_t)theme_n, sizeof(DdzResEntry), compare_res_entry_key);
        }
    }

    ddz_sha256_init(&ctx);
    for (i = 0; i < store->count; ++i) {
        const DdzResEntry* e = &store->entries[i];
        char line[DDZ_RES_KEY_LEN + DDZ_RES_SHA256_HEX_LEN + 48];
        int n;
        if (e->scope != DDZ_RES_SCOPE_THEME) continue;
        n = snprintf(line, sizeof(line), "%s %llu %s\n",
                     e->key, (unsigned long long)e->size, e->sha256);
        if (n > 0) {
            ddz_sha256_update(&ctx, (const unsigned char*)line, (size_t)n);
        }
        ++tcount;
        tbytes += e->size;
    }

    store->theme_count = tcount;
    store->theme_bytes = tbytes;
    if (tcount == 0) {
        snprintf(store->manifest_sha256, sizeof(store->manifest_sha256), "-");
    } else {
        ddz_sha256_final(&ctx, digest);
        ddz_sha256_to_hex(digest, store->manifest_sha256);
    }
}

typedef struct {
    DdzResEntry items[DDZ_RES_MAX_ITEMS];
    char        paths[DDZ_RES_MAX_ITEMS][DDZ_RES_PATH_MAX];
    int         count;
    uint64_t    total_bytes;
} ThemeLoadBag;

static int theme_bag_find(const ThemeLoadBag* bag, const char* key)
{
    int i;
    for (i = 0; i < bag->count; ++i) {
        if (strcmp(bag->items[i].key, key) == 0) return i;
    }
    return -1;
}

static int theme_bag_add_file(ThemeLoadBag* bag,
                              const char* key,
                              const char* type,
                              const char* full_path,
                              int allow_replace,
                              DdzMessageCatalog* msg_cat,
                              int* saw_messages,
                              char* err, int err_cap)
{
    unsigned char* data = NULL;
    uint64_t fsize = 0;
    int existing_idx;
    uint64_t projected_bytes;
    DdzResEntry entry;

    if (!ddz_res_key_is_valid(key)) {
        set_err_fmt(err, err_cap, "invalid resource key: %s", key ? key : "(null)");
        return -1;
    }
    if (!ddz_res_type_is_valid(type)) {
        set_err_fmt(err, err_cap, "invalid resource type for %s: %s", key, type ? type : "(null)");
        return -1;
    }

    existing_idx = theme_bag_find(bag, key);
    if (existing_idx >= 0 && !allow_replace) {
        set_err_fmt(err, err_cap, "duplicate resource key: %s", key);
        return -1;
    }
    if (existing_idx < 0 && bag->count >= DDZ_RES_MAX_ITEMS) {
        set_err_fmt(err, err_cap, "too many resource items (max %d)", DDZ_RES_MAX_ITEMS);
        return -1;
    }

    if (read_entire_file_bounded(full_path, (uint64_t)DDZ_RES_MAX_FILE_BYTES,
                                 &data, &fsize, err, err_cap) != 0) {
        return -1;
    }

    projected_bytes = bag->total_bytes + fsize;
    if (existing_idx >= 0) projected_bytes -= bag->items[existing_idx].size;
    if (projected_bytes > (uint64_t)DDZ_RES_MAX_TOTAL_BYTES) {
        free(data);
        set_err_fmt(err, err_cap, "total resource size exceeds %d bytes", DDZ_RES_MAX_TOTAL_BYTES);
        return -1;
    }

    /* Audio validation: require valid 16-bit PCM WAV for audio.* or wav type. */
    if (strncmp(key, "audio.", 6) == 0 || strcmp(type, "wav") == 0) {
        if (!ddz_res_validate_wav_pcm16(data, (size_t)fsize)) {
            free(data);
            set_err_fmt(err, err_cap, "invalid PCM16 WAV file for %s: %s", key, full_path);
            return -1;
        }
    }

    /* messages.txt validation */
    if (strcmp(key, "messages") == 0) {
        DdzMessageCatalog parsed;
        if (ddz_msg_catalog_load_text(&parsed, (const char*)data, (int)fsize) != 0) {
            free(data);
            set_err_fmt(err, err_cap, "invalid messages.txt format: %s", full_path);
            return -1;
        }
        if (msg_cat) *msg_cat = parsed;
        if (saw_messages) *saw_messages = 1;
    }

    memset(&entry, 0, sizeof(entry));
    snprintf(entry.key, sizeof(entry.key), "%s", key);
    snprintf(entry.type, sizeof(entry.type), "%s", type);
    entry.scope = DDZ_RES_SCOPE_THEME;
    entry.size = fsize;
    ddz_sha256_bytes_hex(data, (size_t)fsize, entry.sha256);
    entry.data = data;

    if (existing_idx >= 0) {
        bag->total_bytes -= bag->items[existing_idx].size;
        free(bag->items[existing_idx].data);
        bag->items[existing_idx] = entry;
        snprintf(bag->paths[existing_idx], DDZ_RES_PATH_MAX, "%s", full_path);
    } else {
        snprintf(bag->paths[bag->count], DDZ_RES_PATH_MAX, "%s", full_path);
        bag->items[bag->count++] = entry;
    }
    bag->total_bytes += fsize;
    return 0;
}

static int probe_image_variants(ThemeLoadBag* bag,
                                const char* dir,
                                const char* rel_stem,
                                const char* key,
                                DdzMessageCatalog* msg_cat,
                                int* saw_messages,
                                char* err, int err_cap)
{
    static const char* const k_exts[3] = { "png", "jpg", "bmp" };
    int i;
    for (i = 0; i < 3; ++i) {
        char rel[256];
        char full[1024];
        snprintf(rel, sizeof(rel), "%s.%s", rel_stem, k_exts[i]);
        if (join_path_utf8(full, (int)sizeof(full), dir, rel) != 0) continue;
        if (is_regular_file_utf8(full, NULL)) {
            return theme_bag_add_file(bag, key, k_exts[i], full, 0,
                                      msg_cat, saw_messages, err, err_cap);
        }
    }
    return 0;
}

static int scan_audio_sfx(ThemeLoadBag* bag,
                          const char* dir,
                          DdzMessageCatalog* msg_cat,
                          int* saw_messages,
                          char* err, int err_cap)
{
#ifdef _WIN32
    char pattern[1024];
    wchar_t wpat[1024];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    if (join_path_utf8(pattern, (int)sizeof(pattern), dir, "audio\\sfx\\*.wav") != 0) {
        return 0;
    }
    if (!utf8_to_wide(pattern, wpat, 1024)) return 0;

    h = FindFirstFileW(wpat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;

    do {
        char fname[256];
        size_t flen;
        char stem[DDZ_RES_KEY_LEN];
        char key[DDZ_RES_KEY_LEN];
        char rel[320];
        char full[1024];
        int i;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!wide_to_utf8(fd.cFileName, fname, (int)sizeof(fname))) {
            FindClose(h);
            set_err_fmt(err, err_cap, "invalid filename encoding in audio/sfx");
            return -1;
        }
        flen = strlen(fname);
        if (flen <= 4u) continue;
        if (ascii_strcasecmp(fname + flen - 4u, ".wav") != 0) continue;
        if (flen - 4u >= sizeof(stem)) {
            FindClose(h);
            set_err_fmt(err, err_cap, "sfx filename too long: %s", fname);
            return -1;
        }
        memcpy(stem, fname, flen - 4u);
        stem[flen - 4u] = '\0';
        for (i = 0; stem[i] != '\0'; ++i) {
            stem[i] = ascii_tolower(stem[i]);
        }

        if (snprintf(key, sizeof(key), "audio.sfx.%s", stem) >= (int)sizeof(key)) {
            FindClose(h);
            set_err_fmt(err, err_cap, "sfx resource key too long: %s", stem);
            return -1;
        }
        snprintf(rel, sizeof(rel), "audio\\sfx\\%s", fname);
        if (join_path_utf8(full, (int)sizeof(full), dir, rel) != 0) {
            FindClose(h);
            set_err_fmt(err, err_cap, "sfx path too long: %s", fname);
            return -1;
        }
        if (theme_bag_add_file(bag, key, "wav", full, 0,
                               msg_cat, saw_messages, err, err_cap) != 0) {
            FindClose(h);
            return -1;
        }
    } while (FindNextFileW(h, &fd));

    FindClose(h);
#endif
    return 0;
}

static int parse_manifest_txt(ThemeLoadBag* bag,
                              const char* dir,
                              const char* manifest_path,
                              DdzMessageCatalog* msg_cat,
                              int* saw_messages,
                              char* err, int err_cap)
{
    unsigned char* raw = NULL;
    uint64_t rsize = 0;
    const char* text;
    int len;
    int pos = 0;
    char seen_keys[DDZ_RES_MAX_ITEMS][DDZ_RES_KEY_LEN];
    int seen_count = 0;

    if (read_entire_file_bounded(manifest_path, (uint64_t)(256 * 1024),
                                 &raw, &rsize, err, err_cap) != 0) {
        return -1;
    }

    text = (const char*)raw;
    len = (int)rsize;
    if (memchr(text, '\0', (size_t)len) != NULL) {
        free(raw);
        set_err_fmt(err, err_cap, "manifest.txt contains NUL byte");
        return -1;
    }

    if (len >= 3 &&
        (unsigned char)text[0] == 0xEFu &&
        (unsigned char)text[1] == 0xBBu &&
        (unsigned char)text[2] == 0xBFu) {
        pos = 3;
    }

    while (pos < len) {
        int line_start = pos;
        int line_end;
        char line_buf[1024];
        int lbytes;
        char* p;
        char* tok_key;
        char* tok_type;
        char* tok_rel;
        char* tok_extra;
        char full[1024];
        int i;

        while (pos < len && text[pos] != '\n') ++pos;
        line_end = pos;
        if (pos < len && text[pos] == '\n') ++pos;
        if (line_end > line_start && text[line_end - 1] == '\r') --line_end;

        lbytes = line_end - line_start;
        if (lbytes <= 0) continue;
        if (lbytes >= (int)sizeof(line_buf)) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt line too long");
            return -1;
        }
        memcpy(line_buf, text + line_start, (size_t)lbytes);
        line_buf[lbytes] = '\0';

        p = line_buf;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0' || *p == '#') continue;

        /* Tokenize: <key> <type> <rel_path> */
        tok_key = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        if (!*p) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt malformed line (need 3 fields)");
            return -1;
        }
        *p++ = '\0';

        while (*p == ' ' || *p == '\t') ++p;
        tok_type = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        if (!*p) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt malformed line (need 3 fields)");
            return -1;
        }
        *p++ = '\0';

        while (*p == ' ' || *p == '\t') ++p;
        tok_rel = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        if (*p) {
            *p++ = '\0';
            while (*p == ' ' || *p == '\t') ++p;
            tok_extra = (*p != '\0') ? p : NULL;
        } else {
            tok_extra = NULL;
        }

        if (!tok_key[0] || !tok_type[0] || !tok_rel[0] || tok_extra != NULL) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt line must be '<key> <type> <rel_path>'");
            return -1;
        }

        if (!rel_path_is_safe(tok_rel)) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt unsafe relative path: %s", tok_rel);
            return -1;
        }

        /* Reject duplicate keys within manifest.txt itself. */
        for (i = 0; i < seen_count; ++i) {
            if (strcmp(seen_keys[i], tok_key) == 0) {
                free(raw);
                set_err_fmt(err, err_cap, "duplicate key in manifest.txt: %s", tok_key);
                return -1;
            }
        }
        if (seen_count >= DDZ_RES_MAX_ITEMS) {
            free(raw);
            set_err_fmt(err, err_cap, "too many items in manifest.txt");
            return -1;
        }
        snprintf(seen_keys[seen_count++], DDZ_RES_KEY_LEN, "%s", tok_key);

        if (join_path_utf8(full, (int)sizeof(full), dir, tok_rel) != 0) {
            free(raw);
            set_err_fmt(err, err_cap, "manifest.txt path too long: %s", tok_rel);
            return -1;
        }

        /* Lowercase type token before validation. */
        for (i = 0; tok_type[i] != '\0'; ++i) {
            tok_type[i] = ascii_tolower(tok_type[i]);
        }

        if (theme_bag_add_file(bag, tok_key, tok_type, full, 1,
                               msg_cat, saw_messages, err, err_cap) != 0) {
            free(raw);
            return -1;
        }
    }

    free(raw);
    return 0;
}

DdzResStore* ddz_res_store_new(void)
{
    DdzResStore* s = (DdzResStore*)calloc(1, sizeof(DdzResStore));
    if (!s) return NULL;
    snprintf(s->manifest_sha256, sizeof(s->manifest_sha256), "-");
    return s;
}

void ddz_res_store_free(DdzResStore* store)
{
    if (!store) return;
    free_entry_array(store->entries, store->count);
    free(store);
}

static int scan_single_dir_into_bag(ThemeLoadBag* bag,
                                    const char* dir,
                                    DdzMessageCatalog* msg_cat,
                                    int* saw_messages,
                                    char* err, int err_cap)
{
    char full[1024];
    int card_id;

    if (err && err_cap > 0) err[0] = '\0';
    if (!bag || !dir || !dir[0]) {
        set_err_fmt(err, err_cap, "invalid resource directory");
        return -1;
    }
    if (!is_dir_utf8(dir)) {
        set_err_fmt(err, err_cap, "resource directory does not exist: %s", dir);
        return -1;
    }

    if (msg_cat) ddz_msg_catalog_init_default(msg_cat);
    if (saw_messages) *saw_messages = 0;

    /* 1. audio/bgm.wav */
    if (join_path_utf8(full, (int)sizeof(full), dir, "audio\\bgm.wav") == 0 &&
        is_regular_file_utf8(full, NULL)) {
        if (theme_bag_add_file(bag, "audio.bgm", "wav", full, 0,
                               msg_cat, saw_messages, err, err_cap) != 0) {
            return -1;
        }
    }

    /* 2. audio/sfx/<name>.wav */
    if (scan_audio_sfx(bag, dir, msg_cat, saw_messages, err, err_cap) != 0) {
        return -1;
    }

    /* 3. table/bg.{png,jpg,bmp} */
    if (probe_image_variants(bag, dir, "table\\bg", "table.bg",
                             msg_cat, saw_messages, err, err_cap) != 0) {
        return -1;
    }

    /* 4. cards/back.{png,jpg,bmp} */
    if (probe_image_variants(bag, dir, "cards\\back", "cards.back",
                             msg_cat, saw_messages, err, err_cap) != 0) {
        return -1;
    }

    /* 5. cards/<0..53>.{png,jpg,bmp} */
    for (card_id = 0; card_id < DDZ_NUM_CARDS; ++card_id) {
        char stem[64];
        char key[64];
        snprintf(stem, sizeof(stem), "cards\\%d", card_id);
        snprintf(key, sizeof(key), "cards.%d", card_id);
        if (probe_image_variants(bag, dir, stem, key,
                                 msg_cat, saw_messages, err, err_cap) != 0) {
            return -1;
        }
    }

    /* 6. messages.txt */
    if (join_path_utf8(full, (int)sizeof(full), dir, "messages.txt") == 0 &&
        is_regular_file_utf8(full, NULL)) {
        if (theme_bag_add_file(bag, "messages", "txt", full, 0,
                               msg_cat, saw_messages, err, err_cap) != 0) {
            return -1;
        }
    }

    /* 7. optional manifest.txt */
    if (join_path_utf8(full, (int)sizeof(full), dir, "manifest.txt") == 0 &&
        is_regular_file_utf8(full, NULL)) {
        if (parse_manifest_txt(bag, dir, full, msg_cat, saw_messages,
                               err, err_cap) != 0) {
            return -1;
        }
    }

    return 0;
}

static void commit_bag_to_store(DdzResStore* store, ThemeLoadBag* bag)
{
    int i;
    int write_idx = 0;
    for (i = 0; i < store->count; ++i) {
        if (store->entries[i].scope == DDZ_RES_SCOPE_THEME) {
            free(store->entries[i].data);
            store->entries[i].data = NULL;
        } else {
            if (write_idx != i) store->entries[write_idx] = store->entries[i];
            ++write_idx;
        }
    }
    store->count = write_idx;

    for (i = 0; i < bag->count; ++i) {
        store->entries[store->count++] = bag->items[i];
        bag->items[i].data = NULL;
    }
    recompute_manifest(store);
}

int ddz_res_store_load_dirs(DdzResStore* store,
                            const char* const* dirs,
                            int dir_count,
                            int strict_all,
                            DdzMessageCatalog* msg_catalog_out,
                            char* err, int err_cap)
{
    ThemeLoadBag* merged;
    DdzMessageCatalog merged_cat;
    int merged_saw_messages = 0;
    int valid_packs = 0;
    int p;

    if (err && err_cap > 0) err[0] = '\0';
    if (!store || dir_count < 0 || dir_count > DDZ_RES_MAX_PACKS ||
        (dir_count > 0 && !dirs)) {
        set_err_fmt(err, err_cap, "invalid resource directory list");
        return -1;
    }

    ddz_msg_catalog_init_default(&merged_cat);
    if (dir_count == 0) {
        ThemeLoadBag empty_bag;
        empty_bag.count = 0;
        empty_bag.total_bytes = 0u;
        commit_bag_to_store(store, &empty_bag);
        if (msg_catalog_out) *msg_catalog_out = merged_cat;
        return 0;
    }

    merged = (ThemeLoadBag*)calloc(1, sizeof(ThemeLoadBag));
    if (!merged) {
        set_err_fmt(err, err_cap, "out of memory");
        return -1;
    }

    for (p = 0; p < dir_count; ++p) {
        const char* dir = dirs[p];
        ThemeLoadBag* pack_bag;
        DdzMessageCatalog pack_cat;
        int pack_saw_msg = 0;
        char pack_err[256];
        int j;

        if (!dir || !dir[0]) {
            if (strict_all) {
                set_err_fmt(err, err_cap, "invalid resource directory");
                goto fail;
            }
            if (err && err_cap > 0 && err[0] == '\0') {
                set_err_fmt(err, err_cap, "invalid resource directory");
            }
            continue;
        }

        pack_bag = (ThemeLoadBag*)calloc(1, sizeof(ThemeLoadBag));
        if (!pack_bag) {
            set_err_fmt(err, err_cap, "out of memory");
            goto fail;
        }

        pack_err[0] = '\0';
        if (scan_single_dir_into_bag(pack_bag, dir, &pack_cat, &pack_saw_msg,
                                     pack_err, (int)sizeof(pack_err)) != 0) {
            free_entry_array(pack_bag->items, pack_bag->count);
            free(pack_bag);
            if (strict_all) {
                set_err_fmt(err, err_cap, "%s", pack_err[0] ? pack_err : "failed to load resource directory");
                goto fail;
            }
            if (err && err_cap > 0 && err[0] == '\0') {
                set_err_fmt(err, err_cap, "%s", pack_err[0] ? pack_err : "failed to load resource directory");
            }
            continue;
        }

        ++valid_packs;
        for (j = 0; j < pack_bag->count; ++j) {
            if (theme_bag_find(merged, pack_bag->items[j].key) >= 0) {
                /* Shadowed by higher-priority pack: drop without counting toward limits. */
                free(pack_bag->items[j].data);
                pack_bag->items[j].data = NULL;
                continue;
            }
            if (merged->count >= DDZ_RES_MAX_ITEMS) {
                free_entry_array(pack_bag->items + j, pack_bag->count - j);
                free(pack_bag);
                if (strict_all) {
                    set_err_fmt(err, err_cap, "too many resource items (max %d)", DDZ_RES_MAX_ITEMS);
                    goto fail;
                }
                if (err && err_cap > 0 && err[0] == '\0') {
                    set_err_fmt(err, err_cap, "too many resource items (max %d)", DDZ_RES_MAX_ITEMS);
                }
                pack_bag = NULL;
                break;
            }
            if (merged->total_bytes + pack_bag->items[j].size > (uint64_t)DDZ_RES_MAX_TOTAL_BYTES) {
                if (strict_all) {
                    free_entry_array(pack_bag->items + j, pack_bag->count - j);
                    free(pack_bag);
                    set_err_fmt(err, err_cap, "total resource size exceeds %d bytes", DDZ_RES_MAX_TOTAL_BYTES);
                    goto fail;
                }
                free(pack_bag->items[j].data);
                pack_bag->items[j].data = NULL;
                continue;
            }
            merged->items[merged->count] = pack_bag->items[j];
            snprintf(merged->paths[merged->count], DDZ_RES_PATH_MAX, "%s", pack_bag->paths[j]);
            merged->total_bytes += pack_bag->items[j].size;
            merged->count++;
            pack_bag->items[j].data = NULL;
        }

        if (pack_saw_msg && !merged_saw_messages) {
            merged_cat = pack_cat;
            merged_saw_messages = 1;
        }
        if (pack_bag) {
            free(pack_bag);
        }
    }

    if (valid_packs == 0) {
        if (err && err_cap > 0 && err[0] == '\0') {
            set_err_fmt(err, err_cap, "failed to load resource directory");
        }
        goto fail;
    }

    /* Ensure store capacity for merged THEME + existing DYNAMIC entries. */
    {
        int dyn_count = 0;
        int i;
        for (i = 0; i < store->count; ++i) {
            if (store->entries[i].scope != DDZ_RES_SCOPE_THEME) {
                ++dyn_count;
            }
        }
        if (dyn_count + merged->count > DDZ_RES_STORE_CAP) {
            set_err_fmt(err, err_cap, "resource store capacity exceeded");
            goto fail;
        }
    }

    commit_bag_to_store(store, merged);
    free(merged);
    if (msg_catalog_out) *msg_catalog_out = merged_cat;
    return 0;

fail:
    free_entry_array(merged->items, merged->count);
    free(merged);
    return -1;
}

int ddz_res_store_load_dir(DdzResStore* store,
                           const char* dir,
                           DdzMessageCatalog* msg_catalog_out,
                           char* err, int err_cap)
{
    return ddz_res_store_load_dirs(store, &dir, 1, 1, msg_catalog_out, err, err_cap);
}

int ddz_res_store_probe_dir(const char* dir,
                            int* out_items,
                            uint64_t* out_bytes,
                            char* err, int err_cap)
{
    ThemeLoadBag* bag;
    DdzMessageCatalog cat;
    int saw_msg = 0;
    int rc;

    if (out_items) *out_items = 0;
    if (out_bytes) *out_bytes = 0u;
    if (err && err_cap > 0) err[0] = '\0';

    bag = (ThemeLoadBag*)calloc(1, sizeof(ThemeLoadBag));
    if (!bag) {
        set_err_fmt(err, err_cap, "out of memory");
        return -1;
    }

    rc = scan_single_dir_into_bag(bag, dir, &cat, &saw_msg, err, err_cap);
    if (rc == 0) {
        if (out_items) *out_items = bag->count;
        if (out_bytes) *out_bytes = bag->total_bytes;
    }
    free_entry_array(bag->items, bag->count);
    free(bag);
    return rc;
}

int ddz_res_resolve_local_dirs(const char* const* dirs,
                               int dir_count,
                               DdzResLocalItem* out_items,
                               int cap,
                               int* out_count)
{
    int p;
    int count = 0;

    if (out_count) *out_count = 0;
    if (dir_count < 0 || dir_count > DDZ_RES_MAX_PACKS) return -1;
    if (dir_count > 0 && !dirs) return -1;
    if (cap < 0 || (cap > 0 && !out_items)) return -1;
    if (dir_count == 0 || cap == 0) return 0;

    for (p = 0; p < dir_count && count < cap; ++p) {
        const char* dir = dirs[p];
        ThemeLoadBag* pack_bag;
        DdzMessageCatalog cat;
        int saw_msg = 0;
        char pack_err[128];
        int j;

        if (!dir || !dir[0]) continue;
        pack_bag = (ThemeLoadBag*)calloc(1, sizeof(ThemeLoadBag));
        if (!pack_bag) return -1;

        if (scan_single_dir_into_bag(pack_bag, dir, &cat, &saw_msg,
                                     pack_err, (int)sizeof(pack_err)) == 0) {
            for (j = 0; j < pack_bag->count && count < cap; ++j) {
                int k;
                int dup = 0;
                for (k = 0; k < count; ++k) {
                    if (strcmp(out_items[k].key, pack_bag->items[j].key) == 0) {
                        dup = 1;
                        break;
                    }
                }
                if (dup) continue;
                snprintf(out_items[count].key, DDZ_RES_KEY_LEN, "%s", pack_bag->items[j].key);
                snprintf(out_items[count].type, DDZ_RES_TYPE_LEN, "%s", pack_bag->items[j].type);
                snprintf(out_items[count].path, DDZ_RES_PATH_MAX, "%s", pack_bag->paths[j]);
                ++count;
            }
        }
        free_entry_array(pack_bag->items, pack_bag->count);
        free(pack_bag);
    }

    if (out_count) *out_count = count;
    return 0;
}

int ddz_res_store_set_dynamic(DdzResStore* store,
                              const char* key,
                              const char* type,
                              const unsigned char* data,
                              int len)
{
    int i;
    int existing_idx = -1;
    unsigned char* copy;
    char hex[DDZ_RES_SHA256_HEX_LEN + 1];

    if (!store || !ddz_res_key_is_valid(key) || !ddz_res_type_is_valid(type)) {
        return -1;
    }
    if (!data || len <= 0 || len > DDZ_RES_MAX_FILE_BYTES) return -1;

    for (i = 0; i < store->count; ++i) {
        if (strcmp(store->entries[i].key, key) == 0) {
            if (store->entries[i].scope != DDZ_RES_SCOPE_DYNAMIC) {
                return -1; /* Cannot overwrite THEME resource via dynamic API */
            }
            existing_idx = i;
            break;
        }
    }
    if (existing_idx < 0 && store->count >= DDZ_RES_STORE_CAP) {
        return -1;
    }

    copy = (unsigned char*)malloc((size_t)len);
    if (!copy) return -1;
    memcpy(copy, data, (size_t)len);
    ddz_sha256_bytes_hex(copy, (size_t)len, hex);

    if (existing_idx >= 0) {
        DdzResEntry* e = &store->entries[existing_idx];
        free(e->data);
        e->data = copy;
        snprintf(e->type, sizeof(e->type), "%s", type);
        e->size = (uint64_t)len;
        snprintf(e->sha256, sizeof(e->sha256), "%s", hex);
    } else {
        DdzResEntry* e = &store->entries[store->count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->key, sizeof(e->key), "%s", key);
        snprintf(e->type, sizeof(e->type), "%s", type);
        e->scope = DDZ_RES_SCOPE_DYNAMIC;
        e->size = (uint64_t)len;
        snprintf(e->sha256, sizeof(e->sha256), "%s", hex);
        e->data = copy;
    }
    return 0;
}

int ddz_res_store_remove_dynamic(DdzResStore* store, const char* key)
{
    int i;
    if (!store || !key || !*key) return 0;
    for (i = 0; i < store->count; ++i) {
        if (store->entries[i].scope == DDZ_RES_SCOPE_DYNAMIC &&
            strcmp(store->entries[i].key, key) == 0) {
            free(store->entries[i].data);
            if (i + 1 < store->count) {
                memmove(&store->entries[i], &store->entries[i + 1],
                        (size_t)(store->count - i - 1) * sizeof(DdzResEntry));
            }
            --store->count;
            return 1;
        }
    }
    return 0;
}

const DdzResEntry* ddz_res_store_find(const DdzResStore* store, const char* key)
{
    int i;
    if (!store || !key || !*key) return NULL;
    for (i = 0; i < store->count; ++i) {
        if (strcmp(store->entries[i].key, key) == 0) {
            return &store->entries[i];
        }
    }
    return NULL;
}

int ddz_res_store_count(const DdzResStore* store)
{
    return store ? store->count : 0;
}

const DdzResEntry* ddz_res_store_at(const DdzResStore* store, int idx)
{
    if (!store || idx < 0 || idx >= store->count) return NULL;
    return &store->entries[idx];
}

const char* ddz_res_store_manifest_sha256(const DdzResStore* store)
{
    if (!store || !store->manifest_sha256[0]) return "-";
    return store->manifest_sha256;
}

void ddz_res_store_theme_totals(const DdzResStore* store,
                                int* out_count,
                                uint64_t* out_bytes)
{
    if (out_count) *out_count = store ? store->theme_count : 0;
    if (out_bytes) *out_bytes = store ? store->theme_bytes : 0u;
}

/* ----------------------------------------- Client content-addressed cache */

static void sanitize_ext(const char* type, char ext_out[DDZ_RES_TYPE_LEN])
{
    int i = 0;
    if (type && ddz_res_type_is_valid(type)) {
        while (type[i] != '\0' && i < DDZ_RES_TYPE_LEN - 1) {
            ext_out[i] = ascii_tolower(type[i]);
            ++i;
        }
        ext_out[i] = '\0';
        return;
    }
    snprintf(ext_out, DDZ_RES_TYPE_LEN, "bin");
}

int ddz_res_default_cache_dir(char* out, int cap)
{
    if (!out || cap <= 0) return -1;
    out[0] = '\0';
#ifdef _WIN32
    {
        wchar_t wbase[512];
        wchar_t wfull[768];
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", wbase, 512);
        if (n == 0 || n >= 512) {
            n = GetEnvironmentVariableW(L"TEMP", wbase, 512);
        }
        if (n > 0 && n < 512) {
            while (n > 0 && (wbase[n - 1] == L'\\' || wbase[n - 1] == L'/')) {
                wbase[--n] = L'\0';
            }
            if (_snwprintf(wfull, 768, L"%ls\\doudizhu-easyx\\res_cache", wbase) > 0) {
                wfull[767] = L'\0';
                {
                    int len = wide_to_utf8(wfull, out, cap);
                    if (len > 0) return len;
                }
            }
        }
    }
#endif
    {
        int n = snprintf(out, (size_t)cap, "res_cache");
        if (n <= 0 || n >= cap) {
            out[0] = '\0';
            return -1;
        }
        return n;
    }
}

static int resolve_cache_dir(const char* dir, char* out, int cap)
{
    if (dir && dir[0] != '\0') {
        int n = snprintf(out, (size_t)cap, "%s", dir);
        if (n <= 0 || n >= cap) return -1;
        return n;
    }
    return ddz_res_default_cache_dir(out, cap);
}

static int build_cache_file_path(const char* cache_dir,
                                 const char* sha256,
                                 const char* type,
                                 char* out, int cap)
{
    char dir_buf[DDZ_RES_PATH_MAX];
    char ext[DDZ_RES_TYPE_LEN];
    char fname[DDZ_RES_SHA256_HEX_LEN + DDZ_RES_TYPE_LEN + 4];

    if (!ddz_sha256_is_valid_hex(sha256)) return -1;
    if (resolve_cache_dir(cache_dir, dir_buf, (int)sizeof(dir_buf)) <= 0) return -1;
    sanitize_ext(type, ext);
    snprintf(fname, sizeof(fname), "%s.%s", sha256, ext);
    return join_path_utf8(out, cap, dir_buf, fname);
}

int ddz_res_cache_lookup_verified(const char* cache_dir,
                                  const char* sha256,
                                  const char* type,
                                  uint64_t expected_size,
                                  char* out_path, int out_cap)
{
    char full[1024];
    char actual_hex[65];
    uint64_t actual_size = 0;

    if (out_path && out_cap > 0) out_path[0] = '\0';
    if (build_cache_file_path(cache_dir, sha256, type, full, (int)sizeof(full)) != 0) {
        return 0;
    }
    if (!is_regular_file_utf8(full, NULL)) return 0;

    if (ddz_sha256_file_hex(full, actual_hex, &actual_size) != 0 ||
        (expected_size > 0u && actual_size != expected_size) ||
        strcmp(actual_hex, sha256) != 0) {
#ifdef _WIN32
        wchar_t wfull[1024];
        if (utf8_to_wide(full, wfull, 1024)) {
            DeleteFileW(wfull);
        }
#endif
        return 0;
    }

    if (out_path && out_cap > 0) {
        int n = snprintf(out_path, (size_t)out_cap, "%s", full);
        if (n <= 0 || n >= out_cap) {
            out_path[0] = '\0';
            return 0;
        }
    }
    return 1;
}

int ddz_res_cache_store_verified(const char* cache_dir,
                                 const char* expected_sha256,
                                 const char* type,
                                 const unsigned char* data,
                                 size_t len,
                                 char* out_path, int out_cap)
{
    char dir_buf[DDZ_RES_PATH_MAX];
    char actual_hex[65];
    char final_path[1024];
    char tmp_path[1024];
    char ext[DDZ_RES_TYPE_LEN];
    char tmp_name[160];
    FILE* fp;
    LONG seq;
#ifdef _WIN32
    wchar_t wdir[1024];
    wchar_t wtmp[1024];
    wchar_t wfinal[1024];
#endif

    if (out_path && out_cap > 0) out_path[0] = '\0';
    if ((!data && len > 0u) || len > (size_t)DDZ_RES_MAX_FILE_BYTES) return -1;

    ddz_sha256_bytes_hex(data, len, actual_hex);
    if (expected_sha256 && expected_sha256[0] != '\0') {
        if (!ddz_sha256_is_valid_hex(expected_sha256) ||
            strcmp(actual_hex, expected_sha256) != 0) {
            return -1;
        }
    }

    if (resolve_cache_dir(cache_dir, dir_buf, (int)sizeof(dir_buf)) <= 0) return -1;
    sanitize_ext(type, ext);

#ifdef _WIN32
    if (!utf8_to_wide(dir_buf, wdir, 1024)) return -1;
    if (ensure_dir_recursive_w(wdir) != 0) return -1;
#endif

    if (build_cache_file_path(dir_buf, actual_hex, ext, final_path, (int)sizeof(final_path)) != 0) {
        return -1;
    }

    seq = InterlockedIncrement(&g_tmp_seq);
    snprintf(tmp_name, sizeof(tmp_name), "%s.%s.%lu.%ld.tmp",
             actual_hex, ext, (unsigned long)GetCurrentProcessId(), (long)seq);
    if (join_path_utf8(tmp_path, (int)sizeof(tmp_path), dir_buf, tmp_name) != 0) {
        return -1;
    }

    fp = fopen_utf8(tmp_path, L"wb");
    if (!fp) return -1;
    if (len > 0u && fwrite(data, 1u, len, fp) != len) {
        fclose(fp);
#ifdef _WIN32
        if (utf8_to_wide(tmp_path, wtmp, 1024)) DeleteFileW(wtmp);
#endif
        return -1;
    }
    if (fflush(fp) != 0 || fclose(fp) != 0) {
#ifdef _WIN32
        if (utf8_to_wide(tmp_path, wtmp, 1024)) DeleteFileW(wtmp);
#endif
        return -1;
    }

#ifdef _WIN32
    if (!utf8_to_wide(tmp_path, wtmp, 1024) || !utf8_to_wide(final_path, wfinal, 1024)) {
        return -1;
    }
    if (!MoveFileExW(wtmp, wfinal, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(wtmp);
        /* Another thread/process may already have committed the identical content. */
        if (!ddz_res_cache_lookup_verified(dir_buf, actual_hex, ext,
                                           (uint64_t)len, out_path, out_cap)) {
            return -1;
        }
        return 0;
    }
#endif

    if (out_path && out_cap > 0) {
        int n = snprintf(out_path, (size_t)out_cap, "%s", final_path);
        if (n <= 0 || n >= out_cap) {
            out_path[0] = '\0';
            return -1;
        }
    }
    return 0;
}

static int has_tmp_suffix_w(const wchar_t* name)
{
    size_t len;
    if (!name) return 0;
    len = wcslen(name);
    if (len < 4u) return 0;
    return (_wcsicmp(name + len - 4u, L".tmp") == 0) ? 1 : 0;
}

int ddz_res_cache_stats(const char* dir, uint64_t* out_bytes, int* out_files)
{
    char dir_buf[DDZ_RES_PATH_MAX];
    uint64_t bytes = 0;
    int files = 0;

    if (out_bytes) *out_bytes = 0u;
    if (out_files) *out_files = 0;

    if (resolve_cache_dir(dir, dir_buf, (int)sizeof(dir_buf)) <= 0) return -1;
    if (!is_dir_utf8(dir_buf)) return 0;

#ifdef _WIN32
    {
        char pat[1024];
        wchar_t wpat[1024];
        WIN32_FIND_DATAW fd;
        HANDLE h;

        if (join_path_utf8(pat, (int)sizeof(pat), dir_buf, "*") != 0) return -1;
        if (!utf8_to_wide(pat, wpat, 1024)) return -1;

        h = FindFirstFileW(wpat, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (has_tmp_suffix_w(fd.cFileName)) continue;
            bytes += (((uint64_t)fd.nFileSizeHigh) << 32) | (uint64_t)fd.nFileSizeLow;
            ++files;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
#endif

    if (out_bytes) *out_bytes = bytes;
    if (out_files) *out_files = files;
    return 0;
}

int ddz_res_cache_clear(const char* dir)
{
    char dir_buf[DDZ_RES_PATH_MAX];
    int ok = 0;

    if (resolve_cache_dir(dir, dir_buf, (int)sizeof(dir_buf)) <= 0) return -1;
    if (!is_dir_utf8(dir_buf)) return 0;

#ifdef _WIN32
    {
        char pat[1024];
        wchar_t wpat[1024];
        WIN32_FIND_DATAW fd;
        HANDLE h;

        if (join_path_utf8(pat, (int)sizeof(pat), dir_buf, "*") != 0) return -1;
        if (!utf8_to_wide(pat, wpat, 1024)) return -1;

        h = FindFirstFileW(wpat, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            char fname[512];
            char full[1024];
            wchar_t wfull[1024];
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!wide_to_utf8(fd.cFileName, fname, (int)sizeof(fname))) {
                ok = -1;
                continue;
            }
            if (join_path_utf8(full, (int)sizeof(full), dir_buf, fname) != 0 ||
                !utf8_to_wide(full, wfull, 1024)) {
                ok = -1;
                continue;
            }
            if (!DeleteFileW(wfull)) {
                ok = -1;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
#endif
    return ok;
}
