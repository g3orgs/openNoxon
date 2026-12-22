#include "macb_runtime.h"

static const uintptr_t base = UINT32_C(0xe0017000);

enum {
    CONTROL = 0x00,
    CONFIG = 0x04,
    TX_STATUS = 0x14,
    RX_QUEUE = 0x18,
    TX_QUEUE = 0x1c,
    RX_STATUS = 0x20,
    INTERRUPT_DISABLE = 0x2c,
    ADDRESS_LOW = 0x98,
    ADDRESS_HIGH = 0x9c,
    RX_ENABLE = 1u << 2,
    TX_ENABLE = 1u << 3,
    MANAGEMENT_ENABLE = 1u << 4,
    TX_START = 1u << 9,
    SPEED_100 = 1u << 0,
    FULL_DUPLEX = 1u << 1,
    MDC_DIV_32 = 2u << 10,
    TX_RUNNING = 1u << 3,
    TX_STATUS_CLEAR = 0x77,
    RX_STATUS_CLEAR = 0x07,
    PHY_CONTROL = 0,
    PHY_STATUS = 1,
    PHY_ID1 = 2,
    PHY_ID2 = 3,
    PHY_MODE = 17,
    PHY_AUTO_NEGOTIATION = 1u << 12,
    PHY_FORCE_100 = 1u << 13,
    PHY_FORCE_FULL = 1u << 8,
    PHY_LINK = 1u << 2,
    PHY_NEGOTIATION_DONE = 1u << 5,
    PHY_100_FULL = 1u << 15,
    PHY_100_HALF = 1u << 14,
    PHY_10_FULL = 1u << 13,
    PHY_10_HALF = 1u << 12,
    PHY_MODE_MASK = 0xf000,
    RX_USED = 1u << 0,
    RX_WRAP = 1u << 1,
    RX_START = 1u << 14,
    RX_END = 1u << 15,
    RX_LENGTH = 0x7ff,
    ETHERNET_HEADER = 14,
    FCS_BYTES = 4,
    RX_FRAME_MAX = NX_MACB_FRAME_MAX + FCS_BYTES,
    RX_FRAME_SLOTS = (RX_FRAME_MAX + NX_MACB_RX_BUFFER - 1) / NX_MACB_RX_BUFFER,
};

static bool read_reg(struct nx_macb_runtime *runtime, unsigned offset, uint32_t *value)
{
    return runtime->io.read32(runtime->io.context, base + offset, value);
}

static bool write_reg(struct nx_macb_runtime *runtime, unsigned offset, uint32_t value)
{
    return runtime->io.write32(runtime->io.context, base + offset, value);
}

static void dma_barrier(struct nx_macb_runtime *runtime)
{
    runtime->barrier(runtime->io.context);
}

static enum nx_macb_result phy_read(struct nx_macb_runtime *runtime, unsigned reg, uint16_t *value)
{
    return nx_macb_phy_read(&runtime->io, runtime->phy, reg, NX_MACB_MDIO_POLL_MAX, value);
}

static enum nx_macb_result find_phy(struct nx_macb_runtime *runtime)
{
    for (runtime->phy = 0; runtime->phy < 32; ++runtime->phy) {
        uint16_t id1, id2;
        enum nx_macb_result result = phy_read(runtime, PHY_ID1, &id1);
        if (result != NX_MACB_OK) {
            return result;
        }
        if (id1 != 0x0181u) {
            continue;
        }
        result = phy_read(runtime, PHY_ID2, &id2);
        if (result != NX_MACB_OK) {
            return result;
        }
        if ((id2 & 0xfff0u) == 0xb8b0u) {
            return NX_MACB_OK;
        }
    }
    return NX_MACB_UNKNOWN_ID;
}

static bool valid_mac(const uint8_t mac[6])
{
    if (!mac || mac[0] & 1u) {
        return false;
    }
    return (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) != 0;
}

static uint32_t rx_address(struct nx_macb_runtime *runtime, unsigned index)
{
    return runtime->dma_base + offsetof(struct nx_macb_dma_memory, rx_buffer) +
        index * NX_MACB_RX_BUFFER;
}

