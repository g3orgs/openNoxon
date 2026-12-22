#ifndef OPENNOXON_LINK_H
#define OPENNOXON_LINK_H

#include <stddef.h>
#include <stdint.h>

enum {
    NX_ETH_HEADER = 14, NX_ETH_MIN = 60, NX_ETH_MAX = 1514,
    NX_UDP_PAYLOAD_OFFSET = 42, NX_UDP_PAYLOAD_MAX = 1472
};
enum { NX_ARP_REQUEST = 1, NX_ARP_REPLY = 2 };

struct nx_link_endpoint {
    uint8_t mac[6], ip[4];
    uint16_t port;
};

struct nx_udp_packet {
    struct nx_link_endpoint source, destination;
    uint16_t identification;
    uint8_t ttl, checksummed;
    const uint8_t *payload;
    size_t payload_size;
};

struct nx_arp_packet {
    uint8_t source_mac[6], destination_mac[6];
    uint16_t operation;
    uint8_t sender_mac[6], sender_ip[4], target_mac[6], target_ip[4];
};

/* Untagged Ethernet II, with the FCS handled by the MAC. Encoders return
 * frame length including zeroed Ethernet padding, or zero on error.
 * IPv4 uses the base header and forbids fragmentation. Field integers
 * use native byte order. The UDP encoder always sends a checksum. The
 * payload may already be at frame + NX_UDP_PAYLOAD_OFFSET or separate. */
size_t nx_udp_build(uint8_t *frame, size_t capacity, const struct nx_udp_packet *packet);
size_t nx_arp_build(uint8_t *frame, size_t capacity, const struct nx_arp_packet *packet);

/* Decoders return 1 for a matching valid frame and 0 otherwise. Received
 * Ethernet padding may be stripped. On success the UDP payload is a view
 * into the frame, valid for the lifetime of that buffer. checksummed is
 * zero only when the received frame omitted the optional IPv4 UDP sum.
 * Decoders leave the destination untouched on failure. ARP cache policy
 * and filtering by addresses or UDP ports belong to the network client. */
int nx_udp_parse(const uint8_t *frame, size_t size, struct nx_udp_packet *packet);
int nx_arp_parse(const uint8_t *frame, size_t size, struct nx_arp_packet *packet);

#endif
