/*******************************************************************************
 * wpa_crypto.c - SHA-1 (FIPS 180-4), HMAC (RFC 2104), PBKDF2 (RFC 8018),
 * the 802.11 PRF, AES-128 (FIPS 197), key unwrap (RFC 3394) and CCMP
 * (IEEE 802.11 CCM with M = 8, L = 2)
 ******************************************************************************/
#include <string.h>
#include "wifi.h"

/* ------------------------------------------------------------------ SHA-1 */

#define ROL(x, n)   (((x) << (n)) | ((x) >> (32 - (n))))

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80], a, b, c, d, e, f, k, t;
    uint8_t  i;

    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
               ((uint32_t)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (; i < 80; i++)
        w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
    for (i = 0; i < 80; i++)
    {
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5a827999u; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ed9eba1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdcu; }
        else             { f = b ^ c ^ d;                   k = 0xca62c1d6u; }
        t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void Sha1_Init(SHA1_CTX *c)
{
    c->h[0] = 0x67452301u; c->h[1] = 0xefcdab89u; c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u; c->h[4] = 0xc3d2e1f0u;
    c->total = 0;
    c->used = 0;
}

void Sha1_Update(SHA1_CTX *c, const uint8_t *p, uint32_t n)
{
    c->total += n;
    while (n)
    {
        uint32_t k = 64u - c->used;

        if (k > n)
            k = n;
        memcpy(&c->buf[c->used], p, k);
        c->used = (uint8_t)(c->used + k);
        p += k;
        n -= k;
        if (c->used == 64u)
        {
            sha1_block(c->h, c->buf);
            c->used = 0;
        }
    }
}

void Sha1_Final(SHA1_CTX *c, uint8_t out[20])
{
    uint32_t bits = c->total << 3;
    uint8_t  i;

    c->buf[c->used++] = 0x80;
    if (c->used > 56u)
    {
        memset(&c->buf[c->used], 0, 64u - c->used);
        sha1_block(c->h, c->buf);
        c->used = 0;
    }
    memset(&c->buf[c->used], 0, 56u - c->used);
    c->buf[56] = 0; c->buf[57] = 0; c->buf[58] = 0;
    c->buf[59] = (uint8_t)(c->total >> 29);
    c->buf[60] = (uint8_t)(bits >> 24); c->buf[61] = (uint8_t)(bits >> 16);
    c->buf[62] = (uint8_t)(bits >> 8);  c->buf[63] = (uint8_t)bits;
    sha1_block(c->h, c->buf);
    for (i = 0; i < 20; i++)
        out[i] = (uint8_t)(c->h[i >> 2] >> (24 - 8 * (i & 3)));
}

/* ------------------------------------------------------------------ HMAC, PBKDF2, PRF */

/* SHA-1 states after the inner and outer pads of a key */
static void hmac_pads(const uint8_t *key, uint32_t klen, SHA1_CTX *in, SHA1_CTX *out)
{
    uint8_t k[64], pad[64], i;

    memset(k, 0, sizeof k);
    if (klen > 64u)
    {
        Sha1_Init(in);
        Sha1_Update(in, key, klen);
        Sha1_Final(in, k);
    }
    else
        memcpy(k, key, klen);

    for (i = 0; i < 64u; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x36u);
    Sha1_Init(in);
    Sha1_Update(in, pad, 64);
    for (i = 0; i < 64u; i++)
        pad[i] = (uint8_t)(k[i] ^ 0x5cu);
    Sha1_Init(out);
    Sha1_Update(out, pad, 64);
}

void Hmac_Sha1(const uint8_t *key, uint32_t klen, uint8_t n, const uint8_t *const part[],
               const uint32_t len[], uint8_t mac[20])
{
    SHA1_CTX in, out;
    uint8_t  inner[20], i;

    hmac_pads(key, klen, &in, &out);
    for (i = 0; i < n; i++)
        Sha1_Update(&in, part[i], len[i]);
    Sha1_Final(&in, inner);
    Sha1_Update(&out, inner, 20);
    Sha1_Final(&out, mac);
}

static void (*yield)(void);

void Wpa_SetYield(void (*fn)(void))
{
    yield = fn;
}

void Wpa_Pmk(const char *pass, const uint8_t *ssid, uint8_t ssid_len, uint8_t pmk[32])
{
    SHA1_CTX in, out, c;
    uint8_t  u[20], t[20], cnt[4] = { 0, 0, 0, 0 };
    uint16_t j;
    uint8_t  blk, i;

    hmac_pads((const uint8_t *)pass, (uint32_t)strlen(pass), &in, &out);
    for (blk = 1; blk <= 2u; blk++)
    {
        cnt[3] = blk;
        c = in;                                 /* U1 = HMAC(pass, SSID | INT(blk)) */
        Sha1_Update(&c, ssid, ssid_len);
        Sha1_Update(&c, cnt, 4);
        Sha1_Final(&c, u);
        c = out;
        Sha1_Update(&c, u, 20);
        Sha1_Final(&c, u);
        memcpy(t, u, 20);
        for (j = 1; j < 4096u; j++)             /* U2..U4096, XORed into T */
        {
            c = in;
            Sha1_Update(&c, u, 20);
            Sha1_Final(&c, u);
            c = out;
            Sha1_Update(&c, u, 20);
            Sha1_Final(&c, u);
            for (i = 0; i < 20u; i++)
                t[i] ^= u[i];
            if ((j & 255u) == 0u && yield)      /* about every 4 ms on the PIC */
                yield();
        }
        memcpy(&pmk[(blk - 1u) * 20u], t, (blk == 1u) ? 20u : 12u);
    }
}

void Wpa_Prf(const uint8_t *key, uint32_t klen, const char *label, const uint8_t *data,
             uint32_t dlen, uint8_t *out, uint32_t olen)
{
    static const uint8_t zero = 0;
    const uint8_t *part[4];
    uint32_t len[4], n;
    uint8_t  mac[20], i = 0;

    part[0] = (const uint8_t *)label; len[0] = (uint32_t)strlen(label);
    part[1] = &zero;                  len[1] = 1;
    part[2] = data;                   len[2] = dlen;
    part[3] = &i;                     len[3] = 1;
    while (olen)
    {
        Hmac_Sha1(key, klen, 4, part, len, mac);
        n = (olen < 20u) ? olen : 20u;
        memcpy(out, mac, n);
        out += n;
        olen -= n;
        i++;
    }
}

/* ------------------------------------------------------------------ AES-128 */

static const uint8_t sbox[256] =
{
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

static const uint8_t rsbox[256] =
{
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d
};

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0u));
}

