#include "macb_runtime.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uintptr_t base = UINT32_C(0xe0017000);

enum {
    CONTROL = 0x00,
    CONFIG = 0x04,
    NETWORK_STATUS = 0x08,
    TX_STATUS = 0x14,
    RX_QUEUE = 0x18,
    TX_QUEUE = 0x1c,
    RX_STATUS = 0x20,
    PHY_MAINTENANCE = 0x34,
    ADDRESS_LOW = 0x98,
    ADDRESS_HIGH = 0x9c,
    MODULE_ID = 0xfc,
    TX_START = 1u << 9,
    RX_USED = 1u << 0,
    RX_START = 1u << 14,
    RX_END = 1u << 15,
    PHY = 3,
    DMA = 0x60afe000u,
};

struct mock {
    uint32_t registers[64];
    uint16_t phy[32];
    unsigned barriers, kicks;
    bool link_latched_low;
};

static bool read32(void *context, uintptr_t address, uint32_t *value)
{
    struct mock *mock = context;
    assert(address >= base && address < base + 0x100u);
    *value = mock->registers[(address - base) / 4u];
    return true;
}

static bool write32(void *context, uintptr_t address, uint32_t value)
{
    struct mock *mock = context;
    assert(address >= base && address < base + 0x100u);
    unsigned offset = (unsigned)(address - base);
    if (offset == PHY_MAINTENANCE) {
        unsigned phy = (value >> 23) & 31u;
        unsigned reg = (value >> 18) & 31u;
        assert((value & UINT32_C(0xf0030000)) == UINT32_C(0x60020000));
        uint16_t response = phy == PHY ? mock->phy[reg] : UINT16_MAX;
        if (phy == PHY && reg == 1 && mock->link_latched_low) {
            mock->link_latched_low = false;
            response &= (uint16_t)~4u;
        }
        value = (value & 0xffff0000u) | response;
    } else if (offset == CONTROL && (value & TX_START)) {
        mock->kicks++;
        value &= ~(uint32_t)TX_START;
    } else if (offset == TX_STATUS || offset == RX_STATUS) {
        mock->registers[offset / 4] &= ~value;
        return true;
    }
    mock->registers[offset / 4] = value;
    return true;
}

static void barrier(void *context)
{
    ((struct mock *)context)->barriers++;
}

static void inject_rx(struct nx_macb_dma_memory *dma, unsigned index, uint32_t control)
{
    assert(!(dma->rx[index].address & RX_USED));
    dma->rx[index].control = control;
    dma->rx[index].address |= RX_USED;
}

