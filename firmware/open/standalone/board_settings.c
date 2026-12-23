#include "board_settings.h"
#include "board.h"
#include "board_eth.h"
#include "../settings/nor.h"

enum {
    FLASH_BASE = 0x40000000,
    APP_HEADER = 0x140000,
    APP_START = FLASH_BASE + APP_HEADER + 0x80,
    APP_LIMIT = FLASH_BASE + NX_STORE_NOR_BANK0,
    AHB_TICKS_PER_MS = 74957,
};

extern const uint8_t __runtime_load[], __runtime_start[], __runtime_end[], __stack_bottom[];

static const volatile uint32_t *const ahb_counter = (const volatile uint32_t *)UINT32_C(0xffff0230);
static struct nx_store_nor nor;
static struct nx_store_io io;
static struct {
    uint32_t start, start_ahb, elapsed_ms, elapsed_ahb;
    bool new_command, use_ahb;
} timing;

static uint16_t flash_read(void *context, unsigned offset)
{
    (void)context;
    return *(const volatile uint16_t *)(uintptr_t)(FLASH_BASE + offset);
}

static void flash_write(void *context, unsigned offset, uint16_t value)
{
    (void)context;
    *(volatile uint16_t *)(uintptr_t)(FLASH_BASE + offset) = value;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
    timing.new_command = true;
}

static uint32_t flash_millis(void *context)
{
    /* The Ethernet time counter can jump while a word is being programmed.
     * The shortest NOR deadline is 12 ms and needs a continuous counter. */
    uint32_t ahb = *ahb_counter;
    uint32_t now = timing.use_ahb ? ahb : nx_board_millis(context);
    if (timing.new_command) {
        timing.new_command = false;
        timing.start = now;
        timing.start_ahb = ahb;
    }
    timing.elapsed_ahb = ahb - timing.start_ahb;
    uint32_t elapsed = now - timing.start;
    timing.elapsed_ms = timing.use_ahb ? elapsed / AHB_TICKS_PER_MS : elapsed;
    return timing.elapsed_ms;
}

static void service(void *context)
{
    (void)context;
    nx_board_service();
}

static uint32_t header(unsigned offset)
{
    uint32_t low = flash_read(NULL, APP_HEADER + offset);
    uint32_t high = flash_read(NULL, APP_HEADER + offset + 2);
    return low | high << 16;
}

static bool application_owns_banks(void)
{
    uint32_t size = header(0x24);
    uintptr_t run = (uintptr_t)__runtime_start;
    uintptr_t end = (uintptr_t)__runtime_end;
    uintptr_t load = (uintptr_t)__runtime_load;
    if (header(0x10) != 36 || header(0x18) != 2 || header(0x20) != APP_START ||
        !size || size > APP_LIMIT - APP_START || (size & 3u) ||
        load < APP_START || load > APP_START + size ||
        run < UINT32_C(0x60008000) || end > (uintptr_t)__stack_bottom || run >= end ||
        end - run > APP_START + size - load) return false;
    return true;
}

static const char *protection_text(enum nx_store_nor_protection state)
{
    switch (state) {
    case NX_STORE_NOR_UNPROTECTED: return "unprotected";
    case NX_STORE_NOR_PROTECTED: return "protected";
    default: return "unknown";
    }
}

static void report_probe(void)
{
    if (nor.probe != NX_STORE_NOR_PROBE_BAD_BUS && nor.probe != NX_STORE_NOR_PROBE_CHIP_ID) {
        nx_board_log("SETTINGS NOR S71=");
        nx_board_log(protection_text(nor.protection[0]));
        nx_board_log(" S72=");
        nx_board_log(protection_text(nor.protection[1]));
        nx_board_log("\r\n");
    }
    switch (nor.probe) {
    case NX_STORE_NOR_PROBE_OK: break;
    case NX_STORE_NOR_PROBE_BAD_BUS:
        nx_board_log("SETTINGS NOR probe failed: bus callbacks\r\n");
        break;
    case NX_STORE_NOR_PROBE_CHIP_ID:
        nx_board_log("SETTINGS NOR probe failed: S29GL064N device ID\r\n");
        break;
    case NX_STORE_NOR_PROBE_CFI:
        nx_board_log("SETTINGS NOR probe failed: CFI signature or geometry\r\n");
        break;
    case NX_STORE_NOR_PROBE_PROTECTION:
        nx_board_log("SETTINGS NOR probe failed: sector protection\r\n");
        break;
    }
}

