#include "wlan_wpa2.h"
#include "wlan_crypto.h"
#include <string.h>

/* Infrastructure station, three-address frames, no HT, aggregation,
 * fragmentation or protected management. All buffers exclude FCS. */
enum {
    MAC = 24, CCMP = 8, TAG = 8, LLC = 8, ETHERNET = 14, MTU = 1500,
    EAPOL_KEY = 99, MIC_OFFSET = 81,
    M1 = 0x008a, M2 = 0x010a, M3 = 0x13ca, M4 = 0x030a,
    GROUP1 = 0x1382, GROUP2 = 0x0302
};
static const uint8_t zero[32] = {0};
static const uint8_t snap[] = {0xaa,0xaa,3,0,0,0};
static const uint8_t station_rsn[] = {
    48, 20, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 4,
    1, 0, 0, 15, 172, 2, 0, 0
};

static unsigned le16(const uint8_t *p) { return p[0] | ((unsigned)p[1] << 8); }
static unsigned be16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }
static void set_le16(uint8_t *p, unsigned n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void set_be16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }

static bool unicast(const uint8_t *mac)
{
    return !(mac[0] & 1) && memcmp(mac, zero, 6);
}

static bool suites(const uint8_t **at, const uint8_t *end, const uint8_t wanted[4])
{
    const uint8_t *p = *at;
    if (end - p < 2) return false;
    unsigned n = le16(p);
    p += 2;
    if (n > (size_t)(end - p) / 4) return false;
    bool found = false;
    for (; n; --n, p += 4) if (!memcmp(p, wanted, 4)) found = true;
    *at = p;
    return found;
}

static bool supported_rsn(const uint8_t *rsn, unsigned len)
{
    if (len < 20 || len > 257 || rsn[0] != 48 || (unsigned)rsn[1] + 2 != len ||
        le16(rsn + 2) != 1 || memcmp(rsn + 4, station_rsn + 4, 4)) return false;
    const uint8_t *p = rsn + 8, *end = rsn + len;
    if (!suites(&p, end, station_rsn + 10) || !suites(&p, end, station_rsn + 16))
        return false;
    if (p == end) return true;
    /* No pairwise cipher, mandatory management protection or mandatory SPP A-MSDU. */
    if (end - p < 2 || (le16(p) & 0x0842)) return false;
    p += 2;
    if (p == end) return true;
    /* No cached PMKIDs on the initial association. */
    if (end - p < 2 || le16(p)) return false;
    p += 2;
    return p == end || end - p == 4;
}

static bool rates(struct nx_wpa2_ap *ap, const uint8_t *p, unsigned n)
{
    static const uint8_t supported[] = {2,4,11,22,12,18,24,36,48,72,96,108};
    for (unsigned i = 0; i < n; ++i) {
        uint8_t rate = p[i] & 0x7f;
        unsigned j = 0;
        while (j < sizeof supported && supported[j] != rate) ++j;
        if (j == sizeof supported) {
            if (p[i] & 128) return false; /* unsupported basic rate */
            continue;
        }
        for (j = 0; j < ap->rate_count && (ap->rates[j] & 0x7f) != rate; ++j) {}
        if (j == ap->rate_count) ++ap->rate_count;
        ap->rates[j] |= p[i];
    }
    return true;
}

