#ifndef OPENNOXON_LWIP_PORT_H
#define OPENNOXON_LWIP_PORT_H

#include <stddef.h>
#include <stdint.h>
#include "lwip/netif.h"

enum { NX_LWIP_FRAME_MAX = 1514 };

struct nx_lwip_time {
    uint32_t (*millis)(void *context);
    uint32_t (*random)(void *context);
    void *context;
};

struct nx_lwip_ipv4 {
    uint8_t address[4], mask[4], gateway[4];
};

/* Transmit consumes or copies the entire frame before returning 1.
 * A return of zero indicates backpressure. Sizes exclude the FCS. */
typedef int (*nx_lwip_transmit)(void *context, const uint8_t *frame, size_t size);

struct nx_lwip_ethernet {
    struct netif netif;
    nx_lwip_transmit transmit;
    void *context;
    uint8_t mac[6];
    uint8_t tx[NX_LWIP_FRAME_MAX];
    int attached;
};

/* All calls belong to one event loop. Let interrupts enqueue driver RX
 * work and call nx_lwip_run from the loop at the current clock time.
 * Address configuration may use static values or a received DHCP lease. */
int nx_lwip_start(const struct nx_lwip_time *time);
void nx_lwip_run(void);
/* The caller zeroes the interface before its first attachment. */
int nx_lwip_attach(struct nx_lwip_ethernet *interface, const uint8_t mac[6],
                   const struct nx_lwip_ipv4 *ip, nx_lwip_transmit send, void *context);
void nx_lwip_link(struct nx_lwip_ethernet *interface, int up);
void nx_lwip_set_ipv4(struct nx_lwip_ethernet *interface, const struct nx_lwip_ipv4 *ip);
/* Receives one complete untagged frame and consumes it before returning.
 * ERR_OK means lwIP accepted ownership. Ingress may still filter a frame. */
err_t nx_lwip_receive(struct nx_lwip_ethernet *interface, const uint8_t *frame, size_t size);

#endif
