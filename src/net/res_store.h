#ifndef DDZ_RES_STORE_H
#define DDZ_RES_STORE_H
/* ============================================================================
 *  res_store.h -- Server resource store, profile/policy helpers, and
 *                 client content-addressed cache utilities (protocol v2)
 * ========================================================================== */
#include "ddz_protocol.h"
#include "messages.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char           key[DDZ_RES_KEY_LEN];
    char           type[DDZ_RES_TYPE_LEN];
    int            scope;                           /* DDZ_RES_SCOPE_THEME / DYNAMIC */
    uint64_t       size;
    char           sha256[DDZ_RES_SHA256_HEX_LEN + 1];
    unsigned char* data;                            /* owned by DdzResStore */
} DdzResEntry;

typedef struct DdzResStore DdzResStore;

typedef struct {
    char key[DDZ_RES_KEY_LEN];
    char type[DDZ_RES_TYPE_LEN];
    char path[DDZ_RES_PATH_MAX];
} DdzResLocalItem;

/* ----------------------------------------------------- Server resource store */
DdzResStore*       ddz_res_store_new(void);
void               ddz_res_store_free(DdzResStore* store);

/* Loads theme resources from directory `dir` (conventional paths + optional
   manifest.txt). Validates PCM16 WAV headers for audio files, messages.txt syntax,
   and size/item limits. On failure, store THEME entries are unchanged and a
   human-readable ASCII description is written to err.
   If msg_catalog_out is non-NULL, it is populated with messages.txt if present
   or compile-time defaults otherwise.
   Returns 0 on success, -1 on error. */
int                ddz_res_store_load_dir(DdzResStore* store,
                                          const char* dir,
                                          DdzMessageCatalog* msg_catalog_out,
                                          char* err, int err_cap);

/* Loads and merges up to DDZ_RES_MAX_PACKS theme directories in high-to-low
   priority order (dirs[0] highest). Duplicate keys keep the highest-priority
   item (shadowed lower-priority items do not count against item/byte limits).
   If strict_all != 0, any directory error fails atomically without modifying
   THEME entries. If strict_all == 0, invalid directories are skipped as long as
   at least one directory succeeds (or dir_count == 0).
   Returns 0 on success, -1 on error. */
int                ddz_res_store_load_dirs(DdzResStore* store,
                                           const char* const* dirs,
                                           int dir_count,
                                           int strict_all,
                                           DdzMessageCatalog* msg_catalog_out,
                                           char* err, int err_cap);

/* Probes and validates a single theme resource directory without mutating any
   store. Outputs item count and total byte size on success.
   Returns 0 on success, -1 on error (writes ASCII reason to err). */
int                ddz_res_store_probe_dir(const char* dir,
                                           int* out_items,
                                           uint64_t* out_bytes,
                                           char* err, int err_cap);

/* Resolves winning (key, type, full_path) entries across local theme directories
   in high-to-low priority order (dirs[0] highest), skipping invalid directories.
   Returns 0 on success, -1 on invalid arguments. */
int                ddz_res_resolve_local_dirs(const char* const* dirs,
                                              int dir_count,
                                              DdzResLocalItem* out_items,
                                              int cap,
                                              int* out_count);

/* Inserts or updates a DYNAMIC resource entry (copies data, computes SHA-256).
   Returns 0 on success, -1 on error. */
int                ddz_res_store_set_dynamic(DdzResStore* store,
                                             const char* key,
                                             const char* type,
                                             const unsigned char* data,
                                             int len);

/* Removes a DYNAMIC resource entry by key. Returns 1 if removed, 0 if not found. */
int                ddz_res_store_remove_dynamic(DdzResStore* store,
                                                const char* key);

const DdzResEntry* ddz_res_store_find(const DdzResStore* store, const char* key);
int                ddz_res_store_count(const DdzResStore* store);
const DdzResEntry* ddz_res_store_at(const DdzResStore* store, int idx);

/* Deterministic SHA-256 over sorted THEME items ("<key> <size> <sha256>\n").
   Returns "-" when there are 0 THEME items. Never returns NULL. */
const char*        ddz_res_store_manifest_sha256(const DdzResStore* store);

/* Outputs count and total byte size of THEME items only. */
void               ddz_res_store_theme_totals(const DdzResStore* store,
                                              int* out_count,
                                              uint64_t* out_bytes);

/* --------------------------------------------- Profile, policy & validation */
int         ddz_user_id_is_valid(const char* uid);
int         ddz_res_key_is_valid(const char* key);
int         ddz_res_type_is_valid(const char* type);
int         ddz_res_validate_wav_pcm16(const unsigned char* data, size_t len);

/* Formats "user_id=<ascii>\nnick=<utf8>\n" into out.
   Returns formatted length (>0) on success, -1 on invalid input or small cap. */
int         ddz_profile_format(const char* user_id, const char* nick,
                               char* out, int out_cap);

/* Parses "user_id=<ascii>\nnick=<utf8>\n" (handles CRLF/LF).
   Returns 0 on success, -1 on invalid format. */
int         ddz_profile_parse(const char* data, int len,
                              char* user_id_out, int uid_cap,
                              char* nick_out, int nick_cap);

const char* ddz_res_policy_to_str(int policy);
/* Parses NONE / OPTIONAL / REQUIRED (ASCII case-insensitive). Returns 0 ok, -1 err. */
int         ddz_res_policy_from_str(const char* s, int* out_policy);

const char* ddz_res_scope_to_str(int scope);
/* Parses THEME / DYNAMIC (ASCII case-insensitive). Returns 0 ok, -1 err. */
int         ddz_res_scope_from_str(const char* s, int* out_scope);

const char* ddz_res_ack_to_str(int status);
/* Parses OK / PARTIAL / SKIP (ASCII case-insensitive). Returns 0 ok, -1 err. */
int         ddz_res_ack_from_str(const char* s, int* out_status);

/* ----------------------------------------- Client content-addressed cache */
/* Resolves default cache directory into UTF-8 out. Returns length (>0), or -1. */
int ddz_res_default_cache_dir(char* out, int cap);

/* Checks if <cache_dir>/<sha256>.<ext> exists and matches expected_size and sha256.
   If corrupt, deletes the corrupt file and returns 0.
   If valid, writes full path to out_path (when non-NULL) and returns 1. */
int ddz_res_cache_lookup_verified(const char* cache_dir,
                                  const char* sha256,
                                  const char* type,
                                  uint64_t expected_size,
                                  char* out_path, int out_cap);

/* Verifies SHA-256 of data[0..len-1] against expected_sha256 (if non-NULL/non-empty),
   creates cache_dir if needed, and atomically writes via temp file + rename.
   Writes final path to out_path (when non-NULL).
   Returns 0 on success, -1 on error or hash mismatch. */
int ddz_res_cache_store_verified(const char* cache_dir,
                                 const char* expected_sha256,
                                 const char* type,
                                 const unsigned char* data,
                                 size_t len,
                                 char* out_path, int out_cap);

/* Computes total bytes and file count in cache dir (NULL/empty = default dir).
   Returns 0 on success (0/0 if dir absent), -1 on error. */
int ddz_res_cache_stats(const char* dir, uint64_t* out_bytes, int* out_files);

/* Removes cached files in dir (NULL/empty = default dir).
   Returns 0 on success (including if dir absent), -1 on error. */
int ddz_res_cache_clear(const char* dir);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_RES_STORE_H */