bool nx_wpa2_beacon(struct nx_wpa2_ap *ap, const char *ssid, const uint8_t *frame,
                    size_t len, unsigned channel)
{
    if (!ap || !ssid || !frame || len < 36 || len > MAC + 2304 ||
        !channel || channel > 13 || (frame[0] != 0x80 && frame[0] != 0x50) ||
        (frame[1] & 0xc7) || (frame[22] & 15) || !unicast(frame + 16) ||
        memcmp(frame + 10, frame + 16, 6) || (frame[34] & 0x13) != 0x11)
        return false;
    size_t ssid_len = strlen(ssid);
    if (!ssid_len || ssid_len > 32) return false;
    struct nx_wpa2_ap next;
    memset(&next, 0, sizeof next);
    bool ds = false, regular = false, extended = false;
    for (size_t at = 36; at < len;) {
        if (len - at < 2) return false;
        uint8_t id = frame[at++], n = frame[at++];
        const uint8_t *p = frame + at;
        if (n > len - at) return false;
        if (id == 0) {
            if (next.ssid[0] || n != ssid_len || memcmp(p, ssid, n)) return false;
            memcpy(next.ssid, ssid, n);
        } else if (id == 1 || id == 50) {
            if (!n || (id == 1 && (regular || n > 8)) || (id == 50 && extended) ||
                !rates(&next, p, n)) return false;
            if (id == 1) regular = true;
            else extended = true;
        } else if (id == 3) {
            if (ds || n != 1 || p[0] != channel) return false;
            ds = true;
        } else if (id == 61) {
            if (!n || p[0] != channel) return false;
        } else if (id == 48) {
            if (next.rsn_len || !supported_rsn(p - 2, n + 2)) return false;
            next.rsn_len = n + 2;
            memcpy(next.rsn, p - 2, next.rsn_len);
        }
        at += n;
    }
    if (!next.ssid[0] || !next.rsn_len || !regular || !next.rate_count) return false;
    next.channel = (uint8_t)channel;
    next.capabilities = (uint16_t)(le16(frame + 34) & 0x0431);
    memcpy(next.bssid, frame + 16, 6);
    memcpy(ap, &next, sizeof next);
    return true;
}

void nx_wpa2_prefer_basic_rates(struct nx_wpa2_ap *ap)
{
    if (!ap || !ap->rate_count || ap->rate_count > sizeof ap->rates) return;
    unsigned count = 0;
    uint8_t slowest = ap->rates[0];
    for (unsigned i = 0; i < ap->rate_count; ++i) {
        uint8_t rate = ap->rates[i];
        if (rate & 0x80) ap->rates[count++] = rate;
        else if (rate < slowest) slowest = rate; /* units of 500 kbit/s */
    }
    if (!count) ap->rates[count++] = slowest;
    ap->rate_count = count;
}

void nx_wpa2_clear(struct nx_wpa2 *w)
{
    if (w) nx_rsn_clear(w, sizeof *w);
}

bool nx_wpa2_ready(const struct nx_wpa2 *w)
{
    return w && w->phase == NX_WPA2_CONNECTED;
}

bool nx_wpa2_init(struct nx_wpa2 *w, const struct nx_wpa2_ap *ap, const uint8_t sta[6],
                  const char *psk, const uint8_t snonce[32])
{
    nx_wpa2_clear(w);
    if (!w || !ap || !sta || !psk || !snonce || !unicast(sta) || !unicast(ap->bssid) ||
        !memcmp(sta, ap->bssid, 6) || !ap->channel || ap->channel > 13 ||
        !ap->rate_count || ap->rate_count > sizeof ap->rates || !ap->ssid[0] || ap->ssid[32] ||
        !supported_rsn(ap->rsn, ap->rsn_len) || nx_rsn_equal(snonce, zero, 32) ||
        !nx_rsn_pmk(w->pmk, ap->ssid, psk)) return false;
    memcpy(&w->ap, ap, sizeof *ap);
    memcpy(w->sta, sta, 6);
    memcpy(w->snonce, snonce, 32);
    w->phase = NX_WPA2_AUTH;
    return true;
}

static void header(struct nx_wpa2 *w, uint8_t *out, unsigned fc, const uint8_t addr3[6])
{
    set_le16(out, fc);
    set_le16(out + 2, 0);
    memcpy(out + 4, w->ap.bssid, 6);
    memcpy(out + 10, w->sta, 6);
    memcpy(out + 16, addr3, 6);
    set_le16(out + 22, (unsigned)w->sequence++ << 4);
}

