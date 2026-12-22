#include "board_eth.h"
#include "board.h"
#include "../platform/macb_runtime.h"

static const uintptr_t eth_counter = UINT32_C(0xe001b020);

enum {
    CTR_FRACTION_BITS = 25,
    CTR_FRACTION_MASK = (1u << CTR_FRACTION_BITS) - 1,
    CTR_PROBE_LIMIT = 1024,
};

static uintptr_t active_counter;
static uint32_t counter_last, milliseconds, fractional_milliseconds;

static uint32_t mmio_read(uintptr_t address)
{
    return *(const volatile uint32_t *)address;
}

static bool probe_counter(uintptr_t counter, uint32_t one_second)
{
    uint32_t first = mmio_read(counter);
    for (unsigned poll = 0; poll < CTR_PROBE_LIMIT; ++poll) {
        uint32_t current = mmio_read(counter);
        uint32_t delta = current - first;
        if (delta && delta < one_second) {
            counter_last = current;
            active_counter = counter;
            return true;
        }
    }
    return false;
}

#ifdef NX_BOARD_ETHERNET
static const uintptr_t ahb_counter = UINT32_C(0xffff0230);
enum { AHB_HZ = 74956800 };

static void drain_writes(void *context)
{
    (void)context;
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

static bool start_ahb_counter(void)
{
    /* The original application starts this free-running AHB counter at
     * 0x602262ec–0x60226308. The separate interrupt timer stays unused. */
    *(volatile uint32_t *)UINT32_C(0xffff0204) = 0x1000;
    *(volatile uint32_t *)ahb_counter = 0;
    *(volatile uint32_t *)UINT32_C(0xffff0200) = 0x1000;
    drain_writes(NULL);
    return probe_counter(ahb_counter, AHB_HZ);
}
#endif

bool nx_board_clock_init(void)
{
    if (active_counter || probe_counter(eth_counter, 1u << CTR_FRACTION_BITS))
        return true;
#ifdef NX_BOARD_ETHERNET
    return start_ahb_counter();
#else
    return false;
#endif
}

uint32_t nx_board_millis(void *context)
{
    (void)context;
    if (!active_counter) {
        return 0;
    }
    uint32_t current = mmio_read(active_counter);
    /* Unsigned subtraction handles one rollover between reads. */
    uint32_t delta = current - counter_last;
    counter_last = current;
    uint64_t scaled = (uint64_t)delta * 1000u + fractional_milliseconds;
#ifdef NX_BOARD_ETHERNET
    if (active_counter == ahb_counter) {
        /* Rate measured by the V1.4 clock diagnostic. */
        if (scaled >= AHB_HZ) {
            uint32_t elapsed = (uint32_t)(scaled / AHB_HZ);
            milliseconds += elapsed;
            scaled -= (uint64_t)elapsed * AHB_HZ;
        }
        fractional_milliseconds = (uint32_t)scaled;
        return milliseconds;
    }
#endif
    /* ctrEth is the candidate 7.25 fixed-point seconds register. */
    fractional_milliseconds = (uint32_t)scaled & CTR_FRACTION_MASK;
    milliseconds += (uint32_t)(scaled >> CTR_FRACTION_BITS);
    return milliseconds;
}

#ifdef NX_BOARD_ETHERNET

static const uintptr_t macb_base = UINT32_C(0xe0017000);
static const uintptr_t soc_reset = UINT32_C(0xe0007000);
static volatile uint32_t *const gpio = (volatile uint32_t *)UINT32_C(0xffff0400);

#ifndef NX_BOARD_ETH_DMA_BASE
#define NX_BOARD_ETH_DMA_BASE UINT32_C(0x00514000)
#endif

enum {
    RESET_ASSERT = 0x20,
    RESET_RELEASE = 0x24,
    MACB_RESET = 0x100,
    PHY_RESET_PIN = 1u << 3,
    PHY_RESET_MS = 10,
    PHY_RESET_POLL_LIMIT = 1u << 20,
    GPIO_DIRECTION = 0x00 / 4,
    GPIO_OUTPUT = 0x04 / 4,
    GPIO_SET = 0x08 / 4,
    GPIO_CLEAR = 0x0c / 4,
    MACB_NETWORK_STATUS = 0x08,
    MACB_MANAGEMENT_IDLE = 1u << 2,
    MACB_TX_STATUS = 0x14,
    MACB_TX_COMPLETE = 1u << 5,
    MACB_PHY_MAINTENANCE = 0x34,
    MACB_USRIO = 0xc0,
    MACB_MODULE_ID = 0xfc,
    MDIO_SERVICE_INTERVAL = 16,
    CP15_MMU = 1u << 0,
    CP15_DATA_CACHE = 1u << 2,
};

/* H03's Ethernet queues were in AHB1 non-cached (console-os-mseg.log). The
 * trial allocation is exclusive to standalone Ethernet after loader handoff. */
_Static_assert(!(NX_BOARD_ETH_DMA_BASE & 31u) && NX_BOARD_ETH_DMA_BASE >= UINT32_C(0x00510000) &&
               NX_BOARD_ETH_DMA_BASE <= UINT32_C(0x00517c00) - sizeof(struct nx_macb_dma_memory),
               "Ethernet DMA memory must fit the uncached AHB1 allocation window");

static struct nx_macb_runtime ethernet;
static bool first_tx_queued, first_tx_completed, first_rx_received, rx_error_reported;
static bool link_polling;
static unsigned link_wait_polls;

#ifdef NX_BOARD_ETH_MAC
_Static_assert((uint64_t)NX_BOARD_ETH_MAC > 0 && (uint64_t)NX_BOARD_ETH_MAC < (UINT64_C(1) << 48),
               "NX_BOARD_ETH_MAC must encode a nonzero six-byte hexadecimal MAC address");
_Static_assert(!((uint64_t)NX_BOARD_ETH_MAC & (UINT64_C(1) << 40)),
               "NX_BOARD_ETH_MAC must be a unicast address");

static bool read_board_mac(uint8_t mac[6])
{
    const uint64_t configured_mac = NX_BOARD_ETH_MAC;
    for (unsigned byte = 0; byte < 6; ++byte) {
        mac[byte] = (uint8_t)(configured_mac >> ((5 - byte) * 8));
    }
    nx_board_log("LAN MAC source: override\r\n");
    return true;
}
#else
static bool read_board_mac(uint8_t mac[6])
{
    /* Bootloader 6856 stores the interface-zero Ethernet address in the
     * NOR PersParam sector. Stale records have a zero marker. Key MAC0 is
     * stored as the little-endian word 0x4d414330, then six wire-order bytes. */
    enum { PARAM_BYTES = 0x10000, HEADER_BYTES = 28, RECORD_BYTES = 20 };
    const volatile uint32_t *const sector = (const volatile uint32_t *)UINT32_C(0x40010000);
    if (sector[0] != UINT32_C(0x80808080) || sector[1] != PARAM_BYTES || sector[2] != PARAM_BYTES ||
        sector[4] != UINT32_C(0x73726550) || sector[5] != UINT32_C(0x61726150) ||
        sector[6] != UINT32_C(0x0000006d)) return false;

    uint32_t low = 0, high = 0;
    for (unsigned offset = HEADER_BYTES; offset < PARAM_BYTES;) {
        const volatile uint32_t *record = sector + offset / 4;
        uint32_t marker = record[0];
        if (marker == UINT32_MAX) break;
        unsigned remaining = PARAM_BYTES - offset;
        if ((marker && marker != UINT32_C(0x08080808)) || remaining < RECORD_BYTES) return false;

        unsigned size = record[1], value_size = record[2], key_size = record[4];
        if (size < RECORD_BYTES || size > remaining || (size & 3u) ||
            key_size > size - RECORD_BYTES || value_size > size - RECORD_BYTES - key_size) return false;

        if (marker && key_size == 4 && record[5] == UINT32_C(0x4d414330)) {
            if (value_size != 6 || (low | high)) return false;
            low = record[6];
            high = record[7] & UINT16_MAX;
            /* The multicast bit also rejects the all-ones broadcast address. */
            if (!(low | high) || (low & 1u)) return false;
        }
        offset += size;
    }
    if (!(low | high)) return false;
    for (unsigned byte = 0; byte < 4; ++byte) mac[byte] = (uint8_t)(low >> (byte * 8));
    mac[4] = (uint8_t)high;
    mac[5] = (uint8_t)(high >> 8);
    nx_board_log("LAN MAC source: factory MAC0\r\n");
    return true;
}
#endif

static void log_word(const char *label, uint32_t value)
{
    static const char digits[] = "0123456789abcdef";
    char line[11] = "00000000\r\n";
    for (unsigned index = 0; index < 8; ++index) {
        line[7 - index] = digits[value & 15u];
        value >>= 4;
    }
    nx_board_log(label);
    nx_board_log(line);
}

static bool direct_dma_mapping(void)
{
    uint32_t cpu_control;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(cpu_control));
    /* Accept only a direct, uncached CPU handoff for the AHB SRAM mapping. */
    return !(cpu_control & (CP15_MMU | CP15_DATA_CACHE));
}

