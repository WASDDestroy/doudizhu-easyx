/* ============================================================================
 *  messages.cpp -- Compile-time preset quick-message data source
 *
 *  Compiled into both server and client binaries so both sides share the
 *  exact same preset IDs and local UTF-8 message mapping.
 * ========================================================================== */
#include "messages.h"

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const DdzPresetMessage k_preset_messages[] = {
    { 1,  "快点吧，我等到花儿都谢了！" },
    { 2,  "你的牌打得也太好了！" },
    { 3,  "不要吵了，专心打牌吧！" },
    { 4,  "大家好，很高兴见到各位！" },
    { 5,  "合作愉快，配合起来！" },
    { 6,  "我来顶住地主，你先走！" },
    { 7,  "别拆牌，让我来压！" },
    { 8,  "小心！对面可能有炸弹！" },
    { 9,  "我手牌很顺，放我走！" },
    { 10, "这把稳了，再来一局！" }
};

int ddz_messages_count(void)
{
    return (int)(sizeof(k_preset_messages) / sizeof(k_preset_messages[0]));
}

const DdzPresetMessage* ddz_messages_at(int index)
{
    int n = ddz_messages_count();
    if (index < 0 || index >= n) return NULL;
    return &k_preset_messages[index];
}

const DdzPresetMessage* ddz_messages_find(int msg_id)
{
    int i;
    int n = ddz_messages_count();
    for (i = 0; i < n; ++i) {
        if (k_preset_messages[i].id == msg_id) {
            return &k_preset_messages[i];
        }
    }
    return NULL;
}

int ddz_messages_is_valid_id(int msg_id)
{
    return ddz_messages_find(msg_id) != NULL ? 1 : 0;
}

const char* ddz_messages_text(int msg_id)
{
    const DdzPresetMessage* m = ddz_messages_find(msg_id);
    return m ? m->text : NULL;
}

static void copy_utf8_bounded(char* dst, int cap, const char* src, int src_len)
{
    int n;
    if (!dst || cap <= 0) return;
    if (!src || src_len <= 0) {
        dst[0] = '\0';
        return;
    }
    n = (src_len < cap - 1) ? src_len : (cap - 1);
    /* Avoid slicing a multi-byte UTF-8 sequence in half when truncating. */
    if (src_len >= cap) {
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) {
            --n;
        }
    }
    if (n > 0) memcpy(dst, src, (size_t)n);
    dst[n] = '\0';
}

void ddz_msg_catalog_init_default(DdzMessageCatalog* cat)
{
    int i;
    int n;
    if (!cat) return;
    memset(cat, 0, sizeof(*cat));
    n = ddz_messages_count();
    if (n > DDZ_MSG_CATALOG_MAX) n = DDZ_MSG_CATALOG_MAX;
    for (i = 0; i < n; ++i) {
        const DdzPresetMessage* m = &k_preset_messages[i];
        cat->items[i].id = m->id;
        copy_utf8_bounded(cat->items[i].text, DDZ_MSG_TEXT_CAP,
                          m->text, (int)strlen(m->text));
    }
    cat->count = n;
}