size_t nx_wpa2_request(struct nx_wpa2 *w, uint8_t *out, size_t room)
{
    if (!w || !out) return 0;
    if (w->phase == NX_WPA2_AUTH && room >= MAC + 6) {
        header(w, out, 0xb0, w->ap.bssid);
        set_le16(out + MAC, 0); /* Open System authentication precedes RSN. */
        set_le16(out + MAC + 2, 1);
        set_le16(out + MAC + 4, 0);
        return MAC + 6;
    }
    if (w->phase != NX_WPA2_ASSOC) return 0;
    unsigned n = w->ap.rate_count, first = n < 8 ? n : 8;
    size_t s = strlen(w->ap.ssid);
    if (room < MAC + 4 + 2 + s + 2 + n + (n > 8 ? 2 : 0) + sizeof station_rsn) return 0;
    header(w, out, 0, w->ap.bssid);
    set_le16(out + MAC, w->ap.capabilities);
    set_le16(out + MAC + 2, 10);
    uint8_t *p = out + MAC + 4;
    *p++ = 0;
    *p++ = (uint8_t)s;
    memcpy(p, w->ap.ssid, s);
    p += s;
    *p++ = 1;
    *p++ = (uint8_t)first;
    memcpy(p, w->ap.rates, first);
    p += first;
    memcpy(p, station_rsn, sizeof station_rsn);
    p += sizeof station_rsn;
    if (n > first) {
        *p++ = 50;
        *p++ = (uint8_t)(n - first);
        memcpy(p, w->ap.rates + first, n - first);
        p += n - first;
    }
    return (size_t)(p - out);
}
static uint64_t counter(const uint8_t *p)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value = (value << 8) | p[i];
    return value;
}

/* IEEE 802.11 CCMP with A1, A2, A3. Authenticate the masked frame
 * control, all three addresses, fragment number and (if present) TID. */
static bool ccmp(const uint8_t *frame, const uint8_t key[16], uint64_t pn,
                 bool encrypt, uint8_t *payload, size_t len, uint8_t tag[TAG])
{
    bool qos = frame[0] == 0x88;
    uint8_t tid = qos ? (frame[24] & 15) : 0;
    uint8_t aad[24], nonce[13];
    nonce[0] = tid;
    memcpy(nonce + 1, frame + 10, 6);
    for (unsigned i = 0; i < 6; ++i) nonce[12 - i] = (uint8_t)(pn >> (8 * i));
    aad[0] = frame[0] & 0x8f;
    aad[1] = frame[1] & 0xc7;
    memcpy(aad + 2, frame + 4, 18);
    aad[20] = aad[21] = 0; /* fragments not accepted */
    aad[22] = tid;
    aad[23] = 0;
    return nx_rsn_ccm(encrypt, key, nonce, aad, qos ? 24 : 22, payload, len, tag);
}

static size_t protect(struct nx_wpa2 *w, uint8_t *out, size_t len)
{
    if (w->tx_pn >= UINT64_C(0xffffffffffff)) return 0;
    uint64_t pn = ++w->tx_pn;
    uint8_t *iv = out + MAC;
    set_le16(iv, (unsigned)pn);
    iv[2] = 0;
    iv[3] = 0x20;
    for (unsigned i = 0; i < 4; ++i) iv[4 + i] = (uint8_t)(pn >> (16 + 8 * i));
    uint8_t *data = iv + CCMP;
    if (!ccmp(out, w->ptk + 32, pn, true, data, len, data + len)) return 0;
    return MAC + CCMP + len + TAG;
}

size_t nx_wpa2_tx(struct nx_wpa2 *w, const uint8_t *eth, size_t len,
                   uint8_t *out, size_t room)
{
    if (!nx_wpa2_ready(w) || !eth || !out || len < ETHERNET || len > ETHERNET + MTU ||
        memcmp(eth + 6, w->sta, 6) || (be16(eth + 12) != 0x0800 && be16(eth + 12) != 0x0806) ||
        room < MAC + CCMP + LLC + len - ETHERNET + TAG) return 0;
    /* All station traffic, including ARP broadcasts, goes to the AP with
     * the pairwise key. Group keys are receive-only on a station. */
    header(w, out, 0x4108, eth);
    memcpy(out + MAC + CCMP, snap, sizeof snap);
    memcpy(out + MAC + CCMP + sizeof snap, eth + 12, len - 12);
    return protect(w, out, LLC + len - ETHERNET);
}

