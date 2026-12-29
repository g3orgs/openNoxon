/* Host-only scheduler model. Keep the real WPA2 engine; the board has two
 * synthetic APs, one TX slot and a single buffered RX frame. No sockets. */
#include "board.h"
#include "board_wlan.h"
#include "wlan_link.h"
#include "../ui/noxon_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Same deterministic IEEE/password BSS as network/test_wlan_wpa2.c. */
static const char pmk[] = "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e";
static const uint8_t ap[6] = {2,0,0,0,0,1};
static const uint8_t alternate[6] = {2,0,0,0,0,3};
static const uint8_t *selected = ap;
static uint8_t mac[6] = {2,0,0,0,0,2};
static uint8_t nonce[32], rx[NX_WPA2_FRAME], tx[NX_WPA2_FRAME];
static const uint8_t arp[42] = {255,255,255,255,255,255, 2,0,0,0,0,2, 8,6};
static size_t rx_len, tx_len;
static uint32_t now;
static uint16_t air_sequence;
static unsigned starts, stops, queued, delivered;
static unsigned drop_count;
static bool active, pending, blocked, io_error, second_visible;
static unsigned alternate_channel = 6, search_channels[2], search_count;
static bool search_error, scan_error;
static enum { BUSY, ACK, NO_ACK } completion;

static size_t decode(uint8_t *dst, const char *hex)
{
    size_t n = 0;
    for (; *hex; hex += 2) {
        unsigned value;
        assert(hex[1] && sscanf(hex, "%2x", &value) == 1);
        dst[n++] = (uint8_t)value;
    }
    return n;
}

uint32_t nx_board_millis(void *context) { (void)context; return now; }
void nx_board_service(void) {}
void nx_board_log(const char *text) { (void)text; }

static size_t beacon(const uint8_t bssid[6], unsigned channel)
{
    size_t len = decode(rx, "80000000ffffffffffff0200000000010200000000010000000000000000000064003104"
                            "000449454545010482848b9603010630140100000fac040100000fac040100000fac020000");
    memcpy(rx + 10, bssid, 6);
    memcpy(rx + 16, bssid, 6);
    rx[50] = (uint8_t)channel; /* DS Parameter Set channel. */
    return len;
}

bool nx_board_wlan_find(bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context)
{
    assert(!active);
    size_t len = beacon(ap, 6);
    if (accept(context, rx, len, 6)) return true;
    assert(!accept(context, rx, len, 6)); /* a second beacon from the same AP */
    rx[15] = rx[21] = alternate[5];
    assert(!accept(context, rx, len - 22, 6)); /* no RSN */
    rx[38] = 'Z';
    assert(!accept(context, rx, len, 6)); /* wrong SSID */
    rx[38] = 'I';
    return second_visible && accept(context, rx, len, 6);
}

bool nx_board_wlan_visit_access_points(void (*visit)(void *, const uint8_t *, size_t, unsigned),
                                       void *context)
{
    assert(!active);
    size_t len = beacon(ap, 6);
    visit(context, rx, len, 6);
    visit(context, rx, len, 6);
    len = beacon(alternate, alternate_channel);
    visit(context, rx, len - 22, alternate_channel); /* no RSN */
    rx[38] = 'Z';
    visit(context, rx, len, alternate_channel); /* wrong SSID */
    rx[38] = 'I';
    visit(context, rx, len, alternate_channel);
    return !scan_error;
}

enum nx_board_wlan_find_result nx_board_wlan_find_on_channel(
    unsigned channel, bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context)
{
    assert(!active && search_count < sizeof search_channels / sizeof search_channels[0]);
    search_channels[search_count++] = channel;
    if (search_error) return NX_BOARD_WLAN_FIND_ERROR;
    if ((!channel || channel == 6) && accept(context, rx, beacon(ap, 6), 6))
        return NX_BOARD_WLAN_FOUND;
    if ((!channel || channel == alternate_channel) &&
        accept(context, rx, beacon(alternate, alternate_channel), alternate_channel))
        return NX_BOARD_WLAN_FOUND;
    return NX_BOARD_WLAN_NOT_FOUND;
}

bool nx_board_wlan_link_start(unsigned channel, const uint8_t bssid[6], uint8_t station[6])
{
    assert(!active && channel == 6 && !memcmp(bssid, selected, 6));
    memcpy(station, mac, 6);
    ++starts;
    active = true;
    return true;
}

void nx_board_wlan_link_stop(void)
{
    assert(active);
    ++stops;
    active = pending = blocked = io_error = false;
    tx_len = rx_len = 0;
    completion = BUSY;
}