static uint8_t gmul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;

    while (b)
    {
        if (b & 1u)
            r ^= a;
        a = xtime(a);
        b >>= 1;
    }
    return r;
}

void Aes_SetKey(AES_CTX *a, const uint8_t key[16])
{
    uint8_t i, rcon = 1, t[4];

    memcpy(a->rk, key, 16);
    for (i = 4; i < 44u; i++)
    {
        memcpy(t, &a->rk[4 * (i - 1)], 4);
        if ((i & 3u) == 0u)
        {
            uint8_t s = t[0];

            t[0] = (uint8_t)(sbox[t[1]] ^ rcon);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[s];
            rcon = xtime(rcon);
        }
        a->rk[4 * i]     = (uint8_t)(a->rk[4 * (i - 4)] ^ t[0]);
        a->rk[4 * i + 1] = (uint8_t)(a->rk[4 * (i - 4) + 1] ^ t[1]);
        a->rk[4 * i + 2] = (uint8_t)(a->rk[4 * (i - 4) + 2] ^ t[2]);
        a->rk[4 * i + 3] = (uint8_t)(a->rk[4 * (i - 4) + 3] ^ t[3]);
    }
}

static void add_key(uint8_t s[16], const uint8_t *rk)
{
    uint8_t i;

    for (i = 0; i < 16u; i++)
        s[i] ^= rk[i];
}

