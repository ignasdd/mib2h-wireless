/* SHA-1 (FIPS 180-1). Used by wlaa_hotspot.c (the hotspot's key) and wlaa_unit.c (is it the same file?). */
#ifndef WLAA_SHA1_H
#define WLAA_SHA1_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
struct sha { uint32_t h[5]; uint8_t b[64]; uint32_t n; };
static uint32_t rol(uint32_t x, int n) { return x << n | x >> (32 - n); }

static void sha_block(struct sha *s)
{
    uint32_t w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f, k, t;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)s->b[4 * i] << 24 | s->b[4 * i + 1] << 16 | s->b[4 * i + 2] << 8 | s->b[4 * i + 3];
    for (; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (i = 0; i < 80; i++) {
        if (i < 20) f = (b & c) | (~b & d), k = 0x5a827999;
        else if (i < 40) f = b ^ c ^ d, k = 0x6ed9eba1;
        else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
        else f = b ^ c ^ d, k = 0xca62c1d6;
        t = rol(a, 5) + f + e + k + w[i]; e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha_init(struct sha *s)
{
    static const uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
    memcpy(s->h, h, sizeof h); s->n = 0;
}
static void sha_add(struct sha *s, const void *p, size_t n)
{
    const uint8_t *q = p;
    while (n--) { s->b[s->n++ % 64] = *q++; if (s->n % 64 == 0) sha_block(s); }
}
static void sha_end(struct sha *s, uint8_t out[20])
{
    uint32_t bits = s->n * 8;
    uint8_t z = 0x80, l[8] = { 0, 0, 0, 0, bits >> 24, bits >> 16, bits >> 8, bits };
    int i;
    sha_add(s, &z, 1); z = 0;
    while (s->n % 64 != 56) sha_add(s, &z, 1);
    sha_add(s, l, 8);
    for (i = 0; i < 20; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}
#endif
