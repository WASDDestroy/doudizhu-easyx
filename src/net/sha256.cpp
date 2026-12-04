/* ============================================================================
 *  sha256.cpp -- Pure C99 FIPS 180-4 SHA-256 implementation
 * ========================================================================== */
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#endif

#include "sha256.h"

#include <stdio.h>
#include <string.h>

static const uint32_t k_sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotr32(uint32_t x, unsigned int n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(DdzSha256Ctx* ctx, const unsigned char block[64])
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    int i;

    for (i = 0; i < 16; ++i) {
        int j = i * 4;
        w[i] = ((uint32_t)block[j] << 24) |
               ((uint32_t)block[j + 1] << 16) |
               ((uint32_t)block[j + 2] << 8) |
               ((uint32_t)block[j + 3]);
    }
    for (i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    f = ctx->state[5];
    g = ctx->state[6];
    h = ctx->state[7];

    for (i = 0; i < 64; ++i) {
        uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + k_sha256_k[i] + w[i];
        uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

void ddz_sha256_init(DdzSha256Ctx* ctx)
{
    if (!ctx) return;
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
    ctx->bitlen = 0;
    ctx->buflen = 0;
}

void ddz_sha256_update(DdzSha256Ctx* ctx, const unsigned char* data, size_t len)
{
    size_t i = 0;
    if (!ctx || (!data && len > 0)) return;

    while (i < len) {
        size_t take = 64u - ctx->buflen;
        if (take > len - i) take = len - i;
        memcpy(ctx->buf + ctx->buflen, data + i, take);
        ctx->buflen += take;
        i += take;
        if (ctx->buflen == 64u) {
            sha256_transform(ctx, ctx->buf);
            ctx->bitlen += 512u;
            ctx->buflen = 0;
        }
    }
}

void ddz_sha256_final(DdzSha256Ctx* ctx, unsigned char digest[32])
{
    size_t i;
    uint64_t total_bits;

    if (!ctx || !digest) return;

    total_bits = ctx->bitlen + (uint64_t)ctx->buflen * 8u;

    ctx->buf[ctx->buflen++] = 0x80u;
    if (ctx->buflen > 56u) {
        while (ctx->buflen < 64u) ctx->buf[ctx->buflen++] = 0x00u;
        sha256_transform(ctx, ctx->buf);
        ctx->buflen = 0;
    }
    while (ctx->buflen < 56u) ctx->buf[ctx->buflen++] = 0x00u;

    for (i = 0; i < 8u; ++i) {
        ctx->buf[56u + i] = (unsigned char)((total_bits >> ((7u - i) * 8u)) & 0xFFu);
    }
    sha256_transform(ctx, ctx->buf);

    for (i = 0; i < 8u; ++i) {
        digest[i * 4u + 0u] = (unsigned char)((ctx->state[i] >> 24) & 0xFFu);
        digest[i * 4u + 1u] = (unsigned char)((ctx->state[i] >> 16) & 0xFFu);
        digest[i * 4u + 2u] = (unsigned char)((ctx->state[i] >> 8) & 0xFFu);
        digest[i * 4u + 3u] = (unsigned char)(ctx->state[i] & 0xFFu);
    }
}

void ddz_sha256_to_hex(const unsigned char digest[32], char hex65[65])
{
    static const char k_hex[] = "0123456789abcdef";
    int i;
    if (!digest || !hex65) return;
    for (i = 0; i < 32; ++i) {
        hex65[i * 2]     = k_hex[(digest[i] >> 4) & 0x0Fu];
        hex65[i * 2 + 1] = k_hex[digest[i] & 0x0Fu];
    }
    hex65[64] = '\0';
}

void ddz_sha256_bytes_hex(const unsigned char* data, size_t len, char hex65[65])
{
    DdzSha256Ctx ctx;
    unsigned char digest[32];
    if (!hex65) return;
    ddz_sha256_init(&ctx);
    if (data && len > 0) {
        ddz_sha256_update(&ctx, data, len);
    }
    ddz_sha256_final(&ctx, digest);
    ddz_sha256_to_hex(digest, hex65);
}

static FILE* open_read_utf8(const char* path)
{
    if (!path || !*path) return NULL;
#ifdef _WIN32
    {
        wchar_t wpath[1024];
        int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath,
                                       (int)(sizeof(wpath) / sizeof(wpath[0])));
        if (wlen > 0) {
            return _wfopen(wpath, L"rb");
        }
    }
#endif
    return fopen(path, "rb");
}

int ddz_sha256_file_hex(const char* path, char hex65[65], uint64_t* out_size)
{
    FILE* fp;
    DdzSha256Ctx ctx;
    unsigned char buf[16384];
    unsigned char digest[32];
    uint64_t total = 0;

    if (!path || !*path || !hex65) return -1;
    fp = open_read_utf8(path);
    if (!fp) return -1;

    ddz_sha256_init(&ctx);
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n > 0) {
            ddz_sha256_update(&ctx, buf, n);
            total += (uint64_t)n;
        }
        if (n < sizeof(buf)) {
            if (ferror(fp)) {
                fclose(fp);
                return -1;
            }
            break;
        }
    }
    fclose(fp);

    ddz_sha256_final(&ctx, digest);
    ddz_sha256_to_hex(digest, hex65);
    if (out_size) *out_size = total;
    return 0;
}

int ddz_sha256_is_valid_hex(const char* hex)
{
    int i;
    if (!hex) return 0;
    for (i = 0; i < 64; ++i) {
        char c = hex[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
    }
    return (hex[64] == '\0') ? 1 : 0;
}
