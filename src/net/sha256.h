#ifndef DDZ_SHA256_H
#define DDZ_SHA256_H
/* ============================================================================
 *  sha256.h -- Pure C99 FIPS 180-4 SHA-256 implementation
 * ========================================================================== */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t      state[8];
    uint64_t      bitlen;
    unsigned char buf[64];
    size_t        buflen;
} DdzSha256Ctx;

void ddz_sha256_init(DdzSha256Ctx* ctx);
void ddz_sha256_update(DdzSha256Ctx* ctx, const unsigned char* data, size_t len);
void ddz_sha256_final(DdzSha256Ctx* ctx, unsigned char digest[32]);

void ddz_sha256_to_hex(const unsigned char digest[32], char hex65[65]);
void ddz_sha256_bytes_hex(const unsigned char* data, size_t len, char hex65[65]);

/* Computes lowercase 64-char hex SHA-256 of file at UTF-8 `path`.
   Writes total file byte size to *out_size if non-NULL.
   Returns 0 on success, -1 on I/O or parameter error. */
int  ddz_sha256_file_hex(const char* path, char hex65[65], uint64_t* out_size);

/* Returns 1 if hex is exactly 64 lowercase hexadecimal chars [0-9a-f], else 0. */
int  ddz_sha256_is_valid_hex(const char* hex);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_SHA256_H */