static size_t response(struct nx_wpa2 *w, const uint8_t *in, unsigned info, uint8_t *out)
{
    /* A protected group-key request was decrypted into out. Save all
     * required fields before reusing that storage for the response. */
    uint8_t replay[8], version = in[0];
    memcpy(replay, in + 9, sizeof replay);
    bool encrypted = info == GROUP2;
    header(w, out, encrypted ? 0x4108 : 0x0108, w->ap.bssid);
    uint8_t *llc = out + MAC + (encrypted ? CCMP : 0);
    memcpy(llc, snap, sizeof snap);
    set_be16(llc + 6, 0x888e);
    uint8_t *e = llc + LLC;
    size_t extra = info == M2 ? sizeof station_rsn : 0;
    memset(e, 0, EAPOL_KEY);
    e[0] = version;
    e[1] = 3;
    set_be16(e + 2, EAPOL_KEY + (unsigned)extra - 4);
    e[4] = 2;
    set_be16(e + 5, info);
    memcpy(e + 9, replay, sizeof replay);
    if (extra) {
        memcpy(e + 17, w->snonce, 32);
        set_be16(e + 97, (unsigned)extra);
        memcpy(e + EAPOL_KEY, station_rsn, extra);
    }
    nx_rsn_mic(e + MIC_OFFSET, w->ptk, e, EAPOL_KEY + extra);
    return encrypted ? protect(w, out, LLC + EAPOL_KEY) : MAC + LLC + EAPOL_KEY + extra;
}

struct group_key {
    uint8_t id, value[16];
};

/* Validate all key data before allowing any change to the installed keys.
 * The AP's RSNE in M3 must match its original advertised element exactly. */
static bool key_data(const struct nx_wpa2 *w, const uint8_t *p, size_t len,
                     bool pairwise, struct group_key *gtk)
{
    static const uint8_t gtk_kde[] = {0,15,172,1};
    bool found_rsn = false, found_key = false;
    while (len) {
        if (p[0] == 221 && (len == 1 || !p[1])) {
            for (size_t i = 1; i < len; ++i) if (p[i]) return false;
            break;
        }
        if (len < 2 || (size_t)p[1] + 2 > len) return false;
        size_t n = (size_t)p[1] + 2;
        if (p[0] == 48) {
            if (!pairwise || found_rsn || n != w->ap.rsn_len || memcmp(p, w->ap.rsn, n))
                return false;
            found_rsn = true;
        } else if (p[0] == 221 && n >= 6 && !memcmp(p + 2, gtk_kde, 4)) {
            if (found_key || n != 24 || (p[6] & 0xf8) || p[7] ||
                nx_rsn_equal(p + 8, zero, 16)) return false;
            gtk->id = p[6] & 3;
            memcpy(gtk->value, p + 8, 16);
            found_key = true;
        }
        p += n;
        len -= n;
    }
    return found_key && (found_rsn || !pairwise);
}

static bool authenticate_key(const struct nx_wpa2 *w, const uint8_t *e, size_t len,
                             bool pairwise, struct group_key *gtk)
{
    uint8_t mic[16], data[512];
    nx_rsn_mic(mic, w->ptk, e, len);
    bool ok = nx_rsn_equal(mic, e + MIC_OFFSET, 16) &&
              nx_rsn_unwrap(data, w->ptk + 16, e + EAPOL_KEY, len - EAPOL_KEY) &&
              key_data(w, data, len - EAPOL_KEY - 8, pairwise, gtk);
    nx_rsn_clear(data, sizeof data);
    nx_rsn_clear(mic, sizeof mic);
    return ok;
}

