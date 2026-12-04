#ifndef DDZ_AVATAR_CODEC_H
#define DDZ_AVATAR_CODEC_H

#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Returns exact Base64 string length (excluding NUL) for raw_len bytes. */
int ddz_b64_encoded_len(int raw_len);

/* Encodes src[0..src_len-1] into out (must have >= ddz_b64_encoded_len(src_len)+1 bytes).
   Returns encoded length, or -1 on error. */
int ddz_b64_encode(const unsigned char* src, int src_len, char* out, int out_cap);

/* Strictly decodes Base64 string b64[0..b64_len-1] into out.
   Returns decoded byte count, or -1 on malformed Base64 / insufficient cap. */
int ddz_b64_decode(const char* b64, int b64_len, unsigned char* out, int out_cap);

/* Returns 1 if s[0..len-1] contains only valid Base64 characters (A-Z, a-z, 0-9, +, /, =). */
int ddz_b64_is_valid_chunk(const char* s, int len);

/* Encodes DDZ_AVATAR_NONE_MAGIC ("DDZ_DEFAULT_AVATAR") into Base64.
   Returns encoded length (24), or -1 on error. */
int ddz_avatar_encode_magic_b64(char* out, int out_cap);

/* Returns 1 if raw[0..raw_len-1] equals DDZ_AVATAR_NONE_MAGIC. */
int ddz_avatar_is_magic_raw(const unsigned char* raw, int raw_len);

/* Validates an uncompressed 256x256 24-bit or 32-bit Windows BMP.
   Returns 1 if valid, 0 otherwise. */
int ddz_avatar_validate_bmp(const unsigned char* bmp, int bmp_len,
                            int* out_w, int* out_h, int* out_bpp);

/* Validates a complete Base64 avatar payload.
   Returns 1 if valid (setting *out_is_magic = 1 for magic fallback, 0 for 256x256 BMP),
   or 0 if invalid. */
int ddz_avatar_validate_b64(const char* b64, int b64_len, int* out_is_magic);

/* Center-crops and bilinearly scales top-down 24-bit BGR or 32-bit BGRA pixels
   into dst_bgr24_topdown (256 * 256 * 3 bytes). Returns 1 on success, 0 on error. */
int ddz_avatar_scale_bgr_to_256(const unsigned char* src_bgr,
                                int src_w, int src_h, int src_stride, int src_bpp,
                                unsigned char* dst_bgr24_topdown);

/* Encodes top-down 24-bit BGR pixels into a standard bottom-up 24-bit BMP.
   Returns total BMP byte count, or -1 on error. */
int ddz_avatar_encode_rgb24_bmp(const unsigned char* bgr24_topdown,
                                int width, int height,
                                unsigned char* out_bmp, int out_cap);

/* Decodes a validated 256x256 24/32-bit BMP into top-down 32-bit BGRA (256*256*4 bytes).
   Returns 1 on success, 0 on error. */
int ddz_avatar_decode_bmp_to_bgra(const unsigned char* bmp, int bmp_len,
                                  unsigned char* out_bgra, int out_cap);

/* Loads an arbitrary-dimension 24/32-bit uncompressed .bmp file, center-crops & scales
   to 256x256 24-bit BMP in out_bmp. Returns BMP byte count, or -1 on error. */
int ddz_avatar_load_bmp_file_to_256(const char* path,
                                    unsigned char* out_bmp, int out_cap);

#ifdef __cplusplus
}
#endif

#endif /* DDZ_AVATAR_CODEC_H */
