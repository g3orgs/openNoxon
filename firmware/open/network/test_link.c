#include "link.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const struct nx_udp_packet hello = {
    .source = {{0x02, 0x11, 0, 0, 0, 1}, {192, 0, 2, 1}, 12345},
    .destination = {{0x02, 0xaa, 0, 0, 0, 2}, {198, 51, 100, 2}, 4050},
    .identification = 0x1234,
    .ttl = 64,
    .payload = (const uint8_t *)"hello",
    .payload_size = 5
};

static const uint8_t hello_wire[NX_ETH_MIN] = {
    0x02, 0xaa, 0, 0, 0, 2, 0x02, 0x11, 0, 0, 0, 1, 0x08, 0x00,
    0x45, 0x00, 0x00, 0x21, 0x12, 0x34, 0x40, 0x00, 0x40, 0x11, 0x3c, 0x61,
    0xc0, 0x00, 0x02, 0x01, 0xc6, 0x33, 0x64, 0x02,
    0x30, 0x39, 0x0f, 0xd2, 0x00, 0x0d, 0x8f, 0xbf, 'h', 'e', 'l', 'l', 'o'
};

static void reseal_ipv4(uint8_t *frame)
{
    uint8_t *ip = frame + NX_ETH_HEADER;
    unsigned n = (ip[0] & 15u) * 4;
    ip[10] = ip[11] = 0;
    unsigned sum = 0;
    for (unsigned i = 0; i < n; ++i)
        sum += ip[i] << (i % 2 == 0 ? 8 : 0);
    sum %= 65535;
    uint16_t sealed = (uint16_t)~sum;
    ip[10] = (uint8_t)(sealed >> 8);
    ip[11] = (uint8_t)sealed;
}

static void basic_ipv4_udp(void)
{
    struct nx_udp_packet parsed;
    uint8_t frame[NX_ETH_MIN];
    memset(frame, 0xff, sizeof frame);
    assert(nx_udp_build(frame, sizeof frame - 1, &hello) == 0 && frame[0] == 0xff);
    assert(nx_udp_build(frame, sizeof frame, &hello) == sizeof frame);
    assert(memcmp(frame, hello_wire, sizeof frame) == 0);
    assert(nx_udp_parse(frame, sizeof frame, &parsed));
    assert(nx_udp_parse(frame, NX_UDP_PAYLOAD_OFFSET + 5, &parsed));
    assert(parsed.identification == hello.identification && parsed.ttl == hello.ttl);
    assert(parsed.source.port == hello.source.port && parsed.destination.port == hello.destination.port);
    assert(memcmp(parsed.source.mac, hello.source.mac, sizeof hello.source.mac) == 0);
    assert(memcmp(parsed.destination.mac, hello.destination.mac, sizeof hello.destination.mac) == 0);
    assert(memcmp(parsed.source.ip, hello.source.ip, sizeof hello.source.ip) == 0);
    assert(memcmp(parsed.destination.ip, hello.destination.ip, sizeof hello.destination.ip) == 0);
    assert(parsed.payload == frame + NX_UDP_PAYLOAD_OFFSET && parsed.payload_size == 5);
    assert(memcmp(parsed.payload, hello.payload, hello.payload_size) == 0 && parsed.checksummed);
}

static void ipv4_udp_validation(void)
{
    struct nx_udp_packet parsed;
    memset(&parsed, 0x55, sizeof parsed);
    unsigned char untouched[sizeof parsed];
    memcpy(untouched, &parsed, sizeof untouched);
    for (size_t size = 0; size < NX_UDP_PAYLOAD_OFFSET + hello.payload_size; ++size)
        assert(!nx_udp_parse(hello_wire, size, &parsed));
    assert(!nx_udp_parse(NULL, sizeof hello_wire, &parsed));
    assert(!nx_udp_parse(hello_wire, sizeof hello_wire, NULL));
    assert(!nx_udp_parse(hello_wire, SIZE_MAX, &parsed));

    uint8_t frame[NX_ETH_MIN];
    memcpy(frame, hello_wire, sizeof frame);
    frame[12] = 0x81; /* 802.1Q tag. */
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[14] = 0x46;
    memmove(frame + 38, frame + 34, 13);
    memset(frame + 34, 0, 4);
    frame[17] += 4;
    reseal_ipv4(frame);
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[20] = 0x20; /* MF. */
    reseal_ipv4(frame);
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    frame[20] = 0x40;
    frame[21] = 1; /* Nonzero fragment offset. */
    reseal_ipv4(frame);
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    frame[20] = 0x80; /* Reserved flag. */
    frame[21] = 0;
    reseal_ipv4(frame);
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[24] ^= 1;
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[29] ^= 1; /* Source IPv4 address affects the UDP pseudo-header. */
    reseal_ipv4(frame);
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[46] ^= 1; /* Payload corruption. */
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    memcpy(frame, hello_wire, sizeof frame);
    frame[39] = 14; /* UDP length inconsistent with IPv4 total length. */
    frame[40] = frame[41] = 0;
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
    assert(memcmp(&parsed, untouched, sizeof parsed) == 0);

    frame[39] = 13;
    assert(nx_udp_parse(frame, sizeof frame, &parsed) && !parsed.checksummed);
    frame[20] = 0; /* Datagram encoded without DF is also valid. */
    reseal_ipv4(frame);
    assert(nx_udp_parse(frame, sizeof frame, &parsed));
    frame[36] = frame[37] = 0;
    assert(!nx_udp_parse(frame, sizeof frame, &parsed));
}