void Aes_Encrypt(const AES_CTX *a, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16], r, c, i;

    memcpy(s, in, 16);
    add_key(s, a->rk);
    for (r = 1; r <= 10u; r++)
    {
        for (i = 0; i < 16u; i++)               /* SubBytes, ShiftRows (column-major state) */
            t[i] = sbox[s[(i + 4u * (i & 3u)) & 15u]];
        if (r < 10u)                            /* MixColumns */
            for (c = 0; c < 4u; c++)
            {
                uint8_t *p = &t[4 * c], x = (uint8_t)(p[0] ^ p[1] ^ p[2] ^ p[3]), p0 = p[0];

                p[0] ^= (uint8_t)(x ^ xtime((uint8_t)(p[0] ^ p[1])));
                p[1] ^= (uint8_t)(x ^ xtime((uint8_t)(p[1] ^ p[2])));
                p[2] ^= (uint8_t)(x ^ xtime((uint8_t)(p[2] ^ p[3])));
                p[3] ^= (uint8_t)(x ^ xtime((uint8_t)(p[3] ^ p0)));
            }
        memcpy(s, t, 16);
        add_key(s, &a->rk[16 * r]);
    }
    memcpy(out, s, 16);
}

void Aes_Decrypt(const AES_CTX *a, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16], r, c, i;

    memcpy(s, in, 16);
    add_key(s, &a->rk[160]);
    for (r = 9; ; r--)
    {
        for (i = 0; i < 16u; i++)               /* InvShiftRows, InvSubBytes */
            t[(i + 4u * (i & 3u)) & 15u] = rsbox[s[i]];
        add_key(t, &a->rk[16 * r]);
        if (r == 0u)
            break;
        for (c = 0; c < 4u; c++)                /* InvMixColumns */
        {
            uint8_t *p = &t[4 * c], b0 = p[0], b1 = p[1], b2 = p[2], b3 = p[3];

            p[0] = (uint8_t)(gmul(b0, 14) ^ gmul(b1, 11) ^ gmul(b2, 13) ^ gmul(b3, 9));
            p[1] = (uint8_t)(gmul(b0, 9) ^ gmul(b1, 14) ^ gmul(b2, 11) ^ gmul(b3, 13));
            p[2] = (uint8_t)(gmul(b0, 13) ^ gmul(b1, 9) ^ gmul(b2, 14) ^ gmul(b3, 11));
            p[3] = (uint8_t)(gmul(b0, 11) ^ gmul(b1, 13) ^ gmul(b2, 9) ^ gmul(b3, 14));
        }
        memcpy(s, t, 16);
    }
    memcpy(out, t, 16);
}

uint8_t Aes_Unwrap(const uint8_t kek[16], const uint8_t *in, uint16_t len, uint8_t *out)
{
    AES_CTX  a;
    uint8_t  b[16], i;
    uint16_t n = (uint16_t)(len / 8u - 1u), k;
    int8_t   j;

    if (len < 24u || (len & 7u))
        return 0;
    Aes_SetKey(&a, kek);
    memcpy(b, in, 8);                           /* A */
    memcpy(out, in + 8, (uint32_t)n * 8u);      /* R[1..n] */
    for (j = 5; j >= 0; j--)
        for (k = n; k >= 1u; k--)
        {
            uint32_t t = (uint32_t)n * (uint32_t)j + k;

            b[4] ^= (uint8_t)(t >> 24); b[5] ^= (uint8_t)(t >> 16);
            b[6] ^= (uint8_t)(t >> 8);  b[7] ^= (uint8_t)t;
            memcpy(&b[8], &out[(k - 1u) * 8u], 8);
            Aes_Decrypt(&a, b, b);
            memcpy(&out[(k - 1u) * 8u], &b[8], 8);
        }
    for (i = 0; i < 8u; i++)
        if (b[i] != 0xa6u)
            return 0;
    return 1;
}

/* ------------------------------------------------------------------ CCMP */

/* Nonce: priority, A2, PN5..PN0. AAD: FC with subtype bits 4-6, retry,
 * power management and more-data masked and Protected set; A1-A3; sequence
 * control with only the fragment number; QoS TID */
