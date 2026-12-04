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

/* --------------------------------------------------------- Instance catalog */
#define DDZ_MSG_CATALOG_MAX 64
#define DDZ_MSG_TEXT_CAP    128

typedef struct {
    int  id;
    char text[DDZ_MSG_TEXT_CAP];
} DdzMessageEntry;

typedef struct {
    DdzMessageEntry items[DDZ_MSG_CATALOG_MAX];
    int             count;
} DdzMessageCatalog;

/* Populates cat with compile-time default preset messages. */
void        ddz_msg_catalog_init_default(DdzMessageCatalog* cat);

/* Parses UTF-8 messages.txt (<id>\t<UTF-8 text>, optional UTF-8 BOM, CRLF/LF).
   Returns 0 on success (>= 1 valid entry), -1 on parse error (cat unchanged). */
int         ddz_msg_catalog_load_text(DdzMessageCatalog* cat,
                                      const char* utf8_data, int len);

int         ddz_msg_catalog_count(const DdzMessageCatalog* cat);

/* Returns 1 if idx is valid (writes id_out/text_out when non-NULL), 0 otherwise. */
int         ddz_msg_catalog_at(const DdzMessageCatalog* cat, int idx,
                               int* id_out, const char** text_out);

int         ddz_msg_catalog_is_valid_id(const DdzMessageCatalog* cat, int msg_id);
const char* ddz_msg_catalog_text(const DdzMessageCatalog* cat, int msg_id);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_MESSAGES_H */