static void boundaries_and_checksum_encoding(void)
{
    struct nx_udp_packet parsed;
    struct nx_udp_packet packet = hello;
    uint8_t frame[NX_ETH_MAX];
    for (size_t i = 0; i < NX_UDP_PAYLOAD_MAX; ++i)
        frame[NX_UDP_PAYLOAD_OFFSET + i] = (uint8_t)i;
    packet.payload = frame + NX_UDP_PAYLOAD_OFFSET;
    packet.payload_size = NX_UDP_PAYLOAD_MAX;
    assert(nx_udp_build(frame, sizeof frame, &packet) == sizeof frame);
    assert(nx_udp_parse(frame, sizeof frame, &parsed));
    assert(parsed.payload == packet.payload && parsed.payload_size == NX_UDP_PAYLOAD_MAX);
    for (size_t i = 0; i < NX_UDP_PAYLOAD_MAX; ++i) assert(parsed.payload[i] == (uint8_t)i);
    assert(!nx_udp_parse(frame, sizeof frame - 1, &parsed));
    packet.payload_size = SIZE_MAX;
    assert(!nx_udp_build(frame, sizeof frame, &packet));

    static const uint8_t zero_checksum_body[] = {0xd3, 0x97};
    packet.payload = zero_checksum_body;
    packet.payload_size = sizeof zero_checksum_body;
    assert(nx_udp_build(frame, sizeof frame, &packet) == NX_ETH_MIN);
    assert(frame[40] == 0xff && frame[41] == 0xff);
    assert(nx_udp_parse(frame, NX_ETH_MIN, &parsed) && parsed.checksummed);
    packet.payload = NULL;
    assert(!nx_udp_build(frame, sizeof frame, &packet));
    packet.payload_size = 0;
    packet.source.port = 0;
    assert(nx_udp_build(frame, sizeof frame, &packet) == NX_ETH_MIN);
    assert(nx_udp_parse(frame, NX_ETH_MIN, &parsed));
    assert(!parsed.payload_size && !parsed.source.port && parsed.checksummed);
}

static void arp_request_reply(void)
{
    const struct nx_arp_packet probe = {
        .source_mac = {2, 0, 0, 0, 0, 1},
        .destination_mac = {255, 255, 255, 255, 255, 255},
        .operation = NX_ARP_REQUEST,
        .sender_mac = {2, 0, 0, 0, 0, 1},
        .target_ip = {192, 0, 2, 20}
    };
    const uint8_t expected[NX_ETH_MIN] = {
        255, 255, 255, 255, 255, 255, 2, 0, 0, 0, 0, 1, 8, 6, 0, 1, 8, 0, 6, 4, 0, 1,
        2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 192, 0, 2, 20
    };
    uint8_t frame[NX_ETH_MIN];
    memset(frame, 0xff, sizeof frame);
    assert(!nx_arp_build(frame, sizeof frame - 1, &probe));
    assert(nx_arp_build(frame, sizeof frame, &probe) == sizeof frame);
    assert(memcmp(frame, expected, sizeof frame) == 0);
    struct nx_arp_packet parsed;
    for (size_t size = 0; size < 42; ++size) assert(!nx_arp_parse(frame, size, &parsed));
    assert(nx_arp_parse(frame, 42, &parsed));
    assert(parsed.operation == NX_ARP_REQUEST);
    assert(memcmp(parsed.sender_ip, probe.sender_ip, sizeof probe.sender_ip) == 0);
    assert(memcmp(parsed.target_ip, probe.target_ip, sizeof probe.target_ip) == 0);
    frame[18] = 7; /* Invalid hardware address length. */
    assert(!nx_arp_parse(frame, sizeof frame, &parsed));

    const struct nx_arp_packet reply = {
        .source_mac = {2, 0, 0, 0, 0, 2},
        .destination_mac = {2, 0, 0, 0, 0, 1},
        .operation = NX_ARP_REPLY,
        .sender_mac = {2, 0, 0, 0, 0, 2},
        .sender_ip = {192, 0, 2, 20},
        .target_mac = {2, 0, 0, 0, 0, 1},
        .target_ip = {192, 0, 2, 1}
    };
    assert(nx_arp_build(frame, sizeof frame, &reply) == sizeof frame);
    assert(nx_arp_parse(frame, sizeof frame, &parsed));
    assert(parsed.operation == NX_ARP_REPLY);
    assert(memcmp(parsed.source_mac, reply.source_mac, 6) == 0);
    assert(memcmp(parsed.destination_mac, reply.destination_mac, 6) == 0);
    assert(memcmp(parsed.sender_mac, reply.sender_mac, 6) == 0);
    assert(memcmp(parsed.target_mac, reply.target_mac, 6) == 0);
    assert(memcmp(parsed.sender_ip, reply.sender_ip, 4) == 0);
    assert(memcmp(parsed.target_ip, reply.target_ip, 4) == 0);
    frame[21] = 3; /* Operation outside Ethernet IPv4 ARP request/reply. */
    assert(!nx_arp_parse(frame, sizeof frame, &parsed));
}

int main(void)
{
    basic_ipv4_udp();
    ipv4_udp_validation();
    boundaries_and_checksum_encoding();
    arp_request_reply();
    puts("openNoxon Ethernet II, IPv4, UDP and ARP tests passed");
    return 0;
}
