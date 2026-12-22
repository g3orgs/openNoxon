#include "wlan_wpa2.h"
#include "wlan_crypto.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#ifdef NX_WPA2_TEST_DHCP
#include "dhcp.h"
#include "link.h"
#endif

/* Synthetic infrastructure BSS only. The PMK is the IEEE/password vector.
 * The packet fixtures were generated independently with Python hmac,
 * cryptography AESCCM and aes_key_wrap. No captured network credentials. */
static const char expected_snonce[] =
    "dff37595b50dd0438d46ebe6ff99b42d251885d050f77358a3aa544c45d0fd17";
static const char expected_next[] =
    "ebd48445b3c1cbbc2a9c772d83ad8d21e5cf78a89e9622d167e86ad366652d92";
static const char beacon[] =
    "80000000ffffffffffff0200000000010200000000010000000000000000000064003104000449454545010482"
    "848b9603010630140100000fac040100000fac040100000fac020000";
static const char expected_ptk[] =
    "0fd79f2841129816a5afefed8df6ab38aeb5b8a30720d088c18ec024bc2eb8f5d8a14f5f7a0fba60a7f5c4eb2e"
    "2a7939";
static const char m1[] =
    "0203005f02008a00100000000000000001a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babb"
    "bcbdbebf0000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "000000000000000000";
static const char m2[] =
    "0203007502010a00000000000000000001dff37595b50dd0438d46ebe6ff99b42d251885d050f77358a3aa544c"
    "45d0fd17000000000000000000000000000000000000000000000000000000000000000052ce4de1c92e22eefb"
    "d175ac0cf1240a001630140100000fac040100000fac040100000fac020000";
static const char m3[] =
    "020300970213ca00100000000000000002a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babb"
    "bcbdbebf0000000000000000000000000000000006000000000000000000000000000000ab2761bd34ff164ff9"
    "82a8408ccf646400388dfd394eb615068d2ba05ae5530f43bfc9c20b77480e17ce410996b861460e2d1e61eb71"
    "8ccde1ef30d35feb546f6ef5de9b5e09da4b91d1";
static const char m4[] =
    "0203005f02030a0000000000000000000200000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000000000000090fc4fdf5033c728dc"
    "c31aa02ad120bf0000";
static const char wrong_rsn[] =
    "020300970213ca00100000000000000002a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babb"
    "bcbdbebf000000000000000000000000000000000000000000000000000000000000000058c50f2647fba8c07f"
    "6cdb30bc405111003896374012267faabed506db72310944ab4a48c2101ddad8b0d612e9b84bf22d253967f7a7"
    "c145626941f04b4aa1fb95f508556db618ba100c";
static const char wrong_gtk[] =
    "020300970213ca00100000000000000003a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babb"
    "bcbdbebf0000000000000000000000000000000000000000000000000000000000000000b41e6df70df3ff6f0b"
    "d60afff79fae160038d52825bb0ac09ca607984c6ad1c4e2f111ce9a1020970f56c5ac0abf1eabbdcf8d84f5f1"
    "bfa152f38efc03f331f451319082d42c981a1311";
static const char arp_eth[] =
    "ffffffffffff02000000000208060001080006040001020000000002c000022b000000000000c0000201";
static const char tx1[] =
    "08410000020000000001020000000002ffffffffffff00000100002000000000be4b988993fd86d50b2b0780c6"
    "c8ca1b013e15454b087fd6c837d0f39c62a252676953c12b7a17dd4b9ce34a";
static const char tx2[] =
    "08410000020000000001020000000002ffffffffffff0000020000200000000032ed9eab242a98ce743fcf8700"
    "63256ff0544acc5e712b38a80c893d122dcd6796814ff46a187ae9f4f83170";
static const char rx1[] =
    "0842000002000000000202000000000102000000000300000100002000000000ead0ea07159eaaf3da4ca81f34"
    "e14befe0f6e7f9412fd42dae4512c13c5196a700c3099ccbc6b97b5b1262cea77d722f4dadc370";
static const char qos[] =
    "88420000020000000002020000000001020000000003000003000100002000000000935d18c40f4b58b161e3d9"
    "e70347b9de2df2bc066c2986be5918ab5745daadb2dc0ca82442e082d221f135990f8abfa031885ec1";