static bool macb_address(uintptr_t address)
{
    return address >= macb_base && address < macb_base + 0x100 && !(address & 3u);
}

static bool read_macb(void *context, uintptr_t address, uint32_t *value)
{
    (void)context;
    if (!macb_address(address)) {
        return false;
    }
    *value = mmio_read(address);
    if (link_polling) {
        /* Service audio and keys between PHY reads and during a busy
         * wait. These callbacks do not dispatch network work. */
        bool service = address == macb_base + MACB_PHY_MAINTENANCE;
        if (address == macb_base + MACB_NETWORK_STATUS &&
            !(*value & MACB_MANAGEMENT_IDLE)) {
            service = ++link_wait_polls == MDIO_SERVICE_INTERVAL;
        }
        if (service) {
            link_wait_polls = 0;
            nx_board_service();
        }
    }
    return true;
}

static bool write_macb(void *context, uintptr_t address, uint32_t value)
{
    if (!macb_address(address)) {
        return false;
    }
    *(volatile uint32_t *)address = value;
    drain_writes(context);
    return true;
}

static void reset_delay(void)
{
    drain_writes(NULL);
    for (unsigned count = 0; count < 100; ++count) {
        __asm__ volatile("nop");
    }
}

static void reset_mac(void)
{
    /* Original startup sequence at 0x6003eea4 and 0x60226238. Board clock
     * and MII/RMII pin routing must already be correct at loader handoff. */
    *(volatile uint32_t *)(soc_reset + RESET_ASSERT) = MACB_RESET;
    reset_delay();
    *(volatile uint32_t *)(soc_reset + RESET_RELEASE) = MACB_RESET;
    reset_delay();
}