enum nx_d11_tx_result nx_board_wlan_link_send(const uint8_t *mpdu, size_t length)
{
    assert(active && !pending && length >= 24 && length <= sizeof tx);
    assert(!memcmp(mpdu + 4, selected, 6) && !memcmp(mpdu + 10, mac, 6));
    if (blocked) return NX_D11_TX_BUSY;
    if (!(mpdu[1] & 8)) air_sequence = (air_sequence + 1u) & 0xfff;
    memcpy(tx, mpdu, length);
    tx_len = length;
    ++queued;
    pending = true;
    return NX_D11_TX_QUEUED;
}

enum nx_d11_tx_result nx_board_wlan_link_tx_poll(struct nx_d11_tx_status *status)
{
    assert(active && pending);
    if (completion == BUSY) return NX_D11_TX_BUSY;
    *status = (struct nx_d11_tx_status){.acked = completion == ACK, .sequence = air_sequence};
    completion = BUSY;
    pending = false;
    return NX_D11_TX_COMPLETE;
}

enum nx_d11_pio_result nx_board_wlan_link_receive(struct nx_d11_pio_frame *frame)
{
    assert(active);
    if (io_error) return NX_D11_PIO_IO_ERROR;
    if (drop_count) {
        --drop_count;
        return NX_D11_PIO_DROPPED;
    }
    if (!rx_len) return NX_D11_PIO_IDLE;
    *frame = (struct nx_d11_pio_frame){.mpdu = rx, .length = rx_len, .channel = 6};
    rx_len = 0;
    return NX_D11_PIO_FRAME;
}

static void ethernet(const uint8_t *frame, size_t size)
{
    assert(nx_wlan_link_address() && size == 50 && !memcmp(frame, mac, 6));
    assert(frame[12] == 8 && frame[13] == 0 && !memcmp(frame + 42, "LABTEST1", 8));
    ++delivered;
}

static void gated(void)
{
    assert(!nx_wlan_link_address());
    assert(!nx_wlan_link_transmit(arp, sizeof arp));
}

static void wait_step(void)
{
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_PENDING);
    gated();
}

static void fail_step(void)
{
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_ERROR);
    gated();
    assert(!active && !pending && starts == stops);
    nx_wlan_link_close();
    assert(starts == stops);
}

static void start(void)
{
    struct nx_wpa2_ap first;
    assert(nx_wlan_link_find("IEEE", NULL, &first));
    assert(nx_wlan_link_open(&first, pmk, nonce));
    gated();
    wait_step();
    assert(pending && tx_len == 30 && tx[0] == 0xb0);
}

static void handshake(void)
{
    start();
    rx_len = decode(rx, "b00000000200000000020200000000010200000000010000000002000000");
    wait_step();
    assert(rx_len && tx[0] == 0xb0); /* no second packet while TX is busy */
    completion = ACK;
    wait_step();
    assert(!rx_len && pending && tx[0] == 0);
    rx_len = decode(rx, "1000000002000000000202000000000102000000000100003104000001c0");
    completion = ACK;
    wait_step();
    assert(!pending);
    rx_len = decode(rx, "080200000200000000020200000000010200000000010000aaaa03000000888e"
                        "0203005f02008a00100000000000000001a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
                        "b0b1b2b3b4b5b6b7b8b9babbbcbdbebf");
    memset(rx + rx_len, 0, 50);
    rx_len += 50;
    wait_step();
    assert(pending && tx_len == 153 && tx[37] == 1 && tx[38] == 10); /* M2 */
    rx_len = decode(rx, "080200000200000000020200000000010200000000010000aaaa03000000888e"
                        "020300970213ca00100000000000000002a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"
                        "b0b1b2b3b4b5b6b7b8b9babbbcbdbebf00000000000000000000000000000000"
                        "06000000000000000000000000000000ab2761bd34ff164ff982a8408ccf6464"
                        "00388dfd394eb615068d2ba05ae5530f43bfc9c20b77480e17ce410996b861460e"
                        "2d1e61eb718ccde1ef30d35feb546f6ef5de9b5e09da4b91d1");
    completion = ACK;
    blocked = true;
    unsigned before = queued;
    wait_step(); /* M3 verified, radio does not yet accept M4 */
    assert(!pending && !rx_len && queued == before);
    now += 50;
    blocked = false;
    wait_step();
    assert(pending && tx_len == 131 && tx[37] == 3 && tx[38] == 10); /* M4 */
}