static void ccm_setup(const uint8_t *hdr, uint8_t hdr_len, uint64_t pn, uint16_t len,
                      uint8_t b0[16], uint8_t aad[32])
{
    uint8_t qos = (uint8_t)(hdr_len >= 26u && (hdr[0] & 0x80u)), i;

    b0[0] = 0x59;                               /* Adata, M = 8, L = 2 */
    b0[1] = qos ? (uint8_t)(hdr[24] & 0x0fu) : 0u;
    memcpy(&b0[2], &hdr[10], 6);
    for (i = 0; i < 6u; i++)
        b0[8 + i] = (uint8_t)(pn >> (40 - 8 * i));
    b0[14] = (uint8_t)(len >> 8);
    b0[15] = (uint8_t)len;

    memset(aad, 0, 32);
    aad[1] = qos ? 24u : 22u;                   /* AAD length, big-endian */
    aad[2] = (uint8_t)(hdr[0] & 0x8fu);
    aad[3] = (uint8_t)((hdr[1] & 0xc7u) | 0x40u);
    if (qos)
        aad[3] &= 0x7fu;
    memcpy(&aad[4], &hdr[4], 18);
    aad[22] = (uint8_t)(hdr[22] & 0x0fu);
    if (qos)
        aad[24] = (uint8_t)(hdr[24] & 0x0fu);
}

/* CBC-MAC over B0, AAD and the plaintext; then CTR over the plaintext
 * (counter 1..) and the MIC (counter 0) */
static void ccm(const uint8_t tk[16], const uint8_t *hdr, uint8_t hdr_len, uint64_t pn,
                uint8_t *data, uint16_t len, uint8_t decrypt, uint8_t mic[8])
{
    AES_CTX  a;
    uint8_t  b0[16], aad[32], x[16], ctr[16], s[16], i, n;
    uint16_t off, blk;

    Aes_SetKey(&a, tk);
    ccm_setup(hdr, hdr_len, pn, len, b0, aad);
    Aes_Encrypt(&a, b0, x);
    for (i = 0; i < 16u; i++)
        x[i] ^= aad[i];
    Aes_Encrypt(&a, x, x);
    for (i = 0; i < 16u; i++)
        x[i] ^= aad[16 + i];
    Aes_Encrypt(&a, x, x);

    ctr[0] = 0x01;
    memcpy(&ctr[1], &b0[1], 13);
    for (off = 0, blk = 1; off < len; off = (uint16_t)(off + 16u), blk++)
    {
        n = (uint8_t)(((uint16_t)(len - off) < 16u) ? (uint16_t)(len - off) : 16u);
        ctr[14] = (uint8_t)(blk >> 8);
        ctr[15] = (uint8_t)blk;
        Aes_Encrypt(&a, ctr, s);
        for (i = 0; i < n; i++)
        {
            if (decrypt)
                data[off + i] ^= s[i];
            x[i] ^= data[off + i];              /* MAC the plaintext */
            if (!decrypt)
                data[off + i] ^= s[i];
        }
        Aes_Encrypt(&a, x, x);
    }
    ctr[14] = 0;
    ctr[15] = 0;
    Aes_Encrypt(&a, ctr, s);
    for (i = 0; i < 8u; i++)
        mic[i] = (uint8_t)(x[i] ^ s[i]);
}

void Ccmp_Encrypt(const uint8_t tk[16], const uint8_t *hdr, uint8_t hdr_len, uint64_t pn,
                  uint8_t *data, uint16_t len)
{
    ccm(tk, hdr, hdr_len, pn, data, len, 0, &data[len]);
}

uint8_t Ccmp_Decrypt(const uint8_t tk[16], const uint8_t *hdr, uint8_t hdr_len, uint64_t pn,
                     uint8_t *data, uint16_t len)
{
    uint8_t mic[8], diff = 0, i;

    ccm(tk, hdr, hdr_len, pn, data, len, 1, mic);
    for (i = 0; i < 8u; i++)
        diff |= (uint8_t)(mic[i] ^ data[len + i]);
    return diff == 0u;
}