static bool wait_phy_ms(uint32_t duration)
{
    drain_writes(NULL);
    uint32_t start = nx_board_millis(NULL);
    /* A whole additional millisecond covers the clock's reporting granularity. */
    for (unsigned poll = 0; poll < PHY_RESET_POLL_LIMIT; ++poll) {
        if (nx_board_millis(NULL) - start > duration) {
            return true;
        }
    }
    return false;
}

static bool reset_phy(void)
{
    if (mmio_read(UINT32_C(0xe0000044)) != 0x17) {
        nx_board_log("LAN unavailable: unverified PHY reset pin\r\n");
        return false;
    }
    /* H03 0x6019a540 selects (type 4, pin 3). The lookup at 0x601106c0
     * matches the pin number at +0x10 that the driver uses directly.
     * The reset pulse at 0x6019a58c–0x6019a610 is active low. */
    gpio[GPIO_OUTPUT] = PHY_RESET_PIN;
    gpio[GPIO_CLEAR] = PHY_RESET_PIN;
    bool asserted = wait_phy_ms(PHY_RESET_MS);
    gpio[GPIO_SET] = PHY_RESET_PIN;
    bool settled = wait_phy_ms(PHY_RESET_MS);
    if (!asserted || !settled) {
        nx_board_log("LAN unavailable: PHY reset timing expired\r\n");
        return false;
    }
    /* H03 probes the PHY on MDIO after releasing reset. The GPIO
     * readback is useful diagnostic context, not a PHY identifier. */
    if ((gpio[GPIO_DIRECTION] & PHY_RESET_PIN) || !(gpio[GPIO_SET] & PHY_RESET_PIN)) {
        log_word("LAN: GPIO direction 0x", gpio[GPIO_DIRECTION]);
        log_word("LAN: GPIO levels 0x", gpio[GPIO_SET]);
        nx_board_log("LAN: GPIO3 release unconfirmed, checking MDIO\r\n");
    } else {
        nx_board_log("LAN: PHY GPIO3 reset released\r\n");
    }
    return true;
}