static const char ipv6[] =
    "88420000020000000002020000000001020000000003000005000100002000000000567c86ef8bd82d9c46ad36"
    "09a8d0b8a6383763a3bf6e797dfed1dba957e8fcef7978639b218ddfea14443f4838bd239b183692d03c8c8a16";
static const char ip_eth[] =
    "020000000002020000000003080045000024aa00400040110000c0000201c000022b00430044001000004c4142"
    "5445535431";
static const char old_group[] =
    "08420000ffffffffffff0200000000010200000000020000060000600000000020b0847086c12241dc682bfd62"
    "30b16999129f87746b5f516e2330b6e87cbe8e07d56b1a57957485f1487956";
static const char broadcast[] =
    "08420000ffffffffffff02000000000102000000000200000700006000000000ba4ead19979ef5b96e2f417c66"
    "4e926599dd81758ec3306e77ea3e230e4e9af8510a66068155b2db9506c15f";
static const char group1[] =
    "0842000002000000000202000000000102000000000100000200002000000000e451c8189524bc0f276d4fc967"
    "c881a31e3610cd25fef6bea19e7dba48bc840708c0cf3fcd936c3d79663f8e794293231e1df863f3bea5496e44"
    "52927f823518939142e5b58c2216d480b8d00548f9954eeb8b310ea604db49370f9ed40e05f0a45ae07e7cea40"
    "c3dfe209bba0da554b2d5472cc6e32dede8ea5516a641407a02381fd5715d5738206ddaff18aa58e3061aa7f";
static const char group2[] =
    "0841000002000000000102000000000202000000000100000300002000000000d49aa35c150c240d0c898af92b"
    "bf18de8676051a604b06d99fdfb32d17c991006968ce1e34cda51a8cb551bebbe782a91e5e8ff4288da5a5f1c6"
    "1d681b9c2cd38bb2418b3a40ab3d85080cb95bfebacd9165bf443ced396f7ac2b87a3ab228034f4d3f6b597103"
    "c1f2b9a52f8e11c7cbbe9e28";
static const char rotated[] =
    "08420000ffffffffffff0200000000010200000000020000010000a0000000009a40876507a6ac289c6434c22c"
    "2fd6e7a0745561b64e5a3a002ac11e15138defc2b5ca12c5eba57607e4f83f";

static const uint8_t sta[6] = {2,0,0,0,0,2};
static const char pmk_hex[] = "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e";
static struct nx_wpa2 w;
static struct nx_wpa2_ap ap;
static uint8_t in[NX_WPA2_FRAME], out[NX_WPA2_FRAME], snonce[32];
static size_t written;
static unsigned polls;

static void service(void) { ++polls; }

static size_t decode(uint8_t *dst, const char *hex)
{
    size_t i = 0;
    while (*hex) {
        unsigned value;
        assert(hex[1] && sscanf(hex, "%2x", &value) == 1);
        dst[i++] = (uint8_t)value;
        hex += 2;
    }
    return i;
}

static void expect(const uint8_t *actual, size_t length, const char *hex)
{
    uint8_t expected[NX_WPA2_FRAME];
    assert(length == decode(expected, hex));
    assert(!memcmp(expected, actual, length));
}

static void expect_protected(const char *hex)
{
    /* Sequence control is assigned by the station, outside the tag. */
    out[22] = out[23] = 0;
    expect(out, written, hex);
}

static enum nx_wpa2_result receive(size_t n)
{
    written = 1;
    enum nx_wpa2_result result = nx_wpa2_receive(&w, in, n, out, sizeof out, &written);
    if (result == NX_WPA2_NONE || result == NX_WPA2_ERROR) assert(!written);
    return result;
}

static size_t packet(const char *hex)
{
    size_t h = decode(in, "080200000200000000020200000000010200000000010000aaaa03000000888e");
    return h + decode(in + h, hex);
}

