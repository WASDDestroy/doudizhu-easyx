#ifndef DDZ_MESSAGES_H
#define DDZ_MESSAGES_H
/* ============================================================================
 *  messages.h -- Compile-time preset quick-message catalog
 *
 *  Shared between server and client (pure C99 header, zero runtime state).
 *  Wire messages transmit only (msg_id, scope); text is resolved locally.
 * ========================================================================== */
#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int         id;
    const char* text;   /* UTF-8 preset message text */
} DdzPresetMessage;

int                     ddz_messages_count(void);
const DdzPresetMessage* ddz_messages_at(int index);
const DdzPresetMessage* ddz_messages_find(int msg_id);
int                     ddz_messages_is_valid_id(int msg_id);
const char*             ddz_messages_text(int msg_id);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_MESSAGES_H */
