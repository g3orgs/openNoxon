#include "probe_tests.h"

#include "dhcp.h"
#include "journal.h"
#include "noxon_ui.h"
#include "pcm.h"
#include "radio_http.h"

static bool equal_bytes(const void *first, const void *second, size_t count)
{
    const uint8_t *a = first;
    const uint8_t *b = second;
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

bool probe_dhcp_test(void)
{
    enum { PACKET = 300, OPTION = 240, ADDRESS = 16, OFFER_TYPE = OPTION + 2 };
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 7};
    const uint32_t xid = UINT32_C(0x81234567);
    uint8_t discover[PACKET], offer[PACKET], request[PACKET];
    if (dhcp_initial(discover, sizeof(discover), xid, mac, 0) != PACKET ||
        discover[0] != 1 || discover[10] != 0x80 || discover[OFFER_TYPE] != DHCP_DISCOVER ||
        !equal_bytes(discover + 4, "\x81\x23\x45\x67", 4) ||
        !equal_bytes(discover + 28, mac, sizeof(mac))) {
        return false;
    }

    const uint8_t lease_ip[] = {192, 0, 2, 20};
    const uint8_t server[] = {192, 0, 2, 1};
    const uint8_t mask[] = {255, 255, 255, 0};
    const uint8_t dns[] = {192, 0, 2, 53};
    const uint8_t request_options[] = {50, 4, 192, 0, 2, 20, 54, 4, 192, 0, 2, 1};
    const uint8_t options[] = {
        53, 1, DHCP_OFFER,
        54, 4, 192, 0, 2, 1,
        1, 4, 255, 255, 255, 0,
        51, 4, 0, 0, 0x0e, 0x10,
        3, 4, 192, 0, 2, 1,
        6, 4, 192, 0, 2, 53,
        255,
    };
    for (size_t i = 0; i < OPTION; ++i) {
        offer[i] = discover[i];
    }
    offer[0] = 2;
    for (size_t i = 0; i < 4; ++i) {
        offer[ADDRESS + i] = lease_ip[i];
    }
    for (size_t i = 0; i < sizeof(options); ++i) {
        offer[OPTION + i] = options[i];
    }
    const size_t size = OPTION + sizeof(options);

    struct dhcp_lease lease;
    if (dhcp_reply(offer, size, xid, mac, 0, &lease) != DHCP_OFFER ||
        !equal_bytes(lease.address, lease_ip, 4) || !equal_bytes(lease.mask, mask, 4) ||
        !equal_bytes(lease.router, server, 4) || !equal_bytes(lease.dns, dns, 4) ||
        !equal_bytes(lease.server, server, 4) || lease.seconds != 3600 ||
        dhcp_initial(request, sizeof(request), xid, mac, &lease) != PACKET ||
        request[OFFER_TYPE] != DHCP_REQUEST ||
        !equal_bytes(request + OPTION + 3 + 9, request_options, sizeof(request_options))) {
        return false;
    }

    offer[OFFER_TYPE] = DHCP_ACK;
    return dhcp_reply(offer, size, xid + 1, mac, server, &lease) == 0 &&
        dhcp_reply(offer, size - 1, xid, mac, server, &lease) == 0 &&
        dhcp_reply(offer, size, xid, mac, server, &lease) == DHCP_ACK &&
        equal_bytes(lease.address, lease_ip, 4);
}

bool probe_settings_test(void)
{
    _Static_assert((int)NX_SETTINGS_BYTES == (int)NX_JOURNAL_PAYLOAD, "settings payload size");
    uint8_t a[NX_JOURNAL_SIZE], b[NX_JOURNAL_SIZE], record[NX_SETTINGS_BYTES], marker[4];
    uint32_t generation = 0;
    nx_init();
    const int before = nx_brightness();
    const int after = before == 70 ? 50 : 70;
    if (!nx_config_export(record, sizeof(record))) {
        return false;
    }
    nx_journal_prepare(a, 7, record);
    if (!nx_set_brightness(after) || !nx_config_export(record, sizeof(record))) {
        return false;
    }
    nx_journal_prepare(b, 8, record);

    for (size_t i = 0; i < sizeof(marker); ++i) {
        marker[i] = b[NX_JOURNAL_COMMIT + i];
        b[NX_JOURNAL_COMMIT + i] = 0xff;
    }
    if (nx_journal_select(a, b, &generation, record) != 0 || generation != 7 ||
        !nx_config_import(record, sizeof(record)) || nx_brightness() != before) {
        return false;
    }
    for (size_t i = 0; i < sizeof(marker); ++i) {
        b[NX_JOURNAL_COMMIT + i] = marker[i];
    }
    if (nx_journal_select(a, b, &generation, record) != 1 || generation != 8 ||
        !nx_config_import(record, sizeof(record)) || nx_brightness() != after) {
        return false;
    }
    b[40] ^= 1;
    return nx_journal_select(a, b, &generation, record) == 0 && generation == 7;
}

bool probe_http_test(void)
{
    struct radio_http http;
    size_t used = 0;
    const char redirect_head[] = "HTTP/1.0 302 Found\r\nLoca";
    const char redirect_end[] = "tion: http://example.test/stream?quality=192\r\n\r\n";
    const char location[] = "http://example.test/stream?quality=192";
    radio_http_init(&http);
    if (radio_http_feed(&http, redirect_head, sizeof(redirect_head) - 1, &used) != RADIO_HTTP_MORE ||
        used != sizeof(redirect_head) - 1 ||
        radio_http_feed(&http, redirect_end, sizeof(redirect_end) - 1, &used) != RADIO_HTTP_REDIRECT ||
        used != sizeof(redirect_end) - 1 || http.status != 302 ||
        !equal_bytes(http.location, location, sizeof(location))) {
        return false;
    }

    const char reply[] = "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n" "\xff\xfb\x00\x17";
    const size_t body = sizeof(reply) - 1 - 4;
    radio_http_init(&http);
    if (radio_http_feed(&http, reply, sizeof(reply) - 1, &used) != RADIO_HTTP_AUDIO ||
        used != body || http.status != 200 ||
        !equal_bytes(reply + used, "\xff\xfb\x00\x17", 4)) {
        return false;
    }

    radio_http_init(&http);
    return radio_http_feed(&http, reply, 11, &used) == RADIO_HTTP_MORE &&
        radio_http_eof(&http) == RADIO_HTTP_ERROR && http.error == RADIO_HTTP_TRUNCATED;
}

bool probe_pcm_test(void)
{
    static struct nx_pcm pcm;
    const int16_t input[2] = {10000, -10000};
    int16_t out[4];
    nx_pcm_init(&pcm);
    uint32_t playback = nx_pcm_begin(&pcm, 44100, NX_PCM_BITS, NX_PCM_CHANNELS);
    if (!playback || !nx_pcm_set_volume(&pcm, -20, 0) ||
        nx_pcm_write(&pcm, playback, input, 1) != 1 ||
        nx_pcm_render(&pcm, playback, out, 2) != 1 ||
        out[0] != 1000 || out[1] != -1000 || out[2] != 0 || out[3] != 0 ||
        pcm.underrun_frames != 1) {
        return false;
    }
    nx_pcm_stop(&pcm);
    return nx_pcm_write(&pcm, playback, input, 1) == 0 &&
        nx_pcm_render(&pcm, playback, out, 2) == 0 &&
        out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0;
}