/* ------------------------------------------------------------------ TKIP */

static uint32_t get_le32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void michael_block(uint32_t *l, uint32_t *r, uint32_t m)
{
    *l ^= m;
    *r ^= (*l << 17) | (*l >> 15);
    *l += *r;
    *r ^= ((*l & 0xff00ff00u) >> 8) | ((*l & 0x00ff00ffu) << 8);
    *l += *r;
    *r ^= (*l << 3) | (*l >> 29);
    *l += *r;
    *r ^= (*l >> 2) | (*l << 30);
    *l += *r;
}

/* 32-bit little-endian words; the last one padded with 0x5A, then zeros,
 * then one zero word */
void Michael(const uint8_t key[8], const uint8_t *hdr16, const uint8_t *data, uint16_t len, uint8_t mic[8])
{
    uint32_t l = get_le32(key), r = get_le32(key + 4), m = 0x5a;
    uint16_t i;
    uint8_t  k;

    if (hdr16)
        for (i = 0; i < 16u; i = (uint16_t)(i + 4u))
            michael_block(&l, &r, get_le32(hdr16 + i));
    for (i = 0; i + 4u <= len; i = (uint16_t)(i + 4u))
        michael_block(&l, &r, get_le32(data + i));
    for (k = (uint8_t)(len - i); k > 0u; k--)
        m = (m << 8) | data[i + k - 1u];
    michael_block(&l, &r, m);
    michael_block(&l, &r, 0);
    for (k = 0; k < 4u; k++)
    {
        mic[k] = (uint8_t)(l >> (8u * k));
        mic[4u + k] = (uint8_t)(r >> (8u * k));
    }
}

/* TKIP S-box from the AES one: high byte 2*S[x], low byte 3*S[x]; the
 * function is S(v) = T[lo] ^ swap(T[hi]) */
static uint16_t tkip_s(uint16_t v)
{
    uint8_t  a = sbox[v & 0xffu], b = sbox[v >> 8];
    uint16_t ta = (uint16_t)((xtime(a) << 8) | (uint8_t)(xtime(a) ^ a));
    uint16_t tb = (uint16_t)((xtime(b) << 8) | (uint8_t)(xtime(b) ^ b));

    return (uint16_t)(ta ^ (uint16_t)((tb >> 8) | (tb << 8)));
}

static uint16_t tk16(const uint8_t *p, uint8_t i)
{
    return (uint16_t)(p[i] | (p[i + 1u] << 8));
}

static uint16_t ror1(uint16_t v)
{
    return (uint16_t)((v >> 1) | (v << 15));
}

/* Phase 1 (TK, TA, TSC high 32 bits) and phase 2 (TSC low 16 bits) key
 * mixing: the RC4 key of one frame */