static void crypto(void)
{
    uint8_t seed[32] = {0}, next[32], pmk[32];
    assert(!nx_wpa2_nonce_step(seed, snonce, next));
    for (unsigned i = 0; i < 32; ++i) seed[i] = (uint8_t)i;
    assert(!nx_wpa2_nonce_step(seed, snonce, snonce));
    assert(nx_wpa2_nonce_step(seed, snonce, next));
    expect(snonce, 32, expected_snonce);
    expect(next, 32, expected_next);
    uint8_t first[32], second[32];
    assert(!nx_wpa2_browser_nonce(seed, 0, 40, first, next));
    assert(nx_wpa2_browser_nonce(seed, 1, 40, first, next));
    assert(nx_wpa2_browser_nonce(seed, 3, 40, second, next));
    assert(!nx_rsn_equal(first, second, sizeof first));
    assert(!nx_rsn_pmk(pmk, "IEEE", "short"));
    assert(nx_rsn_pmk(pmk, "IEEE", "password"));
    expect(pmk, 32, pmk_hex);
    assert(nx_rsn_pmk(pmk, "IEEE", pmk_hex));
    expect(pmk, 32, pmk_hex);

    /* RFC 3394 section 4.1 and RFC 3610 packet vector 1. */
    uint8_t key[16], tag[8], nonce[13];
    decode(key, "000102030405060708090a0b0c0d0e0f");
    size_t n = decode(in, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5");
    assert(nx_rsn_unwrap(out, key, in, n));
    expect(out, 16, "00112233445566778899aabbccddeeff");
    in[3] ^= 0x80;
    assert(!nx_rsn_unwrap(out, key, in, n));
    expect(out, 16, "00000000000000000000000000000000");
    decode(key, "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf");
    decode(nonce, "00000003020100a0a1a2a3a4a5");
    decode(in, "0001020304050607");
    n = decode(out, "08090a0b0c0d0e0f101112131415161718191a1b1c1d1e");
    assert(nx_rsn_ccm(true, key, nonce, in, 8, out, n, tag));
    expect(out, n, "588c979a61c663d2f066d0c2c0f989806d5f6b61dac384");
    expect(tag, 8, "17e8d12cfdf926e0");
    assert(nx_rsn_ccm(false, key, nonce, in, 8, out, n, tag));
    expect(out, n, "08090a0b0c0d0e0f101112131415161718191a1b1c1d1e");

    /* A full MTU plus SNAP crosses multiple cooperative service slices. */
    nx_wpa2_set_service(service);
    for (unsigned i = 0; i < 16; ++i) key[i] = (uint8_t)i;
    for (unsigned i = 0; i < 13; ++i) nonce[i] = (uint8_t)i;
    memset(in, 0, 22);
    memset(out, 0xa5, 1508);
    assert(nx_rsn_ccm(true, key, nonce, in, 22, out, 1508, tag));
    assert(polls == 3 + (1508 + 127) / 128);
    expect(out, 16, "b391112df6ac5f27ff3296023891bb7d");
    expect(out + 1492, 16, "e7165626eac208ee7d059d39938f6b00");
    expect(tag, 8, "8534e3bd972f873c");
    polls = 0;
    assert(nx_rsn_ccm(false, key, nonce, in, 22, out, 1508, tag));
    assert(polls == 3 + (1508 + 127) / 128);
    for (unsigned i = 0; i < 1508; ++i) assert(out[i] == 0xa5);
    nx_wpa2_set_service(NULL);
}

static void expect_assoc_rates(const char *elements)
{
    assert(nx_wpa2_init(&w, &ap, sta, pmk_hex, snonce));
    size_t n = decode(in, "b00000000200000000020200000000010200000000010000000002000000");
    assert(receive(n) == NX_WPA2_SEND && w.phase == NX_WPA2_ASSOC);
    /* After the MAC header, fixed fields and IEEE SSID, compare the full
     * Supported Rates, RSN and optional Extended Supported Rates elements. */
    assert(written >= 34 && out[0] == 0);
    expect(out + 34, written - 34, elements);
    nx_wpa2_clear(&w);
}

static void basic_rates(void)
{
    size_t n = decode(in, beacon);
    in[45] = 4;
    in[46] = 11;
    /* Mixed CCK/OFDM. The repeated 2 Mbit/s entry is basic in the extension. */
    n += decode(in + n, "32098c129824b048606c84");
    assert(nx_wpa2_beacon(&ap, "IEEE", in, n, 6) && ap.rate_count == 12);
    expect_assoc_rates("010882840b968c12982430140100000fac040100000fac040100000fac0200003204b048606c");
    nx_wpa2_prefer_basic_rates(&ap);
    assert(ap.rate_count == 6);
    expect_assoc_rates("01068284968c98b030140100000fac040100000fac040100000fac020000");

    n = decode(in, beacon);
    decode(in + 44, "480c306c"); /* No basic flags, unordered OFDM only. */
    assert(nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    nx_wpa2_prefer_basic_rates(&ap);
    assert(ap.rate_count == 1 && ap.rates[0] == 12);
    expect_assoc_rates("01010c30140100000fac040100000fac040100000fac020000");

    n = decode(in, beacon);
    n += decode(in + n, "32088c9298a4b0c8e0ec");
    assert(nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    nx_wpa2_prefer_basic_rates(&ap);
    assert(ap.rate_count == 12);
    expect_assoc_rates("010882848b968c9298a430140100000fac040100000fac040100000fac0200003204b0c8e0ec");
    n = decode(in, beacon);
    in[44] = 0x81; /* an unsupported mandatory rate is still fatal */
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
}

static void discovery(void)
{
    size_t n = decode(in, beacon);
    assert(nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    assert(!strcmp(ap.ssid, "IEEE") && ap.channel == 6 && ap.rate_count == 4);
    assert(!nx_wpa2_beacon(&ap, "Other", in, n, 6));
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n, 7));
    for (size_t i = 0; i < n; ++i) assert(!nx_wpa2_beacon(&ap, "IEEE", in, i, 6));
    in[n - 2] = 0x40; /* mandatory protected management */
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    in[n - 2] = 0;
    in[n - 3] = 8; /* SAE-only */
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    in[n - 3] = 2;
    in[n - 9] = 2; /* TKIP only */
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n, 6));
    in[34] &= ~0x10;
    assert(!nx_wpa2_beacon(&ap, "IEEE", in, n - 22, 6));
    assert(!nx_wpa2_init(&w, &ap, sta, pmk_hex, (const uint8_t[32]){0}));
    assert(nx_wpa2_init(&w, &ap, sta, pmk_hex, snonce));
}

