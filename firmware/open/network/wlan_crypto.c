#include "wlan_crypto.h"
#include "wlan_wpa2.h"
#include <bearssl.h>
#include <string.h>

static void (*service_hook)(void);

void nx_wpa2_set_service(void (*service)(void))
{
    service_hook = service;
}

static void service(void)
{
    if (service_hook) service_hook();
}

void nx_rsn_clear(void *dst, size_t length)
{
    volatile uint8_t *bytes = dst;
    while (length--) *bytes++ = 0;
}

bool nx_rsn_equal(const uint8_t *a, const uint8_t *b, size_t length)
{
    unsigned diff = 0;
    for (size_t i = 0; i < length; ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}

bool nx_wpa2_nonce_step(const uint8_t seed[32], uint8_t snonce[32], uint8_t next_seed[32])
{
    static const uint8_t zero[32] = {0};
    static const char *const labels[] = {"openNoxon WPA2 SNonce v1", "openNoxon WPA2 next seed v1"};
    if (!seed || !snonce || !next_seed || seed == snonce || seed == next_seed ||
        snonce == next_seed || nx_rsn_equal(seed, zero, 32)) return false;
    br_hmac_key_context key;
    br_hmac_context ctx;
    br_hmac_key_init(&key, &br_sha256_vtable, seed, 32);
    for (unsigned i = 0; i < 2; ++i) {
        br_hmac_init(&ctx, &key, 32);
        br_hmac_update(&ctx, labels[i], strlen(labels[i]));
        br_hmac_out(&ctx, i == 0 ? snonce : next_seed);
    }
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&key, sizeof key);
    return true;
}

bool nx_wpa2_browser_nonce(const uint8_t seed[32], uint32_t attempt, uint32_t tick,
                           uint8_t snonce[32], uint8_t next_seed[32])
{
    static const char label[] = "openNoxon WPA2 browser attempt v1";
    static const uint8_t zero[32] = {0};
    uint8_t input[8], mixed[32];
    if (!seed || !attempt || nx_rsn_equal(seed, zero, 32)) return false;
    for (unsigned i = 0; i < 4; ++i) {
        input[i] = (uint8_t)(attempt >> (i * 8));
        input[i + 4] = (uint8_t)(tick >> (i * 8));
    }
    br_hmac_key_context key;
    br_hmac_context ctx;
    br_hmac_key_init(&key, &br_sha256_vtable, seed, 32);
    br_hmac_init(&ctx, &key, sizeof mixed);
    br_hmac_update(&ctx, label, sizeof label - 1);
    br_hmac_update(&ctx, input, sizeof input);
    br_hmac_out(&ctx, mixed);
    bool ok = nx_wpa2_nonce_step(mixed, snonce, next_seed);
    nx_rsn_clear(mixed, sizeof mixed);
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&key, sizeof key);
    return ok;
}

static int hex(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool nx_rsn_pmk(uint8_t pmk[32], const char *ssid, const char *psk)
{
    size_t s = strlen(ssid), p = strlen(psk);
    if (!s || s > 32 || p < 8 || p > 64) return false;
    if (p == 64) {
        for (unsigned i = 0; i < 32; ++i) {
            int a = hex(psk[i * 2]), b = hex(psk[i * 2 + 1]);
            if (a < 0 || b < 0) {
                nx_rsn_clear(pmk, 32);
                return false;
            }
            pmk[i] = (uint8_t)(a * 16 + b);
        }
        return true;
    }
    for (size_t i = 0; i < p; ++i)
        if (psk[i] < 32 || psk[i] > 126) return false;

    /* RSN passphrase mapping, PBKDF2-HMAC-SHA1 with the SSID as salt. */
    br_hmac_key_context key;
    br_hmac_context ctx;
    uint8_t u[20], count[4] = {0};
    br_hmac_key_init(&key, &br_sha1_vtable, psk, p);
    memset(pmk, 0, 32);
    for (unsigned block = 0; block != 2; ++block) {
        count[3] = (uint8_t)(block + 1);
        for (unsigned round = 0; round < 4096; ++round) {
            if (!(round & 1)) service();
            br_hmac_init(&ctx, &key, sizeof u);
            if (!round) {
                br_hmac_update(&ctx, ssid, s);
                br_hmac_update(&ctx, count, sizeof count);
            } else {
                br_hmac_update(&ctx, u, sizeof u);
            }
            br_hmac_out(&ctx, u);
            for (unsigned j = 0; j < (block ? 12u : 20u); ++j)
                pmk[20 * block + j] ^= u[j];
        }
    }
    nx_rsn_clear(u, sizeof u);
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&key, sizeof key);
    return true;
}

static void ordered(br_hmac_context *ctx, const uint8_t *a, const uint8_t *b, size_t n)
{
    bool first = memcmp(a, b, n) < 0;
    br_hmac_update(ctx, first ? a : b, n);
    br_hmac_update(ctx, first ? b : a, n);
}

