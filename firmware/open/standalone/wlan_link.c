#include "wlan_link.h"
#include "board.h"
#include "board_wlan.h"
#include "../ui/noxon_ui.h"
#include <string.h>
#ifdef NX_BOARD_IR_DIAG
#include "board_keys.h"
#endif

enum {
    ASSOCIATION_MS = 8500, REQUEST_RETRY_MS = 750, TX_TIMEOUT_MS = 350,
    DATA_STATUS_MS = 1000,
    HANDSHAKE_RETRIES = 3, HANDSHAKE_TX_MS = 1400, RX_BUDGET = 5, RX_BUDGET_AUDIO = 2,
    TX_DEPTH = 4, ETH_HEADER = 14, ETH_MAX = ETH_HEADER + 1500,
};

struct ethernet_frame {
    uint8_t bytes[ETH_MAX];
    uint16_t size;
};

static struct {
    struct nx_wpa2 wpa;
    uint8_t pending[NX_WPA2_FRAME], receive[NX_WPA2_FRAME], transmit[NX_WPA2_FRAME];
    size_t pending_size;
    struct ethernet_frame queue[TX_DEPTH];
    unsigned head, count;
    size_t prepared;
    uint32_t busy_since, last_poll;
    uint32_t expires, request_at, tx_started, pending_until;
    unsigned tx_retries;
    unsigned previous_sequence;
    enum nx_wpa2_phase phase;
    bool active, up, tx_pending, tx_handshake, tx_late, sequence_known, tx_error;
    struct nx_wlan_link_stats stats;
} wlan;

struct beacon_match {
    struct nx_wpa2_ap *ap;
    const char *ssid;
    const uint8_t *exclude;
    const uint8_t *wanted;
};

static bool select_ap(void *context, const uint8_t *frame, size_t size, unsigned channel)
{
    struct beacon_match *match = context;
    if (!nx_wpa2_beacon(match->ap, match->ssid, frame, size, channel)) return false;
    return (!match->exclude || memcmp(match->ap->bssid, match->exclude, 6) != 0) &&
           (!match->wanted || memcmp(match->ap->bssid, match->wanted, 6) == 0);
}

static bool reached(uint32_t now, uint32_t deadline)
{
    return (uint32_t)(now - deadline) < UINT32_C(0x80000000);
}

void nx_wlan_link_close(void)
{
    if (wlan.active) {
        if (wlan.wpa.phase != NX_WPA2_OFF)
            memcpy(&wlan.stats.receive, &wlan.wpa.stats, sizeof wlan.stats.receive);
        nx_board_wlan_link_stop();
    }
    nx_wpa2_clear(&wlan.wpa);
    memset(wlan.receive, 0, sizeof wlan.receive);
    memset(wlan.transmit, 0, sizeof wlan.transmit);
    memset(wlan.pending, 0, sizeof wlan.pending);
    memset(wlan.queue, 0, sizeof wlan.queue);
    wlan.head = wlan.count = 0;
    wlan.prepared = 0;
    wlan.tx_error = false;
    wlan.pending_size = 0;
    wlan.sequence_known = false;
    wlan.active = wlan.up = wlan.tx_pending = wlan.tx_handshake = false;
}

bool nx_wlan_link_find(const char *ssid, const uint8_t exclude[6], struct nx_wpa2_ap *ap)
{
    if (!ap) return false;
    nx_wlan_link_close();
    /* A failed second scan must leave the first AP's counters available. */
    if (!exclude) memset(&wlan.stats, 0, sizeof wlan.stats);
    struct beacon_match match = {.ssid = ssid, .exclude = exclude, .ap = ap};
    if (nx_board_wlan_find(select_ap, &match)) return true;
    memset(ap, 0, sizeof *ap);
    nx_board_log("WLAN: kein passender WPA2-CCMP-Zugangspunkt\r\n");
    return false;
}

struct access_point_scan {
    const char *ssid;
    struct nx_wlan_access_point *aps;
    unsigned capacity, count;
};

static void collect_ap(void *context, const uint8_t *frame, size_t size, unsigned channel)
{
    struct access_point_scan *scan = context;
    struct nx_wpa2_ap candidate;
    if (scan->count == scan->capacity ||
        !nx_wpa2_beacon(&candidate, scan->ssid, frame, size, channel)) return;
    for (unsigned i = 0; i < scan->count; ++i)
        if (!memcmp(scan->aps[i].bssid, candidate.bssid, sizeof candidate.bssid)) return;
    struct nx_wlan_access_point *ap = &scan->aps[scan->count++];
    memcpy(ap->bssid, candidate.bssid, sizeof ap->bssid);
    ap->channel = candidate.channel;
    ap->current = 0;
}