int ddz_msg_catalog_load_text(DdzMessageCatalog* cat,
                              const char* utf8_data, int len)
{
    DdzMessageCatalog tmp;
    int pos = 0;

    if (!cat || !utf8_data || len <= 0) return -1;

    /* Reject embedded NUL bytes. */
    if (memchr(utf8_data, '\0', (size_t)len) != NULL) return -1;

    memset(&tmp, 0, sizeof(tmp));

    /* Strip UTF-8 BOM if present. */
    if (len >= 3 &&
        (unsigned char)utf8_data[0] == 0xEFu &&
        (unsigned char)utf8_data[1] == 0xBBu &&
        (unsigned char)utf8_data[2] == 0xBFu) {
        pos = 3;
    }

    while (pos < len) {
        int line_start = pos;
        int line_end;
        int tab_pos = -1;
        int i;
        int first_nonws = -1;
        long id_val = 0;
        int id_digits = 0;
        int text_start;
        int text_end;

        while (pos < len && utf8_data[pos] != '\n') ++pos;
        line_end = pos;
        if (pos < len && utf8_data[pos] == '\n') ++pos;

        /* Strip trailing CR (CRLF support). */
        if (line_end > line_start && utf8_data[line_end - 1] == '\r') {
            --line_end;
        }

        /* Check if blank or comment line. */
        for (i = line_start; i < line_end; ++i) {
            if (utf8_data[i] != ' ' && utf8_data[i] != '\t') {
                first_nonws = i;
                break;
            }
        }
        if (first_nonws < 0 || utf8_data[first_nonws] == '#') {
            continue;
        }

        /* Find first tab separator (<id>\t<UTF-8 text>). */
        for (i = line_start; i < line_end; ++i) {
            if (utf8_data[i] == '\t') {
                tab_pos = i;
                break;
            }
        }
        if (tab_pos < 0) return -1;

        /* Parse positive integer ID before tab (optional surrounding spaces). */
        {
            int p = line_start;
            int q = tab_pos;
            while (p < q && utf8_data[p] == ' ') ++p;
            while (q > p && utf8_data[q - 1] == ' ') --q;
            if (p >= q) return -1;
            for (i = p; i < q; ++i) {
                char ch = utf8_data[i];
                if (ch < '0' || ch > '9') return -1;
                if (id_val > (LONG_MAX - 9L) / 10L) return -1;
                id_val = id_val * 10L + (long)(ch - '0');
                ++id_digits;
            }
            if (id_digits <= 0 || id_val <= 0 || id_val > INT_MAX) return -1;
        }

        /* Extract text after tab; trim trailing CR/LF/spaces? Keep text intact except CR. */
        text_start = tab_pos + 1;
        text_end = line_end;
        if (text_end <= text_start) return -1;

        /* Require at least one non-whitespace byte in text. */
        {
            int has_visible = 0;
            for (i = text_start; i < text_end; ++i) {
                if (utf8_data[i] != ' ' && utf8_data[i] != '\t') {
                    has_visible = 1;
                    break;
                }
            }
            if (!has_visible) return -1;
        }

        /* Reject duplicate IDs and catalog overflow. */
        for (i = 0; i < tmp.count; ++i) {
            if (tmp.items[i].id == (int)id_val) return -1;
        }
        if (tmp.count >= DDZ_MSG_CATALOG_MAX) return -1;

        tmp.items[tmp.count].id = (int)id_val;
        copy_utf8_bounded(tmp.items[tmp.count].text, DDZ_MSG_TEXT_CAP,
                          utf8_data + text_start, text_end - text_start);
        ++tmp.count;
    }

    if (tmp.count <= 0) return -1;
    *cat = tmp;
    return 0;
}

int ddz_msg_catalog_count(const DdzMessageCatalog* cat)
{
    if (!cat || cat->count < 0) return 0;
    return (cat->count <= DDZ_MSG_CATALOG_MAX) ? cat->count : DDZ_MSG_CATALOG_MAX;
}

int ddz_msg_catalog_at(const DdzMessageCatalog* cat, int idx,
                       int* id_out, const char** text_out)
{
    int n = ddz_msg_catalog_count(cat);
    if (idx < 0 || idx >= n) return 0;
    if (id_out) *id_out = cat->items[idx].id;
    if (text_out) *text_out = cat->items[idx].text;
    return 1;
}

int ddz_msg_catalog_is_valid_id(const DdzMessageCatalog* cat, int msg_id)
{
    return ddz_msg_catalog_text(cat, msg_id) != NULL ? 1 : 0;
}

const char* ddz_msg_catalog_text(const DdzMessageCatalog* cat, int msg_id)
{
    int i;
    int n = ddz_msg_catalog_count(cat);
    for (i = 0; i < n; ++i) {
        if (cat->items[i].id == msg_id) {
            return cat->items[i].text;
        }
    }
    return NULL;
}