static enum nx_wpa2_result eapol(struct nx_wpa2 *w, const uint8_t *e, size_t len,
                                 bool encrypted, uint8_t *out, size_t *written)
{
    if (len < EAPOL_KEY || (e[0] != 1 && e[0] != 2) || e[1] != 3 ||
        be16(e + 2) != len - 4 || e[4] != 2 || be16(e + 97) != len - EAPOL_KEY)
        return NX_WPA2_NONE;
    unsigned info = be16(e + 5);
    uint64_t replay = counter(e + 9);
    if (info == M1 && !encrypted && (w->phase == NX_WPA2_WAIT_M1 || w->phase == NX_WPA2_WAIT_M3)) {
        if (be16(e + 7) != 16 || nx_rsn_equal(e + 17, zero, 32) ||
            nx_rsn_equal(e + 17, w->snonce, 32)) return NX_WPA2_NONE;
        if (w->phase == NX_WPA2_WAIT_M3) {
            if (replay < w->replay || memcmp(w->anonce, e + 17, 32)) return NX_WPA2_NONE;
        } else {
            memcpy(w->anonce, e + 17, 32);
            nx_rsn_ptk(w->ptk, w->pmk, w->sta, w->ap.bssid, w->snonce, w->anonce);
            nx_rsn_clear(w->pmk, sizeof w->pmk);
        }
        w->replay = replay;
        w->phase = NX_WPA2_WAIT_M3;
        *written = response(w, e, M2, out);
        return NX_WPA2_SEND;
    }

    bool pairwise = info == M3;
    bool installed = nx_wpa2_ready(w);
    if (pairwise) {
        if ((!installed && w->phase != NX_WPA2_WAIT_M3) || be16(e + 7) != 16 ||
            memcmp(e + 17, w->anonce, 32)) return NX_WPA2_NONE;
    } else if (info != GROUP1 || !installed || !encrypted) return NX_WPA2_NONE;
    if (replay < w->replay || (!installed && replay == w->replay)) return NX_WPA2_NONE;

    struct group_key gtk;
    bool valid = authenticate_key(w, e, len, pairwise, &gtk);
    if (valid) {
        bool same = installed && nx_rsn_equal(gtk.value, w->gtk, 16);
        if (same) valid = w->gtk_id == gtk.id;
        else if (installed && (pairwise || replay == w->replay)) valid = false;
        else {
            /* Only install a fresh GTK. Retransmitted M3 or group messages
             * may elicit an acknowledgement but never reset any PN. */
            uint64_t rsc = 0;
            for (unsigned i = 0; i < 6; ++i) rsc |= (uint64_t)e[65 + i] << (8 * i);
            memcpy(w->gtk, gtk.value, 16);
            w->gtk_id = gtk.id;
            for (unsigned i = 0; i < 17; ++i) w->group_pn[i] = rsc;
        }
    }
    nx_rsn_clear(&gtk, sizeof gtk);
    if (!valid) return NX_WPA2_NONE;
    if (installed && pairwise) ++w->stats.m3_retries;
    w->phase = NX_WPA2_CONNECTED;
    w->replay = replay;
    *written = response(w, e, pairwise ? M4 : GROUP2, out);
    if (*written) return NX_WPA2_SEND;
    nx_wpa2_clear(w);
    return NX_WPA2_ERROR;
}
static enum nx_wpa2_result management(struct nx_wpa2 *w, const uint8_t *f, size_t len,
                                       uint8_t *out, size_t *written)
{
    if ((f[1] & 0xc7) || memcmp(f + 4, w->sta, 6) ||
        memcmp(f + 16, w->ap.bssid, 6)) return NX_WPA2_NONE;
    if (w->phase == NX_WPA2_AUTH && f[0] == 0xb0 && len >= 30 &&
        le16(f + 24) == 0 && le16(f + 26) == 2) {
        if (!le16(f + 28)) {
            w->phase = NX_WPA2_ASSOC;
            *written = nx_wpa2_request(w, out, NX_WPA2_FRAME);
            return NX_WPA2_SEND;
        }
    } else if (w->phase == NX_WPA2_ASSOC && f[0] == 0x10 && len >= 30) {
        unsigned aid = le16(f + 28) & 0x3fff;
        if (!le16(f + 26) && aid && aid <= 2007) {
            w->phase = NX_WPA2_WAIT_M1;
            return NX_WPA2_NONE;
        }
    } else if ((f[0] != 0xc0 && f[0] != 0xa0) || len < 26) return NX_WPA2_NONE;
    nx_wpa2_clear(w);
    return NX_WPA2_ERROR;
}

