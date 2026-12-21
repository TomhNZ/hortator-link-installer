/* SPDX-License-Identifier: GPL-3.0-only OR MPL-2.0 */
/* Copyright (C) 2026 Henri David */
/* fm1-base wifi/wifi_crypto.c 290bd39, the parts the firmware leaves out (the host and MODE AP only): the PMK at once,
 * the AES encrypt and the key wrap. For tests/net/air.h, the access point. */
void wc_pmk(const char *pass, const uint8_t *ssid, uint32_t ssid_n, uint8_t pmk[32])
{
    uint8_t u[20], t[20], salt[32 + 4];
    uint32_t pn = 0, blk, i, j;
    while (pass[pn])
        pn++;
    for (i = 0; i < ssid_n && i < 32u; i++)
        salt[i] = ssid[i];
    for (blk = 1; blk <= 2u; blk++) {
        salt[i] = 0, salt[i + 1] = 0, salt[i + 2] = 0, salt[i + 3] = (uint8_t)blk;
        wc_hmac_sha1((const uint8_t *)pass, pn, salt, i + 4u, u);
        for (j = 0; j < 20u; j++)
            t[j] = u[j];
        for (j = 1; j < 4096u; j++) {
            uint32_t k;
            wc_hmac_sha1((const uint8_t *)pass, pn, u, 20, u);
            for (k = 0; k < 20u; k++)
                t[k] ^= u[k];
        }
        for (j = 0; j < 20u && (blk - 1u) * 20u + j < 32u; j++)
            pmk[(blk - 1u) * 20u + j] = t[j];
    }
}
void wc_aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    uint8_t rk[176], s[16], t[16];
    uint32_t r, i, c;
    expand(key, rk);
    for (i = 0; i < 16u; i++)
        s[i] = in[i] ^ rk[i];
    for (r = 1; r <= 10u; r++) {
        for (i = 0; i < 16u; i++)                  /* SubBytes + ShiftRows (column-major state) */
            t[i] = SBOX[s[(i + 4u * (i % 4u)) % 16u]];
        if (r < 10u)
            for (c = 0; c < 4u; c++) {             /* MixColumns */
                uint8_t *p = t + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
                p[0] = (uint8_t)(xt(a0) ^ xt(a1) ^ a1 ^ a2 ^ a3);
                p[1] = (uint8_t)(a0 ^ xt(a1) ^ xt(a2) ^ a2 ^ a3);
                p[2] = (uint8_t)(a0 ^ a1 ^ xt(a2) ^ xt(a3) ^ a3);
                p[3] = (uint8_t)(xt(a0) ^ a0 ^ a1 ^ a2 ^ xt(a3));
            }
        for (i = 0; i < 16u; i++)
            s[i] = t[i] ^ rk[16u * r + i];
    }
    for (i = 0; i < 16u; i++)
        out[i] = s[i];
}
/* RFC 3394 wrap: in n bytes (a multiple of 8, >= 16), out n + 8 bytes (the authenticator's group key, M3) */
void wc_aes_wrap(const uint8_t kek[16], const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint8_t a[8], b[16];
    uint32_t blocks = n / 8u, i, j, k;
    for (i = 0; i < 8u; i++)
        a[i] = 0xA6u;
    for (i = 0; i < blocks * 8u; i++)
        out[8 + i] = in[i];
    for (j = 0; j < 6u; j++)
        for (i = 1; i <= blocks; i++) {
            uint32_t t = blocks * j + i;
            for (k = 0; k < 8u; k++)
                b[k] = a[k];
            for (k = 0; k < 8u; k++)
                b[8 + k] = out[8u * i + k];
            wc_aes128_encrypt(kek, b, b);
            for (k = 0; k < 8u; k++)
                a[k] = b[k];
            a[7] ^= (uint8_t)t, a[6] ^= (uint8_t)(t >> 8), a[5] ^= (uint8_t)(t >> 16), a[4] ^= (uint8_t)(t >> 24);
            for (k = 0; k < 8u; k++)
                out[8u * i + k] = b[8 + k];
        }
    for (i = 0; i < 8u; i++)
        out[i] = a[i];
}
