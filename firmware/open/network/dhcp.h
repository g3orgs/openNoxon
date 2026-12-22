#ifndef OPENNOXON_DHCP_H
#define OPENNOXON_DHCP_H

#include <stddef.h>
#include <stdint.h>

enum dhcp_type {
    DHCP_DISCOVER = 1, DHCP_OFFER = 2, DHCP_REQUEST = 3,
    DHCP_ACK = 5, DHCP_NAK = 6
};

struct dhcp_lease {
    uint8_t address[4], mask[4], router[4], dns[4], server[4];
    uint32_t seconds;
};

/* BOOTP payload for IPv4/UDP port 68 -> 67. Byte order of xid is host-native. */
size_t dhcp_initial(uint8_t *packet, size_t capacity, uint32_t xid,
                    const uint8_t mac[6], const struct dhcp_lease *offer);

/* Returns the matching response type, or zero. Pass expected_server for ACK/NAK.
 * The caller rejects a restarted transaction by starting with a fresh xid. */
int dhcp_reply(const uint8_t *packet, size_t size, uint32_t xid,
               const uint8_t mac[6], const uint8_t *expected_server,
               struct dhcp_lease *lease);

#endif