/* RSN PRF-384. Include the label's terminating zero in the HMAC input. */
void nx_rsn_ptk(uint8_t ptk[48], const uint8_t pmk[32],
                const uint8_t sta[6], const uint8_t ap[6],
                const uint8_t snonce[32], const uint8_t anonce[32])
{
    static const char label[] = "Pairwise key expansion";
    br_hmac_key_context key;
    br_hmac_context ctx;
    br_hmac_key_init(&key, &br_sha1_vtable, pmk, 32);
    for (uint8_t i = 0; i < 3; ++i) {
        service();
        br_hmac_init(&ctx, &key, i == 2 ? 8 : 20);
        br_hmac_update(&ctx, label, sizeof label);
        ordered(&ctx, sta, ap, 6);
        ordered(&ctx, snonce, anonce, 32);
        br_hmac_update(&ctx, &i, 1);
        br_hmac_out(&ctx, ptk + 20 * i);
    }
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&key, sizeof key);
}

/* EAPOL-Key descriptor version 2. Authenticate the complete EAPOL frame
 * with the 16-byte Key MIC replaced by zero, without mutating RX memory. */
void nx_rsn_mic(uint8_t mic[16], const uint8_t kck[16], const uint8_t *eapol, size_t len)
{
    static const uint8_t zero[16] = {0};
    br_hmac_key_context key;
    br_hmac_context ctx;
    br_hmac_key_init(&key, &br_sha1_vtable, kck, 16);
    service();
    br_hmac_init(&ctx, &key, 16);
    br_hmac_update(&ctx, eapol, 81);
    br_hmac_update(&ctx, zero, 16);
    for (size_t i = 97; i < len; i += 128) {
        service();
        br_hmac_update(&ctx, eapol + i, len - i < 128 ? len - i : 128);
    }
    service();
    br_hmac_out(&ctx, mic);
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&key, sizeof key);
}

/* RFC 3394, sections 2.2.2 and 2.2.3.1. CBC of one block with a fresh
 * zero IV is the raw AES-128 inverse permutation. */
bool nx_rsn_unwrap(uint8_t *plain, const uint8_t kek[16], const uint8_t *wrapped, size_t len)
{
    static const uint8_t expected[8] = {0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6};
    if (len < 24 || len > 512 || (len & 7)) return false;
    br_aes_ct_cbcdec_keys aes;
    uint8_t block[16];
    br_aes_ct_cbcdec_init(&aes, kek, 16);
    memcpy(block, wrapped, 8);
    memcpy(plain, wrapped + 8, len - 8);
    for (unsigned round = 6; round-- > 0;) {
        unsigned n = (unsigned)(len / 8) - 1;
        for (unsigned i = n; i != 0; --i) {
            service();
            unsigned counter = round * n + i;
            uint8_t iv[16] = {0};
            block[6] ^= (uint8_t)(counter >> 8);
            block[7] ^= (uint8_t)counter;
            memcpy(block + 8, plain + (i - 1) * 8, 8);
            br_aes_ct_cbcdec_run(&aes, iv, block, sizeof block);
            memcpy(plain + (i - 1) * 8, block + 8, 8);
        }
    }
    bool valid = nx_rsn_equal(block, expected, 8);
    if (!valid) nx_rsn_clear(plain, len - 8);
    nx_rsn_clear(block, sizeof block);
    nx_rsn_clear(&aes, sizeof aes);
    return valid;
}

/* CCMP-128 uses CCM with a 13-octet nonce and an 8-octet tag. */
bool nx_rsn_ccm(bool encrypt, const uint8_t key[16], const uint8_t nonce[13],
                const uint8_t *aad, size_t aad_len, uint8_t *data, size_t len, uint8_t tag[8])
{
    br_aes_ct_ctrcbc_keys aes;
    br_ccm_context ctx;
    service();
    br_aes_ct_ctrcbc_init(&aes, key, 16);
    br_ccm_init(&ctx, &aes.vtable);
    bool ok = br_ccm_reset(&ctx, nonce, 13, aad_len, len, 8) != 0;
    if (ok) {
        service();
        br_ccm_aad_inject(&ctx, aad, aad_len);
        br_ccm_flip(&ctx);
        /* Bound the time between polls on the ARM926 without finalizing
         * partial tags. BearSSL keeps the counter and MAC across runs. */
        enum { SLICE = 128 };
        for (size_t i = 0; i < len; i += SLICE) {
            service();
            br_ccm_run(&ctx, encrypt, data + i, len - i < SLICE ? len - i : SLICE);
        }
        service();
        if (encrypt) br_ccm_get_tag(&ctx, tag);
        else ok = br_ccm_check_tag(&ctx, tag) != 0;
    }
    if (!ok) nx_rsn_clear(data, len);
    nx_rsn_clear(&ctx, sizeof ctx);
    nx_rsn_clear(&aes, sizeof aes);
    return ok;
}