static uint32_t tx_address(struct nx_macb_runtime *runtime, unsigned index)
{
    return runtime->dma_base + offsetof(struct nx_macb_dma_memory, tx_buffer) +
        index * NX_MACB_TX_BUFFER;
}

static uint32_t rx_slot_address(struct nx_macb_runtime *runtime, unsigned index)
{
    return rx_address(runtime, index) | (index + 1 == NX_MACB_RX_SLOTS ? RX_WRAP : 0u);
}

static bool init_rings(struct nx_macb_runtime *runtime)
{
    for (unsigned index = 0; index < NX_MACB_RX_SLOTS; ++index) {
        runtime->dma->rx[index].control = 0;
        runtime->dma->rx[index].address = rx_slot_address(runtime, index);
    }
    for (unsigned index = 0; index < NX_MACB_TX_SLOTS; ++index) {
        struct nx_macb_descriptor descriptor;
        if (!nx_macb_tx_prepare(&descriptor, tx_address(runtime, index), ETHERNET_HEADER,
                                index + 1 == NX_MACB_TX_SLOTS)) {
            return false;
        }
        runtime->dma->tx[index] = descriptor;
    }
    runtime->rx_next = 0;
    runtime->tx_next = 0;
    dma_barrier(runtime);
    return true;
}

static enum nx_macb_result wait_tx_stop(struct nx_macb_runtime *runtime)
{
    for (unsigned tries = 0; tries < NX_MACB_MDIO_POLL_MAX; ++tries) {
        uint32_t status;
        if (!read_reg(runtime, TX_STATUS, &status)) {
            return NX_MACB_IO_ERROR;
        }
        if (!(status & TX_RUNNING)) {
            return NX_MACB_OK;
        }
    }
    return NX_MACB_DMA_TIMEOUT;
}

static bool configure_mac(struct nx_macb_runtime *runtime, const uint8_t mac[6])
{
    uint32_t low = mac[0] | (uint32_t)mac[1] << 8 | (uint32_t)mac[2] << 16 | (uint32_t)mac[3] << 24;
    uint32_t high = mac[4] | (uint32_t)mac[5] << 8;
    return write_reg(runtime, ADDRESS_LOW, low) && write_reg(runtime, ADDRESS_HIGH, high) &&
        write_reg(runtime, TX_STATUS, TX_STATUS_CLEAR) &&
        write_reg(runtime, RX_STATUS, RX_STATUS_CLEAR) &&
        write_reg(runtime, RX_QUEUE, runtime->dma_base + offsetof(struct nx_macb_dma_memory, rx)) &&
        write_reg(runtime, TX_QUEUE, runtime->dma_base + offsetof(struct nx_macb_dma_memory, tx)) &&
        write_reg(runtime, CONTROL, MANAGEMENT_ENABLE | RX_ENABLE | TX_ENABLE);
}

enum nx_macb_result nx_macb_start(struct nx_macb_runtime *runtime,
    const struct nx_macb_io *io, volatile struct nx_macb_dma_memory *dma,
    uint32_t dma_base, void (*barrier)(void *), const uint8_t mac[6])
{
    if (!runtime || runtime->started || !io || !io->read32 || !io->write32 ||
        !dma || ((uintptr_t)dma & 3u) || !dma_base || (dma_base & 3u) ||
        sizeof(*dma) - 1 > UINT32_MAX - dma_base || !barrier || !valid_mac(mac)) {
        return NX_MACB_INVALID;
    }
    uint32_t id;
    enum nx_macb_result result = nx_macb_identify(io, &id);
    if (result != NX_MACB_OK) {
        return result;
    }
    runtime->io = *io;
    runtime->dma = dma;
    runtime->dma_base = dma_base;
    runtime->barrier = barrier;
    runtime->carrier = false;
    runtime->config = MDC_DIV_32 | SPEED_100 | FULL_DUPLEX;
    if (!write_reg(runtime, CONTROL, 0) || !write_reg(runtime, INTERRUPT_DISABLE, UINT32_MAX)) {
        return NX_MACB_IO_ERROR;
    }
    result = wait_tx_stop(runtime);
    if (result != NX_MACB_OK) {
        return result;
    }
    if (!write_reg(runtime, CONFIG, runtime->config) ||
        !write_reg(runtime, CONTROL, MANAGEMENT_ENABLE)) {
        return NX_MACB_IO_ERROR;
    }
    result = find_phy(runtime);
    if (result != NX_MACB_OK) {
        write_reg(runtime, CONTROL, 0);
        return result;
    }
    if (!init_rings(runtime) || !configure_mac(runtime, mac)) {
        write_reg(runtime, CONTROL, 0);
        return NX_MACB_IO_ERROR;
    }
    runtime->started = true;
    return NX_MACB_OK;
}