unsigned nx_wlan_link_scan_aps(const char *ssid, struct nx_wlan_access_point *aps, unsigned capacity)
{
    if (wlan.active || !ssid || !ssid[0] || !aps || !capacity) return 0;
    struct access_point_scan scan = {.ssid = ssid, .aps = aps, .capacity = capacity};
    if (nx_board_wlan_visit_access_points(collect_ap, &scan)) return scan.count;
    memset(aps, 0, scan.count * sizeof *aps);
    return 0;
}

bool nx_wlan_link_find_ap(const char *ssid, const struct nx_wlan_access_point *target,
                          struct nx_wpa2_ap *ap)
{
    static const uint8_t zero_bssid[6];
    if (wlan.active || !ssid || !ssid[0] || !target || !ap ||
        target->channel > NX_WLAN_SCAN_CHANNELS || (target->bssid[0] & 1u) ||
        !memcmp(target->bssid, zero_bssid, sizeof target->bssid)) return false;
    struct beacon_match match = {.ssid = ssid, .wanted = target->bssid, .ap = ap};
    enum nx_board_wlan_find_result found = nx_board_wlan_find_on_channel(target->channel,
                                                                        select_ap, &match);
    if (found == NX_BOARD_WLAN_NOT_FOUND && target->channel)
        found = nx_board_wlan_find_on_channel(0, select_ap, &match);
    if (found == NX_BOARD_WLAN_FOUND) return true;
    memset(ap, 0, sizeof *ap);
    return false;
}

bool nx_wlan_link_current_ap(struct nx_wlan_access_point *out)
{
    if (!out || !wlan.up) return false;
    memcpy(out->bssid, wlan.wpa.ap.bssid, sizeof out->bssid);
    out->channel = wlan.wpa.ap.channel;
    out->current = 1;
    return true;
}

bool nx_wlan_link_open(const struct nx_wpa2_ap *ap, const char *psk, const uint8_t snonce[32])
{
    uint8_t mac[6];
    if (!ap || !ap->channel || wlan.active) return false;
    if (!nx_board_wlan_link_start(ap->channel, ap->bssid, mac)) {
        nx_board_log("WLAN: Funkstation konnte nicht starten\r\n");
        return false;
    }
    memset(&wlan.stats, 0, sizeof wlan.stats);
    wlan.active = true;
    if (!nx_wpa2_init(&wlan.wpa, ap, mac, psk, snonce)) {
        nx_wlan_link_close();
        return false;
    }
    uint32_t now = nx_board_millis(NULL);
    wlan.last_poll = now;
    wlan.expires = now + ASSOCIATION_MS;
    wlan.request_at = now + REQUEST_RETRY_MS;
    wlan.pending_size = nx_wpa2_request(&wlan.wpa, wlan.pending, sizeof wlan.pending);
    if (!wlan.pending_size) {
        nx_wlan_link_close();
        return false;
    }
    wlan.pending_until = now + HANDSHAKE_TX_MS;
    wlan.tx_retries = 0;
    wlan.phase = wlan.wpa.phase;
    nx_board_log("WLAN: Authentifizierung gestartet\r\n");
    return true;
}

const uint8_t *nx_wlan_link_address(void)
{
    return wlan.up ? wlan.wpa.sta : NULL;
}

static enum nx_d11_tx_result submit(const uint8_t *frame, size_t size, bool handshake)
{
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_TX);
#endif
    enum nx_d11_tx_result sent = nx_board_wlan_link_send(frame, size);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    if (sent != NX_D11_TX_QUEUED) return sent;
    wlan.tx_pending = true;
    wlan.tx_handshake = handshake;
    wlan.tx_late = false;
    if (!handshake) ++wlan.stats.queued;
    wlan.tx_started = nx_board_millis(NULL);
    return sent;
}

/* One attempt per service point. Allocate the CCMP packet number only at
 * the head, so a protected EAPOL response can go ahead of waiting data. */
static bool send_head(void)
{
    if (wlan.tx_error) return false;
    if (!wlan.count || wlan.tx_pending || wlan.pending_size) return true;
    struct ethernet_frame *next = &wlan.queue[wlan.head];
    if (!wlan.prepared) {
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_FRAME);
#endif
        wlan.prepared = nx_wpa2_tx(&wlan.wpa, next->bytes, next->size,
                                   wlan.transmit, sizeof wlan.transmit);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        if (!wlan.prepared) return false;
        wlan.busy_since = nx_board_millis(NULL);
    }
    enum nx_d11_tx_result sent = submit(wlan.transmit, wlan.prepared, false);
    if (sent == NX_D11_TX_BUSY) {
        if (nx_board_millis(NULL) - wlan.busy_since < TX_TIMEOUT_MS) return true;
        ++wlan.stats.timeout;
        return false;
    }
    if (sent != NX_D11_TX_QUEUED) {
        ++wlan.stats.status_errors;
        return false;
    }
    memset(next->bytes, 0, next->size);
    wlan.prepared = 0;
    wlan.head = (wlan.head + 1) % TX_DEPTH;
    --wlan.count;
    return true;
}