static void association(void)
{
    assert(!nx_wpa2_request(&w, out, 29));
    expect(out, nx_wpa2_request(&w, out, sizeof out),
           "b00000000200000000010200000000020200000000010000000001000000");
    size_t n = decode(in, "b00000000200000000020200000000010200000000010000000002000000");
    in[15] = 5;
    assert(receive(n) == NX_WPA2_NONE && w.phase == NX_WPA2_AUTH);
    in[15] = 1;
    assert(receive(n) == NX_WPA2_SEND && w.phase == NX_WPA2_ASSOC);
    expect(out, written, "00000000020000000001020000000002020000000001100031040a00000449454545"
                         "010482848b9630140100000fac040100000fac040100000fac020000");
    n = decode(in, "1000000002000000000202000000000102000000000100003104000001c0");
    assert(receive(n) == NX_WPA2_NONE && w.phase == NX_WPA2_WAIT_M1);
    assert(!nx_wpa2_request(&w, out, sizeof out) && !nx_wpa2_ready(&w));
}

static void handshake(void)
{
    size_t n = packet(m1);
    for (size_t i = 0; i < n; ++i) assert(receive(i) == NX_WPA2_NONE);
    assert(receive(n) == NX_WPA2_SEND);
    expect(out + 32, written - 32, m2);
    expect(w.ptk, sizeof w.ptk, expected_ptk);
    assert(receive(n) == NX_WPA2_SEND); /* M1 retransmission */
    expect(out + 32, written - 32, m2);
    assert(receive(packet(wrong_rsn)) == NX_WPA2_NONE);
    n = packet(m3);
    for (size_t i = 0; i < n; ++i) assert(receive(i) == NX_WPA2_NONE);
    in[32 + 81] ^= 1;
    assert(receive(n) == NX_WPA2_NONE);
    in[32 + 81] ^= 1;
    assert(!nx_wpa2_ready(&w) && w.replay == 1);
    assert(!nx_wpa2_tx(&w, in, n, out, sizeof out));
    assert(receive(n) == NX_WPA2_SEND && nx_wpa2_ready(&w));
    expect(out + 32, written - 32, m4);
    assert(w.gtk_id == 1 && w.group_pn[16] == 6);
    assert(!w.stats.m3_retries && !w.stats.pairwise && !w.stats.group);
    assert(!w.stats.replay && !w.stats.format && !w.stats.mic && !w.stats.ethernet);
}

