#ifndef NOXON_PLATFORM_MACB_H
#define NOXON_PLATFORM_MACB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Accessors provide correctly ordered 32-bit I/O. False reports no successful
 * transfer. The single caller owns the MACB register interface during a call. */
struct nx_macb_io {
    void *context;
    bool (*read32)(void *context, uintptr_t address, uint32_t *value);
    bool (*write32)(void *context, uintptr_t address, uint32_t value);
};

enum nx_macb_result {
    NX_MACB_OK,
    NX_MACB_INVALID,
    NX_MACB_IO_ERROR,
    NX_MACB_UNKNOWN_ID,
    NX_MACB_MDIO_TIMEOUT,
    NX_MACB_DMA_TIMEOUT,
};

enum nx_macb_result nx_macb_identify(const struct nx_macb_io *io, uint32_t *id);

/* Requires a verified controller and running management clock. Temporarily
 * enabling management also requires an idle MAC with RX and TX disabled.
 * The poll budget applies before and after the MDIO read command. */
enum { NX_MACB_MDIO_POLL_MAX = 5000 };
enum nx_macb_result nx_macb_phy_read(const struct nx_macb_io *io, unsigned phy,
                                    unsigned reg, unsigned polls, uint16_t *value);

struct nx_macb_descriptor {
    uint32_t address;
    uint32_t control;
};

enum {
    NX_MACB_RX_BUFFER = 128,
    NX_MACB_RX_RING_LIMIT = 64,
    NX_MACB_TX_LENGTH_LIMIT = 2046,
};
#define NX_MACB_TX_USED UINT32_C(0x80000000)

/* Preparation functions write plain descriptor values. The caller handles
 * DMA placement, ordering and publication. TX remains owned by the CPU. */
bool nx_macb_tx_prepare(struct nx_macb_descriptor *descriptor, uint32_t address,
                        size_t length, bool wrap);
bool nx_macb_rx_prepare(struct nx_macb_descriptor *descriptor, uint32_t address, bool wrap);

enum nx_macb_rx_result { NX_MACB_RX_INVALID = -1, NX_MACB_RX_PENDING, NX_MACB_RX_READY };

/* Inspect a stable, coherent descriptor snapshot. On success, length is
 * the reported frame length and slots is how many buffers make up the frame.
 * The capacity argument represents the safe copy limit for the entire frame.
 * This function neither accesses packet data nor gives descriptors to DMA. */
enum nx_macb_rx_result nx_macb_rx_frame(const struct nx_macb_descriptor *ring, size_t count,
                                      size_t first, size_t capacity, size_t *slots, size_t *length);

#endif
