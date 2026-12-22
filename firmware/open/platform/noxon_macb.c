#include "noxon_macb.h"

static const uintptr_t macb_base = UINT32_C(0xe0017000);
enum {
    NETWORK_CONTROL = 0x00,
    NETWORK_STATUS = 0x08,
    PHY_MAINTENANCE = 0x34,
    MODULE_ID = 0xfc,
    TRANSFER_ACTIVE = (1u << 2) | (1u << 3) | (1u << 9),
    MANAGEMENT_ENABLE = 1u << 4,
    MANAGEMENT_IDLE = 1u << 2,
    RX_USED = 1u << 0,
    RX_WRAP = 1u << 1,
    RX_FRAME_START = 1u << 14,
    RX_FRAME_END = 1u << 15,
    RX_LENGTH_MASK = 0x7ff,
    TX_FRAME_END = 1u << 15,
    TX_WRAP = 1u << 30,
    ETHERNET_HEADER = 14,
};

_Static_assert(sizeof(struct nx_macb_descriptor) == 8, "MACB descriptor layout");

enum nx_macb_result nx_macb_identify(const struct nx_macb_io *io, uint32_t *id)
{
    uint32_t observed;
    if (!io || !io->read32 || !id) {
        return NX_MACB_INVALID;
    }
    if (!io->read32(io->context, macb_base + MODULE_ID, &observed)) {
        return NX_MACB_IO_ERROR;
    }
    if ((observed & UINT32_C(0x000f0000)) != UINT32_C(0x00010000)) {
        return NX_MACB_UNKNOWN_ID;
    }
    *id = observed;
    return NX_MACB_OK;
}

static enum nx_macb_result wait_management(const struct nx_macb_io *io, unsigned polls)
{
    for (unsigned attempt = 0; attempt < polls; ++attempt) {
        uint32_t status;
        if (!io->read32(io->context, macb_base + NETWORK_STATUS, &status)) {
            return NX_MACB_IO_ERROR;
        }
        if (status & MANAGEMENT_IDLE) {
            return NX_MACB_OK;
        }
    }
    return NX_MACB_MDIO_TIMEOUT;
}

enum nx_macb_result nx_macb_phy_read(const struct nx_macb_io *io, unsigned phy,
                                    unsigned reg, unsigned polls, uint16_t *value)
{
    uint32_t control, response = 0;
    if (!io || !io->read32 || !io->write32 || !value ||
        phy > 31 || reg > 31 || !polls || polls > NX_MACB_MDIO_POLL_MAX) {
        return NX_MACB_INVALID;
    }
    if (!io->read32(io->context, macb_base + NETWORK_CONTROL, &control)) {
        return NX_MACB_IO_ERROR;
    }
    bool enabled_here = !(control & MANAGEMENT_ENABLE);
    if (enabled_here && (control & TRANSFER_ACTIVE)) {
        return NX_MACB_INVALID;
    }
    if (enabled_here && !io->write32(io->context, macb_base + NETWORK_CONTROL,
                                     control | MANAGEMENT_ENABLE)) {
        return NX_MACB_IO_ERROR;
    }

    enum nx_macb_result result = wait_management(io, polls);
    if (result == NX_MACB_OK) {
        const uint32_t command = UINT32_C(0x60020000) | ((uint32_t)phy << 23) |
            ((uint32_t)reg << 18);
        result = io->write32(io->context, macb_base + PHY_MAINTENANCE, command) ?
            wait_management(io, polls) : NX_MACB_IO_ERROR;
    }
    if (result == NX_MACB_OK &&
        !io->read32(io->context, macb_base + PHY_MAINTENANCE, &response)) {
        result = NX_MACB_IO_ERROR;
    }
    if (enabled_here && !io->write32(io->context, macb_base + NETWORK_CONTROL, control)) {
        return NX_MACB_IO_ERROR;
    }
    if (result == NX_MACB_OK) {
        *value = (uint16_t)response;
    }
    return result;
}

static bool aligned_buffer(uint32_t address, size_t length)
{
    return address && !(address & 3u) && length && length - 1 <= UINT32_MAX - address;
}

bool nx_macb_tx_prepare(struct nx_macb_descriptor *descriptor, uint32_t address,
                        size_t length, bool wrap)
{
    if (!descriptor || length < ETHERNET_HEADER || length > NX_MACB_TX_LENGTH_LIMIT ||
        !aligned_buffer(address, length)) {
        return false;
    }
    descriptor->address = address;
    descriptor->control = NX_MACB_TX_USED | TX_FRAME_END | (uint32_t)length | (wrap ? TX_WRAP : 0u);
    return true;
}

bool nx_macb_rx_prepare(struct nx_macb_descriptor *descriptor, uint32_t address, bool wrap)
{
    if (!descriptor || !aligned_buffer(address, NX_MACB_RX_BUFFER)) {
        return false;
    }
    descriptor->address = address | (wrap ? RX_WRAP : 0u);
    descriptor->control = 0;
    return true;
}

enum nx_macb_rx_result nx_macb_rx_frame(const struct nx_macb_descriptor *ring, size_t count,
                                      size_t first, size_t capacity, size_t *slots, size_t *length)
{
    if (!ring || !slots || !length || !count || count > NX_MACB_RX_RING_LIMIT ||
        first >= count || capacity < ETHERNET_HEADER) {
        return NX_MACB_RX_INVALID;
    }
    size_t index = first;
    for (size_t used = 1; used <= count; ++used) {
        const struct nx_macb_descriptor *d = ring + index;
        bool wrap = index + 1 == count;
        if (wrap != !!(d->address & RX_WRAP) ||
            !aligned_buffer(d->address & ~(uint32_t)(RX_USED | RX_WRAP), NX_MACB_RX_BUFFER)) {
            return NX_MACB_RX_INVALID;
        }
        if (!(d->address & RX_USED)) {
            return NX_MACB_RX_PENDING;
        }
        if ((used == 1) != !!(d->control & RX_FRAME_START)) {
            return NX_MACB_RX_INVALID;
        }
        if (d->control & RX_FRAME_END) {
            size_t bytes = d->control & RX_LENGTH_MASK;
            if (bytes < ETHERNET_HEADER || bytes > capacity || bytes > used * NX_MACB_RX_BUFFER) {
                return NX_MACB_RX_INVALID;
            }
            *slots = used;
            *length = bytes;
            return NX_MACB_RX_READY;
        }
        index = wrap ? 0 : index + 1;
    }
    return NX_MACB_RX_INVALID;
}