static void connected(void)
{
    handshake();
    uint8_t retry[131];
    memcpy(retry, tx, sizeof retry);
    retry[1] |= 8;
    unsigned before = queued, received = delivered;
    rx_len = decode(rx, "0842000002000000000202000000000102000000000300000100002000000000"
                        "ead0ea07159eaaf3da4ca81f34e14befe0f6e7f9412fd42dae4512c13c5196a700"
                        "c3099ccbc6b97b5b1262cea77d722f4dadc370");
    wait_step();
    assert(rx_len && delivered == received && queued == before);
    completion = NO_ACK;
    wait_step();
    assert(rx_len && delivered == received && queued == before + 1);
    assert(tx_len == sizeof retry && !memcmp(tx, retry, sizeof retry));
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    assert(!memcmp(nx_wlan_link_address(), mac, 6) && delivered == received + 1);
    assert(nx_wlan_link_transmit(arp, sizeof arp) && tx[1] == 0x41);
    assert(nx_wlan_link_transmit(arp, sizeof arp)); /* wait behind the active TX */
    now += 349;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && pending);
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    struct nx_wlan_link_stats stats = nx_wlan_link_stats();
    assert(stats.complete == 1 && stats.acked == 1 && stats.max_completed_ms == 349);
    assert(stats.first_sequence == stats.last_sequence && !stats.sequence_errors);
    assert(pending && stats.queued == 2 && stats.deferred == 1 && stats.peak == 1);
    assert(stats.max_poll_ms == 349);
    assert(nx_wlan_link_transmit(arp, sizeof arp)); /* cancelled on deauth */
    rx_len = decode(rx, "c000000002000000000202000000000102000000000100000300");
    fail_step();
}

static void open_link(void)
{
    handshake();
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    assert(!pending && !nx_wlan_link_stats().queued);
}

static void check_manual_selection(void)
{
    struct nx_wlan_access_point choices[3] = {0}, current;
    struct nx_wpa2_ap candidate;
    assert(!nx_wlan_link_current_ap(&current));
    assert(nx_wlan_link_scan_aps("IEEE", choices, 3) == 2);
    assert(!memcmp(choices[0].bssid, ap, 6) && choices[0].channel == 6 && !choices[0].current);
    assert(!memcmp(choices[1].bssid, alternate, 6) && choices[1].channel == 6 && !choices[1].current);
    assert(nx_wlan_link_scan_aps("IEEE", choices, 1) == 1);
    assert(!nx_wlan_link_scan_aps("Other", choices, 3));

    search_count = 0;
    assert(nx_wlan_link_find_ap("IEEE", &choices[1], &candidate));
    assert(search_count == 1 && search_channels[0] == 6);
    assert(!memcmp(candidate.bssid, alternate, 6) && candidate.channel == 6);

    alternate_channel = 11;
    search_count = 0;
    assert(nx_wlan_link_find_ap("IEEE", &choices[1], &candidate));
    assert(search_count == 2 && search_channels[0] == 6 && search_channels[1] == 0);
    assert(!memcmp(candidate.bssid, alternate, 6) && candidate.channel == 11);
    alternate_channel = 6;

    search_count = 0;
    search_error = true;
    assert(!nx_wlan_link_find_ap("IEEE", &choices[1], &candidate));
    assert(search_count == 1 && !candidate.channel);
    search_error = false;

    search_count = 0;
    struct nx_wlan_access_point missing = {.bssid = {2, 0, 0, 0, 0, 0xfe}, .channel = 6};
    assert(!nx_wlan_link_find_ap("IEEE", &missing, &candidate));
    assert(search_count == 2 && !candidate.channel);

    scan_error = true;
    assert(!nx_wlan_link_scan_aps("IEEE", choices, 3));
    assert(!choices[0].channel && !choices[1].channel);
    scan_error = false;

    open_link();
    assert(nx_wlan_link_current_ap(&current));
    assert(current.current && current.channel == 6 && !memcmp(current.bssid, ap, 6));
    assert(!nx_wlan_link_scan_aps("IEEE", choices, 3));
    assert(!nx_wlan_link_find_ap("IEEE", &current, &candidate));
    assert(nx_wlan_link_current_ap(&current));
    nx_wlan_link_close();
    assert(!nx_wlan_link_current_ap(&current));
}