int nx_wlan_link_transmit(const uint8_t *frame, size_t size)
{
    /* Reject invalid input synchronously, including while a frame waits.
     * The WPA2 engine validates the copy again before encryption. */
    if (!wlan.up || wlan.tx_error || !nx_wpa2_ready(&wlan.wpa) || !frame ||
        size < ETH_HEADER || size > ETH_MAX || memcmp(frame + 6, wlan.wpa.sta, 6) ||
        frame[12] != 8 || (frame[13] != 0 && frame[13] != 6)) return 0;
    if (wlan.count == TX_DEPTH) {
        ++wlan.stats.full;
        return 0;
    }
    struct ethernet_frame *next = &wlan.queue[(wlan.head + wlan.count) % TX_DEPTH];
    memcpy(next->bytes, frame, size);
    next->size = (uint16_t)size;
    if (++wlan.count == 1 && !send_head()) {
        wlan.tx_error = true;
        return 0;
    }
    if (wlan.count) {
        ++wlan.stats.deferred;
        if (wlan.count > wlan.stats.peak) wlan.stats.peak = wlan.count;
    }
    return 1;
}

static bool tx_complete(uint32_t now)
{
    if (!wlan.tx_pending) return true;
    struct nx_d11_tx_status status;
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_TX);
#endif
    enum nx_d11_tx_result result = nx_board_wlan_link_tx_poll(&status);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    uint32_t elapsed = now - wlan.tx_started;
    if (result != NX_D11_TX_COMPLETE) {
        if (result == NX_D11_TX_BUSY) {
            if (elapsed < TX_TIMEOUT_MS) return true;
            /* A data frame already belongs to the single hardware TX slot.
             * Keep servicing RX and audio while waiting for its final status.
             * Never resubmit the frame or extend association/key exchanges. */
            if (!wlan.tx_handshake && elapsed < DATA_STATUS_MS) {
                wlan.tx_late = true;
                return true;
            }
            if (!wlan.tx_handshake) ++wlan.stats.timeout;
            nx_board_log("WLAN: kein TX-Status vor Ablauf\r\n");
        } else {
            if (!wlan.tx_handshake) ++wlan.stats.status_errors;
            nx_board_log("WLAN: Fehler beim Lesen des TX-Status\r\n");
        }
        return false;
    }
    wlan.tx_pending = false;
    /* OpenFWWF returns the actual 12-bit air sequence in TX status. An
     * intervening EAPOL frame also advances the station's counter. */
    unsigned sequence = status.sequence & 0x0fffu;
    bool advanced = !wlan.sequence_known || sequence == ((wlan.previous_sequence + 1u) & 0x0fffu);
    wlan.previous_sequence = sequence;
    wlan.sequence_known = !status.suppression;
    if (!wlan.tx_handshake) {
        if (!wlan.stats.complete) wlan.stats.first_sequence = sequence;
        wlan.stats.last_sequence = sequence;
        if (!advanced && !status.suppression) ++wlan.stats.sequence_errors;
        ++wlan.stats.complete;
        if (wlan.tx_late) ++wlan.stats.late_complete;
        wlan.stats.acked += status.acked;
        wlan.stats.attempts += status.attempts;
        wlan.stats.suppressed += status.suppression != 0;
        wlan.stats.phy_error += status.phy_status != 0;
        wlan.stats.last_suppression = status.suppression;
        wlan.stats.last_phy_status = status.phy_status;
        if (elapsed > wlan.stats.max_completed_ms) wlan.stats.max_completed_ms = elapsed;
        return true;
    }
    if (!status.acked) {
        if (++wlan.tx_retries >= HANDSHAKE_RETRIES) {
            nx_board_log("WLAN: Zugangspunkt hat TX nicht bestaetigt\r\n");
            return false;
        }
        /* Keep the same handshake payload and mark the frame as a MAC retry. */
        wlan.pending[1] |= 0x08;
        return true;
    }
    wlan.tx_retries = 0;
    wlan.pending_size = 0;
    if (!wlan.up && nx_wpa2_ready(&wlan.wpa)) {
        wlan.up = true;
        nx_board_log("WLAN: WPA2-Schluesselaustausch bestaetigt\r\n");
    }
    return true;
}

