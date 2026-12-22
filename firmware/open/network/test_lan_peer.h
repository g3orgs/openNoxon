#ifndef OPENNOXON_TEST_LAN_PEER_H
#define OPENNOXON_TEST_LAN_PEER_H

#include <stddef.h>
#include <stdint.h>

enum { NX_TEST_LAN_LEASE_SECONDS = 12 };

struct nx_test_lan_stats {
    unsigned discoveries, dhcp_requests, dns_requests, http_requests;
    char first_request[128];
};

extern const uint8_t nx_test_lan_mac[6];
extern struct nx_test_lan_stats nx_test_lan_stats;

/* Call after the application has attached its lwIP netif. The peer always
 * drops the first DHCP DISCOVER and serves a redirect to the MP3 response. */
void nx_test_lan_start(unsigned port, const uint8_t *body, size_t body_size);
void nx_test_lan_close(void);
int nx_test_lan_transmit(void *context, const uint8_t *frame, size_t size);
int nx_test_lan_receive(uint8_t *frame, size_t capacity);

#endif