static bool decrypt(struct nx_wpa2 *w, const uint8_t *frame, const uint8_t *iv,
                    size_t length, uint8_t *out, bool group)
{
    if (!nx_wpa2_ready(w) || iv[2] || (iv[3] & 0x3f) != 0x20 ||
        (iv[3] >> 6) != (group ? w->gtk_id : 0)) {
        ++w->stats.format;
        return false;
    }
    unsigned slot = frame[0] == 0x88 ? (frame[24] & 15) : 16;
    uint64_t *last = group ? &w->group_pn[slot] : &w->rx_pn[slot];
    uint64_t pn = le16(iv);
    for (unsigned i = 0; i < 4; ++i) pn |= (uint64_t)iv[4 + i] << (16 + 8 * i);
    if (pn <= *last) {
        ++w->stats.replay;
        return false;
    }
    uint8_t tag[TAG];
    memcpy(tag, iv + CCMP + length, TAG);
    memcpy(out, iv + CCMP, length);
    if (!ccmp(frame, group ? w->gtk : w->ptk + 32, pn, false, out, length, tag)) {
        ++w->stats.mic;
        return false;
    }
    *last = pn;
    return true;
}

enum nx_wpa2_result nx_wpa2_receive(struct nx_wpa2 *w, const uint8_t *frame, size_t len,
                                    uint8_t *out, size_t room, size_t *written)
{
    if (!written) return NX_WPA2_ERROR;
    *written = 0;
    if (!w || !frame || !out || room < NX_WPA2_FRAME || w->phase == NX_WPA2_OFF)
        return NX_WPA2_ERROR;
    if (len < MAC || len > MAC + 2304 || memcmp(frame + 10, w->ap.bssid, 6))
        return NX_WPA2_NONE;
    if (frame[0] != 0x08 && frame[0] != 0x88) {
        if (frame[22] & 15) return NX_WPA2_NONE;
        return management(w, frame, len, out, written);
    }

    bool group = (frame[4] & 1) != 0;
    if (!group && memcmp(frame + 4, w->sta, 6)) return NX_WPA2_NONE;
    bool encrypted = (frame[1] & 0x40) != 0;
    if (encrypted) {
        if (group) ++w->stats.group;
        else ++w->stats.pairwise;
    }
    bool qos = frame[0] == 0x88;
    size_t hdr = qos ? 26 : 24;
    if ((frame[22] & 15) || (frame[1] & 0x87) != 2 ||
        len < hdr + LLC || (qos && (frame[24] & 0x80))) goto bad_format;
    const uint8_t *data = frame + hdr;
    len -= hdr;
    if (encrypted) {
        if (len < CCMP + LLC + TAG || len > CCMP + LLC + MTU + TAG) goto bad_format;
        len -= CCMP + TAG;
        /* Decrypt in the caller's output buffer. SNAP will be replaced by
         * Ethernet addresses only after the CCM tag has been checked. */
        if (!decrypt(w, frame, data, len, out + 6, group)) return NX_WPA2_NONE;
        data = out + 6;
    }
    if (memcmp(data, snap, sizeof snap)) goto bad_format;
    unsigned type = be16(data + 6);
    if (type == 0x888e && !group && !memcmp(frame + 16, w->ap.bssid, 6))
        return eapol(w, data + LLC, len - LLC, encrypted, out, written);
    if (!encrypted) return NX_WPA2_NONE;
    if (type != 0x0800 && type != 0x0806) {
        ++w->stats.other;
        return NX_WPA2_NONE;
    }
    if (!unicast(frame + 16)) goto bad_format;
    memcpy(out, frame + 4, 6);
    memcpy(out + 6, frame + 16, 6);
    *written = len + 6;
    ++w->stats.ethernet;
    return NX_WPA2_ETHERNET;

bad_format:
    if (encrypted) ++w->stats.format;
    return NX_WPA2_NONE;
}