static void check_queue(void)
{
    open_link();
    uint8_t input[1515] = {0};
    memcpy(input, arp, sizeof arp);
    assert(!nx_wlan_link_transmit(NULL, sizeof arp));
    assert(!nx_wlan_link_transmit(input, 13));
    assert(!nx_wlan_link_transmit(input, sizeof input));
    for (unsigned i = 1; i <= 5; ++i) {
        input[5] = (uint8_t)i;
        assert(nx_wlan_link_transmit(input, i == 2 ? 1514 : sizeof arp));
    }
    assert(!nx_wlan_link_transmit(input, sizeof arp));
    assert(pending && tx[21] == 1 && tx[24] == 1);
    struct nx_wlan_link_stats stats = nx_wlan_link_stats();
    assert(stats.queued == 1 && stats.deferred == 4 && stats.full == 1 && stats.peak == 4);
    for (unsigned i = 2; i <= 9; ++i) {
        completion = ACK;
        assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
        assert(pending && tx[21] == i && tx[24] == i);
        assert(tx_len == (i == 2 ? 1548 : 76));
        if (i <= 5) {
            input[5] = (uint8_t)(i + 4);
            assert(nx_wlan_link_transmit(input, sizeof arp));
        }
    }
    input[11] ^= 1;
    assert(!nx_wlan_link_transmit(input, sizeof arp));
    input[11] ^= 1;
    input[13] = 1;
    assert(!nx_wlan_link_transmit(input, sizeof arp));
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    stats = nx_wlan_link_stats();
    assert(!pending && stats.queued == 9 && stats.complete == 9 && stats.acked == 9);
    assert(stats.deferred == 8 && stats.full == 1 && !stats.sequence_errors);
    nx_wlan_link_close();
}

static void check_key_priority(void)
{
    open_link();
    /* A group-key response must overtake queued Ethernet. A data PN that
     * was prepared before a busy result cannot be reused after the rekey. */
    blocked = true;
    assert(nx_wlan_link_transmit(arp, sizeof arp) && !pending);
    rx_len = decode(rx, "0842000002000000000202000000000102000000000100000200002000000000e451c8189524bc0f276d4fc967"
                        "c881a31e3610cd25fef6bea19e7dba48bc840708c0cf3fcd936c3d79663f8e794293231e1df863f3bea5496e44"
                        "52927f823518939142e5b58c2216d480b8d00548f9954eeb8b310ea604db49370f9ed40e05f0a45ae07e7cea40"
                        "c3dfe209bba0da554b2d5472cc6e32dede8ea5516a641407a02381fd5715d5738206ddaff18aa58e3061aa7f");
    blocked = false;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    assert(pending && tx[21] == 1 && tx[24] == 2 && !nx_wlan_link_stats().queued);
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    assert(pending && tx[21] == 0xff && tx[24] == 3 && nx_wlan_link_stats().queued == 1);
    nx_wlan_link_close();
}

static void burst_reply(const uint8_t *frame, size_t size)
{
    ethernet(frame, size);
    assert(!pending && nx_wlan_link_transmit(arp, sizeof arp));
    completion = ACK; /* D11 has finished by the time the next MPDU arrives. */
    if (tx[24] == 1)
        rx_len = decode(rx, "88420000020000000002020000000001020000000003000003000100002000000000935d18c40f4b58b161e3d9"
                            "e70347b9de2df2bc066c2986be5918ab5745daadb2dc0ca82442e082d221f135990f8abfa031885ec1");
}

static void check_burst(void)
{
    open_link();
    drop_count = 3;
    rx_len = decode(rx, "0842000002000000000202000000000102000000000300000100002000000000"
                        "ead0ea07159eaaf3da4ca81f34e14befe0f6e7f9412fd42dae4512c13c5196a700"
                        "c3099ccbc6b97b5b1262cea77d722f4dadc370");
    assert(nx_wlan_link_step(burst_reply, NX_WLAN_RX_LIMITED) == NX_WLAN_LINK_UP);
    assert(drop_count == 1 && rx_len && nx_wlan_link_stats().rx_limit == 1);
    assert(nx_wlan_link_step(burst_reply, NX_WLAN_RX_DEFERRED) == NX_WLAN_LINK_UP);
    assert(drop_count == 1 && rx_len && nx_wlan_link_stats().rx_limit == 1);
    assert(nx_wlan_link_step(burst_reply, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    struct nx_wlan_link_stats stats = nx_wlan_link_stats();
    assert(stats.rx_limit == 1 && stats.queued == 2 && stats.acked == 1 && !stats.deferred);
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && !pending);
    nx_wlan_link_close();
}

static void check_queued_timeout(void)
{
    now = UINT32_MAX - 200;
    open_link();
    blocked = true;
    assert(nx_wlan_link_transmit(arp, sizeof arp) && !pending);
    now += 349;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && !pending);
    ++now;
    fail_step();
    assert(nx_wlan_link_stats().timeout == 1 && nx_wlan_link_stats().max_poll_ms == 349);
    open_link(); /* no frame or PN from the failed attempt survives */
    assert(nx_wlan_link_transmit(arp, sizeof arp) && pending && tx[24] == 1);
    nx_wlan_link_close();
}