static void data_path(void)
{
    size_t n = decode(in, arp_eth);
    assert(!nx_wpa2_tx(&w, in, n, out, n));
    written = nx_wpa2_tx(&w, in, n, out, sizeof out);
    expect_protected(tx1);
    n = decode(in, rx1);
    in[9] ^= 1; /* addressed to another station */
    assert(receive(n) == NX_WPA2_NONE && !w.stats.pairwise);
    in[9] ^= 1;
    in[22] |= 1; /* unsupported fragment */
    assert(receive(n) == NX_WPA2_NONE && w.stats.format == 1);
    in[22] &= 0xf0;
    assert(receive(32) == NX_WPA2_NONE && w.stats.format == 2);
    in[27] ^= 0x40; /* wrong pairwise key ID */
    assert(receive(n) == NX_WPA2_NONE && w.stats.format == 3);
    in[27] ^= 0x40;
    in[n - 1] ^= 1;
    assert(receive(n) == NX_WPA2_NONE && !w.rx_pn[16]);
    assert(w.stats.mic == 1 && !w.stats.ethernet);
    in[n - 1] ^= 1;
    assert(receive(n) == NX_WPA2_ETHERNET);
    expect(out, written, ip_eth);
    assert(receive(n) == NX_WPA2_NONE);
    assert(receive(decode(in, qos)) == NX_WPA2_ETHERNET);
    expect(out, written, ip_eth);
    assert(receive(decode(in, ipv6)) == NX_WPA2_NONE && w.stats.other == 1);
    assert(w.stats.pairwise == 8 && w.stats.replay == 1 && w.stats.ethernet == 2);
    assert(receive(decode(in, old_group)) == NX_WPA2_NONE);
    assert(receive(decode(in, broadcast)) == NX_WPA2_ETHERNET);
    expect(out, written, arp_eth);
    assert(w.stats.group == 2 && w.stats.replay == 2 && w.stats.ethernet == 3);
    assert(receive(packet(m1)) == NX_WPA2_NONE);
    assert(receive(packet(m3)) == NX_WPA2_SEND); /* no PTK/GTK reinstall */
    expect(out + 32, written - 32, m4);
    assert(receive(packet(wrong_gtk)) == NX_WPA2_NONE);
    assert(w.stats.m3_retries == 1);
    assert(receive(decode(in, rx1)) == NX_WPA2_NONE);
    assert(receive(decode(in, broadcast)) == NX_WPA2_NONE);
    written = nx_wpa2_tx(&w, in, decode(in, arp_eth), out, sizeof out);
    expect_protected(tx2);
    assert(receive(decode(in, group1)) == NX_WPA2_SEND);
    expect_protected(group2);
    assert(w.gtk_id == 2 && w.replay == 3 && w.tx_pn == 3);
    assert(receive(decode(in, rotated)) == NX_WPA2_ETHERNET);
    expect(out, written, arp_eth);
    assert(receive(decode(in, rotated)) == NX_WPA2_NONE);
    assert(receive(packet(m3)) == NX_WPA2_NONE);
    assert(w.stats.m3_retries == 1 && w.stats.pairwise == 10 && w.stats.group == 5);
    assert(w.stats.mic == 1 && w.stats.format == 3 && w.stats.replay == 5);
    assert(w.stats.ethernet == 4 && w.stats.other == 1);
    w.tx_pn = UINT64_C(0xffffffffffff);
    assert(!nx_wpa2_tx(&w, in, decode(in, arp_eth), out, sizeof out));
    assert(receive(decode(in, "c000000002000000000202000000000102000000000100000300")) == NX_WPA2_ERROR);
    for (size_t i = 0; i < sizeof w; ++i) assert(!((uint8_t *)&w)[i]);
}

#ifdef NX_WPA2_TEST_DHCP
/* Synthetic peer at 192.0.2.1, with no sockets or radio. Check that the
 * normal UDP/DHCP path can consume frames on both keys. The independent
 * packet vectors above check CCMP separately from this round trip. */
static const struct nx_link_endpoint station = {{2,0,0,0,0,2}, {0,0,0,0}, 68};
static const struct nx_link_endpoint peer = {{2,0,0,0,0,1}, {192,0,2,1}, 67};
static const struct nx_link_endpoint bcast = {{255,255,255,255,255,255}, {255,255,255,255}, 68};