int main(void)
{
    struct mock mock = {0};
    struct nx_macb_runtime runtime = {0};
    struct nx_macb_dma_memory dma = {0};
    struct nx_macb_io io = {&mock, read32, write32};
    const uint8_t mac[6] = {0x02, 0x12, 0x23, 0x34, 0x45, 0x56};
    mock.registers[MODULE_ID / 4] = 0x00010000u;
    mock.registers[NETWORK_STATUS / 4] = 4;
    mock.phy[0] = 0x1000;
    mock.phy[1] = 0x7820;
    mock.phy[2] = 0x0181;
    mock.phy[3] = 0xb8b1;
    mock.phy[17] = 0x2008; /* Negotiated 10 Mb/s full duplex. */

    assert(nx_macb_start(&runtime, &io, &dma, UINT32_MAX - 3, barrier, mac) == NX_MACB_INVALID);
    assert(nx_macb_start(&runtime, &io, &dma, DMA, barrier, mac) == NX_MACB_OK);
    assert(runtime.phy == PHY && mock.barriers == 1);
    assert(mock.registers[RX_QUEUE / 4] == DMA + offsetof(struct nx_macb_dma_memory, rx));
    assert(mock.registers[TX_QUEUE / 4] == DMA + offsetof(struct nx_macb_dma_memory, tx));
    assert(mock.registers[ADDRESS_LOW / 4] == 0x34231202u);
    assert(mock.registers[ADDRESS_HIGH / 4] == 0x5645u);
    assert(mock.registers[CONTROL / 4] == 0x1c);

    uint8_t frame[NX_MACB_FRAME_MAX];
    memset(frame, 0xa5, sizeof frame);
    bool up;
    assert(nx_macb_link(&runtime, &up) == NX_MACB_OK && !up);
    assert(nx_macb_send(&runtime, frame, 60) == 0);
    mock.phy[1] |= 4;
    mock.link_latched_low = true;
    assert(nx_macb_link(&runtime, &up) == NX_MACB_OK && up);
    assert(mock.registers[CONFIG / 4] == 0x802);
    assert(nx_macb_send(&runtime, frame, sizeof frame) == 1);
    assert(mock.kicks == 1 && !memcmp(frame, dma.tx_buffer[0], sizeof frame));
    assert(dma.tx[0].control == (0x8000u | sizeof frame));
    assert(nx_macb_send(&runtime, frame, 60) == 1);
    assert(dma.tx[1].control == 0x4000803cu);
    assert(mock.kicks == 2 && nx_macb_send(&runtime, frame, 60) == 0);
    dma.tx[0].control |= NX_MACB_TX_USED;
    assert(nx_macb_send(&runtime, frame, 60) == 1 && mock.kicks == 3);

    unsigned last = NX_MACB_RX_SLOTS - 1;
    runtime.rx_next = last;
    memset(dma.rx_buffer[last], 0x12, NX_MACB_RX_BUFFER);
    memset(dma.rx_buffer[0], 0x34, NX_MACB_RX_BUFFER);
    inject_rx(&dma, last, RX_START);
    assert(nx_macb_receive(&runtime, frame, sizeof frame) == 0);
    assert(dma.rx[last].address & RX_USED);
    inject_rx(&dma, 0, RX_END | 144);
    assert(nx_macb_receive(&runtime, frame, sizeof frame) == 140);
    assert(frame[0] == 0x12 && frame[127] == 0x12 && frame[128] == 0x34 && frame[139] == 0x34);
    assert(frame[140] == 0xa5 && runtime.rx_next == 1);
    assert(!(dma.rx[last].address & RX_USED) && !(dma.rx[0].address & RX_USED));

    inject_rx(&dma, 1, RX_START);
    inject_rx(&dma, 2, RX_START | RX_END | 64);
    assert(nx_macb_receive(&runtime, frame, sizeof frame) == -1);
    assert(nx_macb_receive(&runtime, frame, sizeof frame) == 60);
    inject_rx(&dma, 3, RX_START | RX_END | 64);
    assert(nx_macb_receive(&runtime, frame, 59) == -1);
    assert(!(dma.rx[3].address & RX_USED));
    inject_rx(&dma, 4, RX_START | RX_END | 64);
    dma.rx[4].address ^= 4u;
    assert(nx_macb_receive(&runtime, frame, sizeof frame) == -1);
    assert(!runtime.started && !runtime.carrier && mock.registers[CONTROL / 4] == 0);

    mock.phy[3] = 0xb881;
    assert(nx_macb_start(&runtime, &io, &dma, DMA, barrier, mac) == NX_MACB_UNKNOWN_ID);
    assert(!mock.registers[CONTROL / 4]);
    mock.phy[3] = 0xb8b1;
    mock.registers[TX_STATUS / 4] = 8;
    assert(nx_macb_start(&runtime, &io, &dma, DMA, barrier, mac) == NX_MACB_DMA_TIMEOUT);
    assert(!mock.registers[CONTROL / 4]);
    mock.registers[TX_STATUS / 4] = 0;
    mock.registers[NETWORK_STATUS / 4] = 0;
    assert(nx_macb_start(&runtime, &io, &dma, DMA, barrier, mac) == NX_MACB_MDIO_TIMEOUT);
    assert(!mock.registers[CONTROL / 4]);
    puts("MACB runtime PHY, TX backpressure, RX wrap, ownership and failure tests passed");
}