static void report_phy(const struct nx_macb_io *io)
{
    /* Recovery uses status register 1 to detect responders. Keep a
     * separate ID check before enabling DMA on the standalone board. */
    uint32_t zero = 0, ones = 0;
    for (unsigned phy = 0; phy < 32; ++phy) {
        uint16_t status, high, low;
        if (nx_macb_phy_read(io, phy, 1, NX_MACB_MDIO_POLL_MAX, &status) != NX_MACB_OK)
            break;
        if (!status) ++zero;
        else if (status == UINT16_MAX) ++ones;
        else {
            log_word("LAN: MDIO address/status 0x", (phy << 16) | status);
            if (nx_macb_phy_read(io, phy, 2, NX_MACB_MDIO_POLL_MAX, &high) == NX_MACB_OK &&
                nx_macb_phy_read(io, phy, 3, NX_MACB_MDIO_POLL_MAX, &low) == NX_MACB_OK)
                log_word("LAN: MDIO ID 0x", (uint32_t)high << 16 | low);
        }
    }
    log_word("LAN: MDIO zero/ffff counts 0x", (zero << 16) | ones);
}

bool nx_board_eth_init(uint8_t mac[6])
{
    if (!mac || !nx_board_clock_init()) {
        nx_board_log("LAN unavailable: hardware clocks did not advance\r\n");
        return false;
    }
    if (active_counter == ahb_counter) nx_board_log("LAN clock: AHB counter active\r\n");
    if (!direct_dma_mapping()) {
        nx_board_log("LAN unavailable: direct uncached SRAM mapping required\r\n");
        return false;
    }
    if (!read_board_mac(mac)) {
        nx_board_log("LAN unavailable: invalid factory MAC0\r\n");
        return false;
    }
    if (ethernet.started) {
        return true;
    }
    const struct nx_macb_io io = {NULL, read_macb, write_macb};
    uint32_t module_id;
    if (nx_macb_identify(&io, &module_id) != NX_MACB_OK) {
        log_word("LAN unavailable: invalid MACB module ID 0x", mmio_read(macb_base + MACB_MODULE_ID));
        return false;
    }
    log_word("LAN: MACB module ID 0x", module_id);
    unsigned clock_status = nx_eth_clock_start();
    if (clock_status != 1) {
        log_word("LAN unavailable: DCO2 status 0x", clock_status);
        return false;
    }
    log_word("LAN: DCO2 rate register 0x", mmio_read(UINT32_C(0xe00072c0)));
    if (!reset_phy()) {
        return false;
    }
    reset_mac();
    log_word("LAN: MACB USRIO 0x", mmio_read(macb_base + MACB_USRIO));
    volatile struct nx_macb_dma_memory *dma =
        (volatile struct nx_macb_dma_memory *)(uintptr_t)NX_BOARD_ETH_DMA_BASE;
    enum nx_macb_result result = nx_macb_start(&ethernet, &io, dma,
        NX_BOARD_ETH_DMA_BASE, drain_writes, mac);
    for (unsigned retry = 0; result == NX_MACB_UNKNOWN_ID && retry < 3; ++retry) {
        if (!wait_phy_ms(100)) break;
        result = nx_macb_start(&ethernet, &io, dma, NX_BOARD_ETH_DMA_BASE, drain_writes, mac);
    }
    if (result != NX_MACB_OK) {
        if (result == NX_MACB_UNKNOWN_ID) {
            report_phy(&io);
            nx_board_log("LAN unavailable: DM9161B PHY not found on MDIO\r\n");
        } else if (result == NX_MACB_MDIO_TIMEOUT) {
            nx_board_log("LAN unavailable: MACB MDIO timed out\r\n");
        } else {
            log_word("LAN unavailable: MACB startup status 0x", result);
        }
        return false;
    }
    log_word("LAN: DM9161B PHY address 0x", ethernet.phy);
    uint16_t id1, id2;
    if (nx_macb_phy_read(&io, ethernet.phy, 2, NX_MACB_MDIO_POLL_MAX, &id1) == NX_MACB_OK &&
        nx_macb_phy_read(&io, ethernet.phy, 3, NX_MACB_MDIO_POLL_MAX, &id2) == NX_MACB_OK) {
        log_word("LAN: PHY ID 0x", (uint32_t)id1 << 16 | id2);
    }
    return true;
}

