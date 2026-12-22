#include "board.h"

enum {
    CACHE_FLAT = 0,
    CACHE_SDRAM_WT = 1,
    CP15_MMU = 1u << 0,
    CP15_D_CACHE = 1u << 2,
    CP15_I_CACHE = 1u << 12,
    CP15_CACHE_MODE = CP15_MMU | CP15_D_CACHE | CP15_I_CACHE,
    SECTION_COUNT = 4096,
    SECTION_SHIFT = 20,
    SECTION_RW = (3u << 10) | (1u << 4) | 2u,
    SECTION_CACHEABLE = 1u << 3,
    CPU_SDRAM_FIRST = 0x600,
    CPU_SDRAM_END = 0x602,
    DOMAIN0_CLIENT = 1,
};

static uint32_t identity_table[SECTION_COUNT] __attribute__((aligned(16384)));
static uint32_t flat_table, flat_domains;
static unsigned active_mode;

static uint32_t read_control(void)
{
    uint32_t control;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(control));
    return control;
}

static void write_control(uint32_t control)
{
    __asm__ volatile(
        "mcr p15, 0, %0, c1, c0, 0\n"
        "nop\n nop\n nop"
        : : "r"(control) : "memory");
}

static void set_translation(uint32_t table, uint32_t domains)
{
    __asm__ volatile(
        "mcr p15, 0, %2, c7, c10, 4\n"
        "mcr p15, 0, %0, c2, c0, 0\n"
        "mcr p15, 0, %1, c3, c0, 0\n"
        "mcr p15, 0, %2, c8, c7, 0"
        : : "r"(table), "r"(domains), "r"(0) : "memory");
}

static void invalidate_caches(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c7, 0" : : "r"(0) : "memory");
}

static void leave_write_through(uint32_t control)
{
    /* ARM926 write-through sections have no dirty cache lines. Drain
     * pending writes before changing the interpretation of addresses. */
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
    write_control((control & ~(CP15_MMU | CP15_D_CACHE)) | CP15_I_CACHE);
    invalidate_caches();
    set_translation(flat_table, flat_domains);
    active_mode = CACHE_FLAT;
}

bool nx_board_cache_profile(unsigned mode)
{
    if (mode > CACHE_SDRAM_WT) return false;

    uint32_t control = read_control();
    if (active_mode == CACHE_SDRAM_WT) {
        if (mode == CACHE_SDRAM_WT)
            return (control & CP15_CACHE_MODE) == CP15_CACHE_MODE;
        leave_write_through(control);
        return (read_control() & CP15_CACHE_MODE) == CP15_I_CACHE;
    }
    if (control & (CP15_MMU | CP15_D_CACHE)) return false;

    if (mode == CACHE_FLAT) {
        /* ARM926EJ-S TRM 4.3 allows I-cache with the MMU off. */
        if (!(control & CP15_I_CACHE)) {
            __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" : : "r"(0) : "memory");
            write_control(control | CP15_I_CACHE);
        }
        return (read_control() & CP15_CACHE_MODE) == CP15_I_CACHE;
    }

    /* Keep identity addresses, including the executing code and stack.
     * Ethernet uses AHB1 and the AV DMA SDRAM buffer starts at 0x60200000.
     * Those DMA windows and all MMIO stay strongly ordered (C=B=0).
     * The CPU's SDRAM uses write-through (C=1, B=0) for reversible tests. */
    for (unsigned i = 0; i < SECTION_COUNT; ++i)
        identity_table[i] = (i << SECTION_SHIFT) | SECTION_RW;
    for (unsigned i = CPU_SDRAM_FIRST; i < CPU_SDRAM_END; ++i)
        identity_table[i] |= SECTION_CACHEABLE;

    __asm__ volatile(
        "mrc p15, 0, %0, c2, c0, 0\n"
        "mrc p15, 0, %1, c3, c0, 0"
        : "=r"(flat_table), "=r"(flat_domains));
    invalidate_caches();
    set_translation((uint32_t)(uintptr_t)identity_table, DOMAIN0_CLIENT);
    write_control(control | CP15_CACHE_MODE);
    if ((read_control() & CP15_CACHE_MODE) != CP15_CACHE_MODE) {
        leave_write_through(read_control());
        return false;
    }
    active_mode = CACHE_SDRAM_WT;
    return true;
}

unsigned nx_board_cache_mode(void)
{
    return active_mode;
}

bool nx_board_cache_start(void)
{
    return nx_board_cache_profile(active_mode);
}