struct nx_wlan_link_stats nx_wlan_link_stats(void)
{
    struct nx_wlan_link_stats snapshot;
    memcpy(&snapshot, &wlan.stats, sizeof snapshot);
    if (wlan.active && wlan.wpa.phase != NX_WPA2_OFF)
        memcpy(&snapshot.receive, &wlan.wpa.stats, sizeof snapshot.receive);
    return snapshot;
}

static bool process_frames(void (*receive)(const uint8_t *, size_t), unsigned budget)
{
    for (unsigned i = 0; i < budget; ++i) {
        struct nx_d11_pio_frame frame;
        enum nx_d11_pio_result result = nx_board_wlan_link_receive(&frame);
        if (result == NX_D11_PIO_IDLE || result == NX_D11_PIO_TIMEOUT) break;
        if (result == NX_D11_PIO_IO_ERROR) return false;
        /* Service audio after a FIFO drain, including rejected frames. */
        nx_board_service();
        if (i + 1 == budget) ++wlan.stats.rx_limit;
        if (result != NX_D11_PIO_FRAME) continue;

        size_t written = 0;
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_FRAME);
#endif
        enum nx_wpa2_result action = nx_wpa2_receive(&wlan.wpa, frame.mpdu, frame.length,
                                                    wlan.receive, sizeof wlan.receive, &written);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        if (action == NX_WPA2_ERROR) return false;
        if (action == NX_WPA2_SEND) {
            /* A key response can advance the TX PN. Rebuild any data that
             * was prepared but never accepted by the hardware. */
            wlan.prepared = 0;
            memcpy(wlan.pending, wlan.receive, written);
            wlan.pending_size = written;
            wlan.pending_until = nx_board_millis(NULL) + HANDSHAKE_TX_MS;
            wlan.tx_retries = 0;
            break;
        }
        if (action == NX_WPA2_ETHERNET && wlan.up && receive) {
            /* The previous TX may have completed during RX/decryption.
             * Release it before lwIP tries to send the next TCP ACK. */
            if (!tx_complete(nx_board_millis(NULL)) || !send_head()) return false;
            receive(wlan.receive, written);
            if (wlan.tx_error) return false;
        }
        nx_board_service();
    }
    return true;
}

enum nx_wlan_link_state nx_wlan_link_step(void (*receive)(const uint8_t *, size_t),
                                         enum nx_wlan_receive receive_mode)
{
    if (!wlan.active) return NX_WLAN_LINK_ERROR;
    uint32_t now = nx_board_millis(NULL);
    uint32_t gap = now - wlan.last_poll;
    if (gap > wlan.stats.max_poll_ms) wlan.stats.max_poll_ms = gap;
    wlan.last_poll = now;
    if (wlan.tx_error || (!wlan.up && reached(now, wlan.expires)) || !tx_complete(now)) goto error;
    if (!wlan.tx_pending || !wlan.tx_handshake) {
        unsigned budget = RX_BUDGET;
        if (wlan.up && receive_mode != NX_WLAN_RX_NORMAL)
            budget = receive_mode == NX_WLAN_RX_LIMITED ? RX_BUDGET_AUDIO : 0;
        if (budget && !wlan.pending_size && !process_frames(receive, budget)) goto error;
        now = nx_board_millis(NULL);
        if (wlan.phase != wlan.wpa.phase) {
            static const char *const steps[] = {
                "", "", "WLAN: Authentifizierung bestaetigt\r\n",
                "WLAN: Assoziation bestaetigt\r\n",
                "WLAN: EAPOL M1 verarbeitet\r\n",
                "WLAN: EAPOL M3 geprueft\r\n"
            };
            wlan.phase = wlan.wpa.phase;
            nx_board_log(steps[wlan.phase]);
            wlan.request_at = now + REQUEST_RETRY_MS;
        }
        if (!wlan.pending_size && !wlan.up && reached(now, wlan.request_at)) {
            wlan.pending_size = nx_wpa2_request(&wlan.wpa, wlan.pending, sizeof wlan.pending);
            wlan.request_at = now + REQUEST_RETRY_MS;
            wlan.pending_until = now + HANDSHAKE_TX_MS;
        }
        if (!wlan.tx_pending && wlan.pending_size) {
            if (reached(now, wlan.pending_until)) goto error;
            enum nx_d11_tx_result sent = submit(wlan.pending, wlan.pending_size, true);
            if (sent != NX_D11_TX_QUEUED && sent != NX_D11_TX_BUSY) goto error;
        } else if (!send_head()) goto error;
    }
    return wlan.up ? NX_WLAN_LINK_UP : NX_WLAN_LINK_PENDING;

error:
    nx_board_log("WLAN: Assoziation oder Funkverkehr fehlgeschlagen\r\n");
    nx_wlan_link_close();
    return NX_WLAN_LINK_ERROR;
}