static void check_late_data_status(void)
{
    now = UINT32_MAX - 240;
    open_link();
    assert(nx_wlan_link_transmit(arp, sizeof arp) && pending);
    unsigned sent = queued;
    now += 350;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && pending);
    assert(nx_wlan_link_transmit(arp, sizeof arp));
    now += 248;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && queued == sent);
    assert(!nx_wlan_link_stats().late_complete);
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    struct nx_wlan_link_stats stats = nx_wlan_link_stats();
    assert(stats.late_complete == 1 && stats.max_completed_ms == 598);
    assert(!stats.timeout && stats.acked == 1 && stats.complete == 1);
    assert(queued == sent + 1 && pending);
    now += 999;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP && pending);
    ++now;
    fail_step();
    stats = nx_wlan_link_stats();
    assert(stats.timeout == 1 && stats.late_complete == 1 && stats.queued == 2);
}

static void check_sequences(void)
{
    handshake();
    air_sequence = 0xffe;
    completion = ACK;
    assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
    for (unsigned i = 0; i < 4; ++i) {
        assert(nx_wlan_link_transmit(arp, sizeof arp));
        if (i == 2) air_sequence = 0; /* duplicate after legitimate 4095 -> 0 */
        completion = ACK;
        assert(nx_wlan_link_step(ethernet, NX_WLAN_RX_NORMAL) == NX_WLAN_LINK_UP);
        struct nx_wlan_link_stats stats = nx_wlan_link_stats();
        assert(stats.first_sequence == 0xfff && stats.last_sequence == air_sequence);
        assert(stats.sequence_errors == (i >= 2));
    }
    nx_wlan_link_close();
}

static void timeout_and_recovery(void)
{
    struct nx_wpa2_ap first;
    assert(!nx_wlan_link_find("Other", NULL, &first));
    assert(nx_wlan_link_find("IEEE", NULL, &first));
    assert(!nx_wlan_link_open(&first, "short", nonce));
    assert(starts == stops && !active);
    now = UINT32_MAX - 1200;
    assert(nx_wlan_link_open(&first, pmk, nonce));
    blocked = true;
    wait_step();
    now += 1399;
    wait_step();
    assert(!pending);
    ++now;
    fail_step(); /* blocked before queuing, separate from a missing ACK */
    now = UINT32_MAX - 100;
    start();
    now += 349;
    wait_step();
    ++now;
    fail_step();
    start();
    completion = ACK;
    now += 749;
    wait_step();
    assert(!pending);
    ++now;
    wait_step();
    assert(pending && tx[0] == 0xb0);
    completion = ACK;
    wait_step();
    now += 8500;
    fail_step();
    start();
    for (unsigned i = 0; i < 2; ++i) {
        completion = NO_ACK;
        wait_step();
        assert(tx[1] & 8);
    }
    completion = NO_ACK;
    fail_step();
    mac[5] = 9;
    start();
    assert(tx[15] == 9); /* next station uses the new SPROM address */
    completion = ACK;
    io_error = true;
    fail_step();
    mac[5] = 2;
}

static void same_channel_fallback(void)
{
    struct nx_wpa2_ap second;
    assert(!nx_wlan_link_find("IEEE", ap, &second));
    assert(!nx_wlan_link_open(&second, pmk, nonce));
    assert(nx_wlan_link_stats().acked == 1); /* preserve last data counters */
    second_visible = true;
    assert(nx_wlan_link_find("IEEE", ap, &second));
    assert(second.channel == 6 && !memcmp(second.bssid, alternate, 6));
    selected = alternate;
    assert(nx_wlan_link_open(&second, pmk, nonce));
    assert(!nx_wlan_link_stats().acked);
    wait_step();
    assert(pending && tx[0] == 0xb0);
    nx_wlan_link_close();
    assert(!active && !pending && starts == stops);
}

int main(void)
{
    assert(decode(nonce, "dff37595b50dd0438d46ebe6ff99b42d251885d050f77358a3aa544c45d0fd17") == sizeof nonce);
    timeout_and_recovery();
    check_sequences();
    check_queue();
    check_key_priority();
    check_burst();
    check_queued_timeout();
    check_late_data_status();
    check_manual_selection();
    connected();
    connected(); /* teardown leaves no stale acknowledgement or RX state */
    same_channel_fallback();
    puts("WLAN scheduler: TX order, retry, timeouts, recovery and manual AP selection passed");
    return 0;
}
