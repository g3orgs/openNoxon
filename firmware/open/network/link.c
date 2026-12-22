#include "link.h"

enum {
    TYPE_IPV4 = 0x0800, TYPE_ARP = 0x0806,
    IPV4_HEADER = 20, UDP_HEADER = 8, ARP_HEADER = 28, IP_UDP = 17
};
_Static_assert(NX_UDP_PAYLOAD_OFFSET == NX_ETH_HEADER + IPV4_HEADER + UDP_HEADER,
               "UDP payload offset");
_Static_assert(NX_UDP_PAYLOAD_MAX + NX_UDP_PAYLOAD_OFFSET == NX_ETH_MAX, "Ethernet MTU");

static void copy(uint8_t *out, const uint8_t *in, size_t n)
{
    while (n--) *out++ = *in++;
}

static void clear(uint8_t *out, size_t n)
{
    while (n--) *out++ = 0;
}

static void put16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static uint16_t get16(const uint8_t *in)
{
    return (uint16_t)(((uint16_t)in[0] << 8) | in[1]);
}

static uint32_t sum_words(uint32_t sum, const uint8_t *in, size_t n)
{
    for (; n >= 2; n -= 2, in += 2) sum += get16(in);
    if (n) sum += (uint32_t)in[0] << 8;
    return sum;
}