static enum nx_macb_result phy_settings(struct nx_macb_runtime *runtime, bool *up, uint32_t *bits)
{
    uint16_t status, control;
    /* A first read clears the PHY's latched low link indication. */
    enum nx_macb_result result = phy_read(runtime, PHY_STATUS, &status);
    if (result == NX_MACB_OK) {
        result = phy_read(runtime, PHY_STATUS, &status);
    }
    if (result != NX_MACB_OK || !(status & PHY_LINK)) {
        return result;
    }
    result = phy_read(runtime, PHY_CONTROL, &control);
    if (result != NX_MACB_OK) {
        return result;
    }
    if (!(control & PHY_AUTO_NEGOTIATION)) {
        *bits = (control & PHY_FORCE_100 ? SPEED_100 : 0) |
            (control & PHY_FORCE_FULL ? FULL_DUPLEX : 0);
        *up = true;
        return NX_MACB_OK;
    }
    if (!(status & PHY_NEGOTIATION_DONE)) {
        return NX_MACB_OK;
    }
    uint16_t mode;
    result = phy_read(runtime, PHY_MODE, &mode);
    if (result != NX_MACB_OK) {
        return result;
    }
    switch (mode & PHY_MODE_MASK) {
    case PHY_100_FULL: *bits = SPEED_100 | FULL_DUPLEX; break;
    case PHY_100_HALF: *bits = SPEED_100; break;
    case PHY_10_FULL: *bits = FULL_DUPLEX; break;
    case PHY_10_HALF: *bits = 0; break;
    default: return NX_MACB_OK;
    }
    *up = true;
    return NX_MACB_OK;
}

enum nx_macb_result nx_macb_link(struct nx_macb_runtime *runtime, bool *up)
{
    if (!runtime || !up) {
        return NX_MACB_INVALID;
    }
    *up = false;
    runtime->carrier = false;
    if (!runtime->started) {
        return NX_MACB_INVALID;
    }
    bool linked = false;
    uint32_t bits = 0;
    enum nx_macb_result result = phy_settings(runtime, &linked, &bits);
    if (result != NX_MACB_OK || !linked) {
        return result;
    }
    uint32_t config = (runtime->config & ~(uint32_t)(SPEED_100 | FULL_DUPLEX)) | bits;
    if (config != runtime->config) {
        result = wait_tx_stop(runtime);
        if (result != NX_MACB_OK) {
            return result;
        }
        if (!write_reg(runtime, CONFIG, config)) {
            return NX_MACB_IO_ERROR;
        }
        runtime->config = config;
    }
    runtime->carrier = true;
    *up = true;
    return NX_MACB_OK;
}