static void from_station(const struct dhcp_lease *offer)
{
    uint8_t bootp[300];
    size_t n = dhcp_initial(bootp, sizeof bootp, 0x01020304, sta, offer);
    assert(n == sizeof bootp);
    struct nx_udp_packet packet = {
        .source = station, .destination = bcast, .ttl = 64, .payload = bootp, .payload_size = n,
    };
    packet.destination.port = 67;
    size_t length = nx_udp_build(in, sizeof in, &packet);
    assert(length == n + NX_UDP_PAYLOAD_OFFSET);
    written = nx_wpa2_tx(&w, in, length, out, sizeof out);
    assert(written == length + 34);
    assert(out[1] == 0x41 && out[24] == (offer ? 12 : 11));
    uint8_t nonce[13] = {0}, aad[22] = {8,0x41};
    memcpy(nonce + 1, sta, 6);
    nonce[12] = out[24];
    memcpy(aad + 2, out + 4, 18);
    assert(nx_rsn_ccm(false, w.ptk + 32, nonce, aad, sizeof aad, out + 32,
                      written - 40, out + written - 8));
    assert(!memcmp(out + 38, in + 12, length - 12));
}

static void to_station(struct dhcp_lease *lease, bool ack)
{
    uint8_t bootp[300] = {2,1,6,0,1,2,3,4};
    const uint8_t options[] = {
        99,130,83,99, 53,1,ack ? DHCP_ACK : DHCP_OFFER, 54,4,192,0,2,1,
        1,4,255,255,255,0, 3,4,192,0,2,1, 6,4,192,0,2,1, 51,4,0,0,14,16, 255
    };
    memcpy(bootp + 16, (const uint8_t[]){192,0,2,43}, 4);
    memcpy(bootp + 28, sta, 6);
    memcpy(bootp + 236, options, sizeof options);
    struct nx_udp_packet packet = {
        .source = peer, .destination = bcast, .ttl = 64, .payload = bootp, .payload_size = sizeof bootp,
    };
    if (ack) memcpy(packet.destination.mac, sta, 6);
    uint8_t eth[400];
    size_t length = nx_udp_build(eth, sizeof eth, &packet);
    assert(length == sizeof bootp + NX_UDP_PAYLOAD_OFFSET);
    memset(in, 0, 32);
    in[0] = 8;
    in[1] = 0x42;
    memcpy(in + 4, eth, 6);
    memcpy(in + 10, peer.mac, 6);
    memcpy(in + 16, peer.mac, 6);
    in[24] = ack ? 11 : 12;
    in[27] = ack ? 0x20 : 0x60;
    memcpy(in + 32, (const uint8_t[]){0xaa,0xaa,3,0,0,0}, 6);
    memcpy(in + 38, eth + 12, length - 12);
    uint8_t aad[22] = {8,0x42}, nonce[13] = {0};
    memcpy(nonce + 1, peer.mac, 6);
    nonce[12] = in[24];
    memcpy(aad + 2, in + 4, 18);
    assert(nx_rsn_ccm(true, ack ? w.ptk + 32 : w.gtk, nonce, aad, sizeof aad,
                      in + 32, length - 6, in + 26 + length));
    assert(receive(length + 34) == NX_WPA2_ETHERNET && written == length);
    assert(!memcmp(out, eth, length));
    assert(nx_udp_parse(out, written, &packet) && packet.checksummed);
    int result = dhcp_reply(packet.payload, packet.payload_size, 0x01020304, sta,
                            ack ? peer.ip : NULL, lease);
    assert(result == (ack ? DHCP_ACK : DHCP_OFFER));
    assert(lease->seconds == 3600 && lease->address[3] == 43);
}
#endif

int main(void)
{
    crypto();
    basic_rates();
    discovery();
    association();
    handshake();
    data_path();
#ifdef NX_WPA2_TEST_DHCP
    /* A separate instance of the same deterministic, offline fixture. */
    discovery();
    association();
    handshake();
    w.tx_pn = 10; /* separate PN range from the fixed ARP vectors */
    struct dhcp_lease lease;
    from_station(NULL);
    to_station(&lease, false);
    from_station(&lease);
    to_station(&lease, true);
    assert(w.stats.group == 1 && w.stats.pairwise == 1 && w.stats.ethernet == 2);
    assert(!w.stats.replay && !w.stats.format && !w.stats.mic && !w.stats.other);
    nx_wpa2_clear(&w);
    puts("DHCP DISCOVER, broadcast OFFER, REQUEST, unicast ACK over CCMP and IPv4/UDP passed");
#endif
    puts("WPA2-PSK: nonce, PMK/PTK, CCMP, association, EAPOL, unicast, broadcast, replay, GTK rotation passed");
    return 0;
}