static uint16_t checksum(uint32_t sum)
{
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

static uint16_t udp_checksum(const uint8_t *ip, const uint8_t *udp, uint16_t size)
{
    /* The pseudo-header sums both addresses, a zero octet, protocol
     * number and length before the UDP header and payload. */
    uint32_t sum = sum_words(IP_UDP + (uint32_t)size, ip + 12, 8);
    return checksum(sum_words(sum, udp, size));
}

static void ethernet(uint8_t *frame, const uint8_t *source, const uint8_t *destination,
                     uint16_t type)
{
    copy(frame, destination, 6);
    copy(frame + 6, source, 6);
    put16(frame + 12, type);
}

static int matches(const uint8_t *frame, size_t size, size_t minimum, uint16_t type)
{
    return frame && size >= minimum && size <= NX_ETH_MAX && get16(frame + 12) == type;
}

size_t nx_udp_build(uint8_t *frame, size_t capacity, const struct nx_udp_packet *packet)
{
    if (!frame || !packet || packet->payload_size > NX_UDP_PAYLOAD_MAX || !packet->ttl ||
        !packet->destination.port || (packet->payload_size && !packet->payload)) return 0;
    size_t used = NX_UDP_PAYLOAD_OFFSET + packet->payload_size;
    size_t padded = used < NX_ETH_MIN ? NX_ETH_MIN : used;
    if (padded > capacity) return 0;

    ethernet(frame, packet->source.mac, packet->destination.mac, TYPE_IPV4);
    uint8_t *ip = frame + NX_ETH_HEADER;
    uint8_t *udp = ip + IPV4_HEADER;
    uint8_t *payload = udp + UDP_HEADER;
    uint16_t udp_size = (uint16_t)(UDP_HEADER + packet->payload_size);
    ip[0] = 0x45;
    ip[1] = 0;
    put16(ip + 2, (uint16_t)(IPV4_HEADER + udp_size));
    put16(ip + 4, packet->identification);
    put16(ip + 6, 0x4000); /* DF, fragment offset zero. */
    ip[8] = packet->ttl;
    ip[9] = IP_UDP;
    put16(ip + 10, 0);
    copy(ip + 12, packet->source.ip, 4);
    copy(ip + 16, packet->destination.ip, 4);
    put16(ip + 10, checksum(sum_words(0, ip, IPV4_HEADER)));
    put16(udp, packet->source.port);
    put16(udp + 2, packet->destination.port);
    put16(udp + 4, udp_size);
    put16(udp + 6, 0);
    if (packet->payload != payload) copy(payload, packet->payload, packet->payload_size);
    uint16_t sum = udp_checksum(ip, udp, udp_size);
    put16(udp + 6, sum ? sum : 0xffffu);
    if (padded != used) clear(frame + used, padded - used);
    return padded;
}

int nx_udp_parse(const uint8_t *frame, size_t size, struct nx_udp_packet *packet)
{
    if (!packet || !matches(frame, size, NX_UDP_PAYLOAD_OFFSET, TYPE_IPV4)) return 0;
    const uint8_t *ip = frame + NX_ETH_HEADER;
    uint16_t ip_size = get16(ip + 2);
    if (ip[0] != 0x45 || ip[9] != IP_UDP || !ip[8] ||
        ip_size < IPV4_HEADER + UDP_HEADER || ip_size > size - NX_ETH_HEADER ||
        (get16(ip + 6) & 0xbfffu) || checksum(sum_words(0, ip, IPV4_HEADER))) return 0;

    const uint8_t *udp = ip + IPV4_HEADER;
    uint16_t udp_size = get16(udp + 4);
    uint16_t wire_sum = get16(udp + 6);
    if (udp_size != ip_size - IPV4_HEADER || !get16(udp + 2) ||
        (wire_sum && udp_checksum(ip, udp, udp_size))) return 0;

    copy(packet->destination.mac, frame, 6);
    copy(packet->source.mac, frame + 6, 6);
    packet->identification = get16(ip + 4);
    packet->ttl = ip[8];
    copy(packet->source.ip, ip + 12, 4);
    copy(packet->destination.ip, ip + 16, 4);
    packet->source.port = get16(udp);
    packet->destination.port = get16(udp + 2);
    packet->checksummed = wire_sum != 0;
    packet->payload = udp + UDP_HEADER;
    packet->payload_size = udp_size - UDP_HEADER;
    return 1;
}

static int arp_type(uint16_t operation)
{
    return operation == NX_ARP_REQUEST || operation == NX_ARP_REPLY;
}

size_t nx_arp_build(uint8_t *frame, size_t capacity, const struct nx_arp_packet *packet)
{
    if (!frame || !packet || capacity < NX_ETH_MIN || !arp_type(packet->operation)) return 0;
    ethernet(frame, packet->source_mac, packet->destination_mac, TYPE_ARP);
    uint8_t *arp = frame + NX_ETH_HEADER;
    put16(arp, 1); /* Ethernet hardware type. */
    put16(arp + 2, TYPE_IPV4);
    arp[4] = 6;
    arp[5] = 4;
    put16(arp + 6, packet->operation);
    copy(arp + 8, packet->sender_mac, 6);
    copy(arp + 14, packet->sender_ip, 4);
    copy(arp + 18, packet->target_mac, 6);
    copy(arp + 24, packet->target_ip, 4);
    clear(arp + ARP_HEADER, NX_ETH_MIN - NX_ETH_HEADER - ARP_HEADER);
    return NX_ETH_MIN;
}

int nx_arp_parse(const uint8_t *frame, size_t size, struct nx_arp_packet *packet)
{
    if (!packet || !matches(frame, size, NX_ETH_HEADER + ARP_HEADER, TYPE_ARP)) return 0;
    const uint8_t *arp = frame + NX_ETH_HEADER;
    uint16_t operation = get16(arp + 6);
    if (get16(arp) != 1 || get16(arp + 2) != TYPE_IPV4 || arp[4] != 6 || arp[5] != 4 ||
        !arp_type(operation)) return 0;
    copy(packet->destination_mac, frame, 6);
    copy(packet->source_mac, frame + 6, 6);
    packet->operation = operation;
    copy(packet->sender_mac, arp + 8, 6);
    copy(packet->sender_ip, arp + 14, 4);
    copy(packet->target_mac, arp + 18, 6);
    copy(packet->target_ip, arp + 24, 4);
    return 1;
}
