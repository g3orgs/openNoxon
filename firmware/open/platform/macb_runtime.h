#ifndef NOXON_PLATFORM_MACB_RUNTIME_H
#define NOXON_PLATFORM_MACB_RUNTIME_H

#include "noxon_macb.h"

enum {
    NX_MACB_FRAME_MAX = 1514,
    NX_MACB_RX_SLOTS = NX_MACB_RX_RING_LIMIT,
    NX_MACB_TX_SLOTS = 2,
    NX_MACB_TX_BUFFER = 1536,
};

struct nx_macb_dma_memory {
    struct nx_macb_descriptor rx[NX_MACB_RX_SLOTS];
    struct nx_macb_descriptor tx[NX_MACB_TX_SLOTS];
    uint8_t rx_buffer[NX_MACB_RX_SLOTS][NX_MACB_RX_BUFFER];
    uint8_t tx_buffer[NX_MACB_TX_SLOTS][NX_MACB_TX_BUFFER];
};

struct nx_macb_runtime {
    struct nx_macb_io io;
    volatile struct nx_macb_dma_memory *dma;
    void (*barrier)(void *context);
    uint32_t dma_base;
    uint32_t config;
    unsigned phy, rx_next, tx_next;
    bool started, carrier;
};

/* Zero the runtime before the first call. The board owns clock and pinmux.
 * dma is a coherent, reserved CPU mapping of the same memory that the MAC
 * sees at dma_base. Both bases must be word-aligned. The supplied barrier
 * orders DMA ownership transitions and drains any buffered writes. Keep the
 * memory reserved for the lifetime of the controller, including I/O faults. */
enum nx_macb_result nx_macb_start(struct nx_macb_runtime *runtime,
    const struct nx_macb_io *io, volatile struct nx_macb_dma_memory *dma,
    uint32_t dma_base, void (*barrier)(void *), const uint8_t mac[6]);

/* Call periodically from the single owner of the runtime. */
enum nx_macb_result nx_macb_link(struct nx_macb_runtime *runtime, bool *up);

/* Transmit copies one Ethernet frame excluding FCS. Returns 1 if accepted. */
int nx_macb_send(void *context, const uint8_t *frame, size_t size);

/* Returns the received size excluding FCS, 0 if pending, or -1 on a drop. */
int nx_macb_receive(struct nx_macb_runtime *runtime, uint8_t *frame, size_t capacity);

void nx_macb_stop(struct nx_macb_runtime *runtime);

#endif