int nx_macb_send(void *context, const uint8_t *frame, size_t size)
{
    struct nx_macb_runtime *runtime = context;
    if (!runtime || !runtime->started || !runtime->carrier || !frame ||
        size < ETHERNET_HEADER || size > NX_MACB_FRAME_MAX) {
        return 0;
    }
    unsigned index = runtime->tx_next;
    if (!(runtime->dma->tx[index].control & NX_MACB_TX_USED)) {
        return 0;
    }
    dma_barrier(runtime);
    struct nx_macb_descriptor descriptor;
    if (!nx_macb_tx_prepare(&descriptor, tx_address(runtime, index), size,
                            index + 1 == NX_MACB_TX_SLOTS)) {
        return 0;
    }
    for (size_t byte = 0; byte < size; ++byte) {
        runtime->dma->tx_buffer[index][byte] = frame[byte];
    }
    runtime->dma->tx[index].address = descriptor.address;
    dma_barrier(runtime);
    runtime->dma->tx[index].control = descriptor.control & ~NX_MACB_TX_USED;
    dma_barrier(runtime);
    runtime->tx_next = (index + 1) % NX_MACB_TX_SLOTS;
    if (!write_reg(runtime, CONTROL, MANAGEMENT_ENABLE | RX_ENABLE | TX_ENABLE | TX_START)) {
        nx_macb_stop(runtime);
        return 0;
    }
    return 1;
}

static void release_rx(struct nx_macb_runtime *runtime, unsigned count)
{
    dma_barrier(runtime);
    for (unsigned slot = count; slot > 0; --slot) {
        unsigned index = (runtime->rx_next + slot - 1) % NX_MACB_RX_SLOTS;
        runtime->dma->rx[index].address = rx_slot_address(runtime, index);
    }
    dma_barrier(runtime);
    runtime->rx_next = (runtime->rx_next + count) % NX_MACB_RX_SLOTS;
    if (!write_reg(runtime, RX_STATUS, RX_STATUS_CLEAR)) {
        nx_macb_stop(runtime);
    }
}

static int copy_rx(struct nx_macb_runtime *runtime, unsigned count,
                   uint8_t *frame, size_t capacity, size_t raw_length)
{
    if (raw_length < FCS_BYTES + ETHERNET_HEADER || raw_length > RX_FRAME_MAX ||
        raw_length <= (count - 1) * NX_MACB_RX_BUFFER || raw_length > count * NX_MACB_RX_BUFFER ||
        raw_length - FCS_BYTES > capacity) {
        return -1;
    }
    size_t size = raw_length - FCS_BYTES;
    for (size_t first = 0; first < size; first += NX_MACB_RX_BUFFER) {
        unsigned index = (runtime->rx_next + first / NX_MACB_RX_BUFFER) % NX_MACB_RX_SLOTS;
        size_t remaining = size - first;
        size_t copy = remaining < NX_MACB_RX_BUFFER ? remaining : NX_MACB_RX_BUFFER;
        for (size_t byte = 0; byte < copy; ++byte) {
            frame[first + byte] = runtime->dma->rx_buffer[index][byte];
        }
    }
    return (int)size;
}

int nx_macb_receive(struct nx_macb_runtime *runtime, uint8_t *frame, size_t capacity)
{
    if (!runtime || !runtime->started || !frame || capacity < ETHERNET_HEADER) {
        return 0;
    }
    for (unsigned slot = 0; slot < RX_FRAME_SLOTS; ++slot) {
        unsigned index = (runtime->rx_next + slot) % NX_MACB_RX_SLOTS;
        uint32_t address = runtime->dma->rx[index].address;
        if (!(address & RX_USED)) {
            return 0;
        }
        dma_barrier(runtime);
        uint32_t control = runtime->dma->rx[index].control;
        if (address != (rx_slot_address(runtime, index) | RX_USED)) {
            /* A corrupted DMA address can no longer be trusted. */
            nx_macb_stop(runtime);
            return -1;
        }
        if ((slot == 0) != !!(control & RX_START)) {
            /* Preserve a newly started frame after a partial earlier one. */
            release_rx(runtime, slot ? slot : 1);
            return -1;
        }
        if (control & RX_END) {
            int size = copy_rx(runtime, slot + 1, frame, capacity, control & RX_LENGTH);
            release_rx(runtime, slot + 1);
            return size;
        }
    }
    release_rx(runtime, RX_FRAME_SLOTS);
    return -1;
}

void nx_macb_stop(struct nx_macb_runtime *runtime)
{
    if (!runtime || !runtime->started) {
        return;
    }
    runtime->carrier = false;
    runtime->started = false;
    write_reg(runtime, CONTROL, 0);
    dma_barrier(runtime);
}