bool nx_board_settings_init(void)
{
    if (io.context) return nor.available;
    /* A NOR operation makes the entire chip temporarily unreadable,
     * including the loader and interrupt vectors. _start enters masked
     * supervisor mode and copies all runtime instructions into SDRAM. */
    uintptr_t here = (uintptr_t)nx_board_settings_init;
    uint32_t cpsr;
    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    if ((cpsr & 0xdfu) != 0xd3u) {
        nx_board_log("SETTINGS NOR probe failed: CPU mode or IRQ/FIQ mask\r\n");
        return false;
    }
    if (here < (uintptr_t)__runtime_start || here >= (uintptr_t)__runtime_end) {
        nx_board_log("SETTINGS NOR probe failed: runtime outside SDRAM\r\n");
        return false;
    }
    if (!application_owns_banks()) {
        nx_board_log("SETTINGS NOR probe failed: application header or image bounds\r\n");
        return false;
    }
    if (!nx_board_clock_init()) {
        nx_board_log("SETTINGS NOR probe failed: board clock\r\n");
        return false;
    }
    uint32_t first = *ahb_counter;
    for (unsigned i = 0; i < 64; ++i) {
        if (*ahb_counter == first) continue;
        timing.use_ahb = true;
        break;
    }

    const struct nx_store_nor_bus bus = {
        .read = flash_read,
        .write = flash_write,
        .millis = flash_millis,
        .service = service,
    };
    bool opened = nx_store_nor_open(&nor, &bus, &io);
    report_probe();
    if (!opened) return false;
    if (!application_owns_banks()) {
        nx_board_log("SETTINGS NOR probe failed: application header after read-array reset\r\n");
        nor.available = false;
    }
    return nor.available;
}

enum nx_store_result nx_board_settings_load(void *bytes, size_t capacity, size_t *size)
{
    if (!nor.available) return NX_STORE_IO_ERROR;
    return nx_store_load(&io, bytes, capacity, size);
}

static void report_number(const char *label, unsigned value)
{
    static const char digits[] = "0123456789abcdef";
    char text[] = "0x00000000\r\n";
    for (unsigned i = 0; i < 8; ++i) text[9 - i] = digits[(value >> (4 * i)) & 15u];
    nx_board_log(label);
    nx_board_log(text);
}

static void report_write_failure(enum nx_store_result result)
{
    if (nor.fault == NX_STORE_NOR_FAULT_NONE) {
        report_number("SETTINGS NOR journal result=", result);
        return;
    }

    nx_board_log(nor.available ? "SETTINGS NOR failed " : "SETTINGS NOR disabled after ");
    nx_board_log(nor.operation == NX_STORE_NOR_ERASE ? "erase: " : "program: ");
    switch (nor.fault) {
    case NX_STORE_NOR_FAULT_BITS: nx_board_log("preflight 0-to-1"); break;
    case NX_STORE_NOR_FAULT_VERIFY: nx_board_log("word readback"); break;
    case NX_STORE_NOR_FAULT_DQ5: nx_board_log("DQ5"); break;
    case NX_STORE_NOR_FAULT_DEADLINE: nx_board_log("deadline"); break;
    case NX_STORE_NOR_FAULT_POLL_LIMIT: nx_board_log("poll limit"); break;
    default: break;
    }
    report_number(" offset=", nor.fault_offset);
    if (nor.fault == NX_STORE_NOR_FAULT_DEADLINE) {
        report_number("SETTINGS NOR elapsed_ms=", timing.elapsed_ms);
        report_number("SETTINGS NOR elapsed_ahb_ticks=", timing.elapsed_ahb);
    }
}

enum nx_store_result nx_board_settings_save(const void *bytes, size_t size)
{
    if (!nor.available) {
        /* A UART capture may start after the write that retired the backend. */
        if (nor.fault != NX_STORE_NOR_FAULT_NONE) report_write_failure(NX_STORE_IO_ERROR);
        return NX_STORE_IO_ERROR;
    }
    nor.fault = NX_STORE_NOR_FAULT_NONE;
    enum nx_store_result result = nx_store_save(&io, bytes, size);
    if (result != NX_STORE_OK) report_write_failure(result);
    return result;
}