static void tkip_key(const uint8_t tk[16], const uint8_t ta[6], uint64_t tsc, uint8_t rc4key[16])
{
    uint32_t iv32 = (uint32_t)(tsc >> 16);
    uint16_t iv16 = (uint16_t)tsc, p[6];
    uint8_t  i, j;

    p[0] = (uint16_t)iv32;
    p[1] = (uint16_t)(iv32 >> 16);
    p[2] = tk16(ta, 0);
    p[3] = tk16(ta, 2);
    p[4] = tk16(ta, 4);
    for (i = 0; i < 8u; i++)
    {
        j = (uint8_t)(2u * (i & 1u));
        p[0] = (uint16_t)(p[0] + tkip_s(p[4] ^ tk16(tk, j)));
        p[1] = (uint16_t)(p[1] + tkip_s(p[0] ^ tk16(tk, (uint8_t)(4u + j))));
        p[2] = (uint16_t)(p[2] + tkip_s(p[1] ^ tk16(tk, (uint8_t)(8u + j))));
        p[3] = (uint16_t)(p[3] + tkip_s(p[2] ^ tk16(tk, (uint8_t)(12u + j))));
        p[4] = (uint16_t)(p[4] + tkip_s(p[3] ^ tk16(tk, j)) + i);
    }
    p[5] = (uint16_t)(p[4] + iv16);
    p[0] = (uint16_t)(p[0] + tkip_s(p[5] ^ tk16(tk, 0)));
    p[1] = (uint16_t)(p[1] + tkip_s(p[0] ^ tk16(tk, 2)));
    p[2] = (uint16_t)(p[2] + tkip_s(p[1] ^ tk16(tk, 4)));
    p[3] = (uint16_t)(p[3] + tkip_s(p[2] ^ tk16(tk, 6)));
    p[4] = (uint16_t)(p[4] + tkip_s(p[3] ^ tk16(tk, 8)));
    p[5] = (uint16_t)(p[5] + tkip_s(p[4] ^ tk16(tk, 10)));
    p[0] = (uint16_t)(p[0] + ror1(p[5] ^ tk16(tk, 12)));
    p[1] = (uint16_t)(p[1] + ror1(p[0] ^ tk16(tk, 14)));
    p[2] = (uint16_t)(p[2] + ror1(p[1]));
    p[3] = (uint16_t)(p[3] + ror1(p[2]));
    p[4] = (uint16_t)(p[4] + ror1(p[3]));
    p[5] = (uint16_t)(p[5] + ror1(p[4]));

    rc4key[0] = (uint8_t)(iv16 >> 8);
    rc4key[1] = (uint8_t)(((iv16 >> 8) | 0x20u) & 0x7fu);
    rc4key[2] = (uint8_t)iv16;
    rc4key[3] = (uint8_t)((p[5] ^ tk16(tk, 0)) >> 1);
    for (i = 0; i < 6u; i++)
    {
        rc4key[4u + 2u * i] = (uint8_t)p[i];
        rc4key[5u + 2u * i] = (uint8_t)(p[i] >> 8);
    }
}

static void rc4(const uint8_t key[16], uint8_t *data, uint16_t len)
{
    uint8_t  st[256], i = 0, j = 0, t;
    uint16_t k;

    for (k = 0; k < 256u; k++)
        st[k] = (uint8_t)k;
    for (k = 0; k < 256u; k++)
    {
        j = (uint8_t)(j + st[k] + key[k & 15u]);
        t = st[k]; st[k] = st[j]; st[j] = t;
    }
    for (j = 0, k = 0; k < len; k++)
    {
        i++;
        j = (uint8_t)(j + st[i]);
        t = st[i]; st[i] = st[j]; st[j] = t;
        data[k] ^= st[(uint8_t)(st[i] + st[j])];
    }
}

static uint32_t crc32(const uint8_t *p, uint16_t len)
{
    uint32_t c = 0xffffffffu;
    uint8_t  b;

    while (len--)
    {
        c ^= *p++;
        for (b = 0; b < 8u; b++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

uint8_t Tkip_Decrypt(const uint8_t key[24], const uint8_t *hdr, uint8_t hdr_len, uint64_t tsc,
                     uint8_t *data, uint16_t len)
{
    uint8_t  rc4key[16], ph[16], mic[8];
    uint16_t n;
    uint32_t icv;

    if (len < 12u)
        return 0;
    tkip_key(key, &hdr[10], tsc, rc4key);
    rc4(rc4key, data, len);
    n = (uint16_t)(len - 4u);
    icv = crc32(data, n);
    if (get_le32(&data[n]) != icv)
        return 0;
    memcpy(&ph[0], (hdr[1] & 0x01u) ? &hdr[16] : &hdr[4], 6);      /* DA: A3 if ToDS */
    memcpy(&ph[6], (hdr[1] & 0x02u) ? &hdr[16] : &hdr[10], 6);     /* SA: A3 if FromDS */
    ph[12] = (hdr_len >= 26u && (hdr[0] & 0x80u)) ? (uint8_t)(hdr[24] & 0x0fu) : 0u;
    ph[13] = ph[14] = ph[15] = 0;
    n = (uint16_t)(n - 8u);
    Michael(&key[16], ph, data, n, mic);
    return memcmp(mic, &data[n], 8) == 0;
}
