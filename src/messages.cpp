/* ============================================================================
 *  messages.cpp -- Compile-time preset quick-message data source
 *
 *  Compiled into both server and client binaries so both sides share the
 *  exact same preset IDs and local UTF-8 message mapping.
 * ========================================================================== */
#include "messages.h"

#include <stddef.h>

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