bool nx_board_link(void)
{
    if (!ethernet.started) {
        return false;
    }
    static uint32_t next_poll;
    static bool polled;
    static enum nx_macb_result last_result;
    uint32_t now = nx_board_millis(NULL);
    if (!polled || (int32_t)(now - next_poll) >= 0) {
        bool was_up = ethernet.carrier;
        bool up;
        link_wait_polls = 0;
        link_polling = true;
        enum nx_macb_result result = nx_macb_link(&ethernet, &up);
        link_polling = false;
        if (result == NX_MACB_OK && (!polled || up != was_up || last_result != NX_MACB_OK)) {
            nx_board_log(up ? "LAN: PHY link up\r\n" : "LAN: PHY link down\r\n");
        } else if (result != NX_MACB_OK && (!polled || result != last_result)) {
            log_word("LAN: PHY link check failed with status 0x", result);
        }
        last_result = result;
        if (first_tx_queued && !first_tx_completed &&
            (mmio_read(macb_base + MACB_TX_STATUS) & MACB_TX_COMPLETE)) {
            nx_board_log("LAN: MACB completed first TX\r\n");
            first_tx_completed = true;
        }
        next_poll = now + 250u;
        polled = true;
    }
    return ethernet.carrier;
}

int nx_board_transmit(void *context, const uint8_t *frame, size_t size)
{
    (void)context;
    int result = nx_macb_send(&ethernet, frame, size);
    if (result && !first_tx_queued) {
        nx_board_log("LAN: first TX queued\r\n");
        first_tx_queued = true;
    }
    return result;
}

int nx_board_receive(uint8_t *frame, size_t capacity)
{
    int result = nx_macb_receive(&ethernet, frame, capacity);
    if (result > 0 && !first_rx_received) {
        nx_board_log("LAN: first RX frame received\r\n");
        first_rx_received = true;
    } else if (result < 0 && (!rx_error_reported || !ethernet.started)) {
        nx_board_log(ethernet.started ? "LAN: first invalid RX frame discarded\r\n" :
            "LAN unavailable: MACB halted after RX DMA fault\r\n");
        rx_error_reported = true;
    }
    return result;
}

#else

bool nx_board_eth_init(uint8_t mac[6])
{
    (void)mac;
    return false;
}

bool nx_board_link(void)
{
    return false;
}

int nx_board_transmit(void *context, const uint8_t *frame, size_t size)
{
    (void)context;
    (void)frame;
    (void)size;
    return 0;
}

int nx_board_receive(uint8_t *frame, size_t capacity)
{
    (void)frame;
    (void)capacity;
    return 0;
}

#endif
