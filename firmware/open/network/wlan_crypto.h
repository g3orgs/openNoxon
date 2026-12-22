#ifndef OPENNOXON_WLAN_CRYPTO_H
#define OPENNOXON_WLAN_CRYPTO_H

/* Internal WPA2-PSK/CCMP-128 operations. The board and transport use
 * wlan_wpa2.h and never need expanded keys or plaintext key material. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void nx_rsn_clear(void *dst, size_t length);
bool nx_rsn_equal(const uint8_t *a, const uint8_t *b, size_t length);
bool nx_rsn_pmk(uint8_t pmk[32], const char *ssid, const char *psk);
void nx_rsn_ptk(uint8_t ptk[48], const uint8_t pmk[32],
                const uint8_t sta[6], const uint8_t ap[6],
                const uint8_t snonce[32], const uint8_t anonce[32]);
void nx_rsn_mic(uint8_t mic[16], const uint8_t kck[16], const uint8_t *eapol, size_t len);
bool nx_rsn_unwrap(uint8_t *plain, const uint8_t kek[16], const uint8_t *wrapped, size_t len);
bool nx_rsn_ccm(bool encrypt, const uint8_t key[16], const uint8_t nonce[13],
                const uint8_t *aad, size_t aad_len, uint8_t *data, size_t len, uint8_t tag[8]);

#endif
