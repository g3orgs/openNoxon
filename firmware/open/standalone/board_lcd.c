#include "../platform/noxon_lcd_bus.h"
#include "board.h"

static struct nx_lcd_bus lcd;
static struct nx_noxon_lcd_io gpio;
static unsigned light_level;
static volatile uint32_t *const light_gpio = (volatile uint32_t *)UINT32_C(0xffff0400);

static volatile uint32_t *const spi = (volatile uint32_t *)UINT32_C(0xe0003000);
static volatile uint32_t *const reset = (volatile uint32_t *)UINT32_C(0xe0007000);
static volatile uint32_t *const spi_select = (volatile uint32_t *)UINT32_C(0xe0013024);
static volatile uint32_t *const route = (volatile uint32_t *)UINT32_C(0xe0013100);

enum {
    SPI_SELECT_MASTER = 0x10, RESET_ASSERT = 0x20, RESET_RELEASE = 0x24,
    SPI_RESET = 0x800,
    SPI_CONTROL = 0x00, SPI_STATUS = 0x04, SPI_IRQ_DISABLE = 0x0c,
    SPI_ENABLE = 0x14, SPI_TIMING = 0x18, SPI_TX = 0x1c, SPI_RX = 0x20,
    SPI_TX_FULL = 1u << 3, SPI_RX_EMPTY = 1u << 4, SPI_POLL_LIMIT = 1024,
    GPIO_OUTPUT = 1, GPIO_HIGH = 2, GPIO_LOW = 3,
    LIGHT_ON = 1u << 9, LIGHT_DIM = 1u << 15,
};

static void reset_delay(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
    for (unsigned count = 0; count < 100; ++count) {
        __asm__ volatile("nop");
    }
}

static bool write_gpio(void *context, uintptr_t address, uint32_t value)
{
    (void)context;
    *(volatile uint32_t *)address = value;
    return true;
}

static bool spi_byte(void *context, uint8_t byte)
{
    (void)context;
    static unsigned sent;
    if (!(++sent & 15u)) nx_board_service();
    /* A received byte clocks out precisely one byte. Wait for it before
     * releasing the route or allowing the next write to change LCD A0. */
    for (unsigned i = 0; i < SPI_POLL_LIMIT; ++i) {
        uint32_t status = spi[SPI_STATUS / 4];
        if (!(status & SPI_RX_EMPTY)) {
            (void)*(volatile uint8_t *)&spi[SPI_RX / 4];
        } else if (!(status & SPI_TX_FULL)) {
            *route = NX_BOARD_LCD_SELECT;
            *(volatile uint8_t *)&spi[SPI_TX / 4] = byte;
            for (unsigned poll = 0; poll < SPI_POLL_LIMIT; ++poll) {
                if (!(spi[SPI_STATUS / 4] & SPI_RX_EMPTY)) {
                    (void)*(volatile uint8_t *)&spi[SPI_RX / 4];
                    *route = 0;
                    return true;
                }
            }
            *route = 0;
            return false;
        }
    }
    return false;
}

/* 90elf V1.4: firmware 6921 maps selectors ON and DIM to GPIO9 and
 * GPIO15 at 0x60325290. Its routine at 0x6009394c uses three steady
 * states. Pass through DIM when switching directly between OFF and ON. */
static void steady_backlight(unsigned percent)
{
    if (percent == light_level) return;
    if (light_level == 100) light_gpio[GPIO_LOW] = LIGHT_ON;
    if (!percent) light_gpio[GPIO_LOW] = LIGHT_DIM;
    if (!light_level) light_gpio[GPIO_HIGH] = LIGHT_DIM;
    if (percent == 100) light_gpio[GPIO_HIGH] = LIGHT_ON;
    light_level = percent;
}

#ifdef NX_BOARD_LCD_FINE
/* 6921 timer 2 setup at 0x60226344/0x6022637c and interrupt controller
 * at 0x601e62bc. The high IRQ vector, ID and EOI are device registers.
 * Timer 0 is the watchdog and the independent +0x230 counter is read-only here. */
enum {
    TIMER_ENABLE = 0x200 / 4, TIMER_DISABLE = 0x204 / 4,
    TIMER_COUNT = 0x218 / 4, TIMER_LIMIT = 0x228 / 4, AHB_COUNT = 0x230 / 4,
    IRQ_VECTOR = 0x18 / 4, IRQ_ID = 0x90 / 4, IRQ_EOI = 0x94 / 4,
    IRQ_GLOBAL_OFF = 0x80 / 4, IRQ_GLOBAL_ON = 0x84 / 4, IRQ_GLOBAL_BIT = 1,
    IRQ_SLOTS_4_7 = 0x104 / 4, IRQ_GROUP = 125,
    IRQ_MODE_ON = 0xc0000, IRQ_MODE_OFF = 0x100000,
    IRQ_ENABLE = 0x18c / 4, IRQ_DISABLE = 0x19c / 4,
    TIMER2 = 4, TIMER2_MODE_CLEAR = 0x40, TIMER2_IRQ = 0x6e, TIMER2_MASK = 1u << 14,
    IRQ_DEFAULT_EOI = 0x80, CPSR_IRQ = 0x80, CP15_V = 1u << 13,
    PWM_TICKS = 29983, PWM_PHASES = 5, MAX_JITTER = 3748,
    FINE_OK = 0, FINE_TIMER_BUSY, FINE_NO_ITCM, FINE_NO_IRQ, FINE_UNEXPECTED_IRQ, FINE_JITTER,
    FINE_VECTOR_READ, FINE_STUB_READ, FINE_VECTOR_CONTROL, FINE_LOW_VECTOR, FINE_SLOT,
    ROUTE_GROUP = 0, ROUTE_OEM, ROUTE_DIRECT,
    IRQ_LITERAL = 0x38 / 4,
};

#define VECTOR_LDR UINT32_C(0xe59ff018)
static volatile uint32_t *const light_itcm = (volatile uint32_t *)UINT32_C(0x00580000);
static volatile uint32_t *const light_irq = (volatile uint32_t *)UINT32_C(0xffff0000);
/* Leave the five-word recovery mailbox at 0x00583fec untouched. */
static volatile uint32_t *const light_vector_stub = (volatile uint32_t *)UINT32_C(0x00583fe0);
static _Alignas(8) uint32_t light_irq_stack[128];
static struct {
    bool qualified, leased, controller_enabled, paused;
    volatile unsigned fault, requested, phase, duty, lower;
    volatile uint32_t interrupts, last, worst_jitter;
    uint32_t old_vector, old_stub[2], old_itcm, old_control, old_irq_stack;
    uint32_t old_timer_count, old_timer_limit;
    uint32_t tcm_status, vector_read, stub_read[2], vector_control;
    unsigned route;
    uint32_t old_slots, active_slots, old_mode, timer_read, timer_state, elapsed;
    volatile uint32_t irq_id;
} fine;

static uint32_t cpu_status(void)
{
    uint32_t cpsr;
    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    return cpsr;
}

static void cpu_set_status(uint32_t cpsr)
{
    __asm__ volatile("msr cpsr_c, %0" : : "r"(cpsr) : "memory");
}

static uint32_t cpu_control(void)
{
    uint32_t control;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(control));
    return control;
}

static void set_vectors(uint32_t control)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4\n"
                     "mcr p15, 0, %0, c7, c5, 0\n"
                     "mcr p15, 0, %1, c1, c0, 0\n nop\n nop\n nop"
                     : : "r"(0), "r"(control) : "memory");
}

static void set_itcm(uint32_t descriptor)
{
    __asm__ volatile("mcr p15, 0, %1, c7, c10, 4\n"
                     "mcr p15, 0, %0, c9, c1, 1\n nop\n nop\n nop"
                     : : "r"(descriptor), "r"(0) : "memory");
}

static uint32_t set_irq_stack(uint32_t next)
{
    uint32_t old, cpsr;
    __asm__ volatile("mrs %1, cpsr\n msr cpsr_c, #0xd2\n mov %0, sp\n mov sp, %2\n msr cpsr_c, %1"
                     : "=&r"(old), "=&r"(cpsr) : "r"(next) : "memory");
    return old;
}

static unsigned static_level(unsigned request)
{
    return request < 25 ? 0 : request < 75 ? 50 : 100;
}

static void stop_timer2(void)
{
    if (fine.route != ROUTE_DIRECT) light_irq[IRQ_DISABLE] = TIMER2_MASK;
    light_irq[TIMER_DISABLE] = TIMER2;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
}

/* Run with IRQ masked in the IRQ bank, entirely from the linked SDRAM
 * image. A foreign ID makes the stub return with IRQ masked in the caller. */
__attribute__((used, noinline)) static bool fine_tick(void)
{
    fine.irq_id = light_irq[IRQ_ID];
    if (fine.irq_id != TIMER2_IRQ) {
        fine.fault = FINE_UNEXPECTED_IRQ;
        stop_timer2();
        if (fine.duty) steady_backlight(static_level(fine.requested));
        return false;
    }
    uint32_t now = light_irq[AHB_COUNT];
    if (fine.interrupts) {
        uint32_t elapsed = now - fine.last;
        uint32_t difference = elapsed > PWM_TICKS ? elapsed - PWM_TICKS : PWM_TICKS - elapsed;
        if (difference > fine.worst_jitter) fine.worst_jitter = difference;
        if (difference > MAX_JITTER) {
            fine.fault = FINE_JITTER;
            stop_timer2();
        }
    }
    fine.last = now;
    ++fine.interrupts;
    if (fine.duty) {
        if (fine.fault) steady_backlight(static_level(fine.requested));
        else {
            unsigned phase = fine.phase + 1;
            fine.phase = phase == PWM_PHASES ? 0 : phase;
            steady_backlight(fine.lower + (fine.phase < fine.duty ? 50u : 0u));
        }
    }
    light_irq[IRQ_EOI] = IRQ_DEFAULT_EOI;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
    return !fine.fault;
}

__attribute__((naked, used)) static void fine_irq(void)
{
    __asm__ volatile("stmdb sp!, {r0-r3, r12, lr}\n"
                     "bl fine_tick\n cmp r0, #0\n"
                     "mrseq r0, spsr\n orreq r0, r0, #0x80\n msreq spsr_c, r0\n"
                     "ldmia sp!, {r0-r3, r12, lr}\n subs pc, lr, #4");
}

static void fine_stop(void)
{
    if (!fine.leased) return;
    cpu_set_status(cpu_status() | CPSR_IRQ);
    if (fine.controller_enabled) {
        /* Restore the controller mask left by FLB at 0x40004844. */
        light_irq[IRQ_GLOBAL_OFF] = IRQ_GLOBAL_BIT;
        stop_timer2();
        light_irq[TIMER_COUNT] = fine.old_timer_count;
        light_irq[TIMER_LIMIT] = fine.old_timer_limit;
        light_irq[IRQ_SLOTS_4_7] = fine.old_slots;
        if (fine.route != ROUTE_GROUP) {
            uint32_t restore_off = IRQ_MODE_ON & ~fine.old_mode;
            uint32_t restore_on = IRQ_MODE_OFF & fine.old_mode;
            if (restore_off) light_irq[IRQ_GLOBAL_OFF] = restore_off;
            if (restore_on) light_irq[IRQ_GLOBAL_ON] = restore_on;
        }
        fine.controller_enabled = false;
    }
    if (fine.old_vector == VECTOR_LDR) {
        set_itcm(UINT32_C(0x00580015));
        light_itcm[IRQ_VECTOR] = fine.old_stub[0];
        light_itcm[IRQ_LITERAL] = fine.old_stub[1];
    } else {
        light_irq[IRQ_VECTOR] = fine.old_vector;
        light_vector_stub[0] = fine.old_stub[0];
        light_vector_stub[1] = fine.old_stub[1];
    }
    set_itcm(fine.old_itcm);
    set_vectors((cpu_control() & ~(uint32_t)CP15_V) | (fine.old_control & CP15_V));
    set_irq_stack(fine.old_irq_stack);
    fine.leased = false;
}

static bool fine_start(void)
{
    uint32_t cpsr = cpu_status(), tcm;
    if ((cpsr & 0xdfu) != 0xd3u || (light_irq[TIMER_ENABLE] & TIMER2)) {
        fine.fault = FINE_TIMER_BUSY;
        return false;
    }
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 2" : "=r"(tcm));
    fine.tcm_status = tcm;
    if (!(tcm & 1u)) {
        fine.fault = FINE_NO_ITCM;
        return false;
    }
    __asm__ volatile("mrc p15, 0, %0, c9, c1, 1" : "=r"(fine.old_itcm));
    fine.old_control = cpu_control();
    fine.old_vector = light_irq[IRQ_VECTOR];
    fine.old_timer_count = light_irq[TIMER_COUNT];
    fine.old_timer_limit = light_irq[TIMER_LIMIT];
    set_itcm(UINT32_C(0x00580015));
    fine.old_irq_stack = set_irq_stack((uint32_t)(uintptr_t)(light_irq_stack + 128));
    fine.leased = true;

    if (fine.old_vector == VECTOR_LDR) {
        /* 90elf V1.4 reads back a fixed high-vector LDR. Use the private
         * 16 KiB ITCM at physical zero for low vectors (ARM DDI0198E,
         * CP15 c9). IRQ stays masked until both low words are verified.
         * Never write to the high vector or the bootloader mailbox. */
        fine.old_stub[0] = light_itcm[IRQ_VECTOR];
        fine.old_stub[1] = light_itcm[IRQ_LITERAL];
        light_itcm[IRQ_VECTOR] = VECTOR_LDR;
        light_itcm[IRQ_LITERAL] = (uint32_t)(uintptr_t)fine_irq;
        set_itcm(0x15);
        set_vectors(fine.old_control & ~(uint32_t)CP15_V);
        fine.vector_read = fine.old_vector;
        fine.stub_read[0] = *(volatile uint32_t *)(uintptr_t)0x18;
        fine.stub_read[1] = *(volatile uint32_t *)(uintptr_t)0x38;
        fine.vector_control = cpu_control();
        if (fine.stub_read[0] != VECTOR_LDR ||
            fine.stub_read[1] != (uint32_t)(uintptr_t)fine_irq ||
            (fine.vector_control & CP15_V)) fine.fault = FINE_LOW_VECTOR;
    } else {
        /* Writable high-vector boards use a branch via the ITCM stub. */
        fine.old_stub[0] = light_vector_stub[0];
        fine.old_stub[1] = light_vector_stub[1];
        light_vector_stub[0] = UINT32_C(0xe51ff004);
        light_vector_stub[1] = (uint32_t)(uintptr_t)fine_irq;
        light_irq[IRQ_VECTOR] = UINT32_C(0xea164ff0);
        set_vectors(fine.old_control | CP15_V);
        fine.vector_read = light_irq[IRQ_VECTOR];
        fine.stub_read[0] = light_vector_stub[0];
        fine.stub_read[1] = light_vector_stub[1];
        fine.vector_control = cpu_control();
        if (fine.vector_read != UINT32_C(0xea164ff0)) fine.fault = FINE_VECTOR_READ;
        else if (fine.stub_read[0] != UINT32_C(0xe51ff004) ||
                 fine.stub_read[1] != (uint32_t)(uintptr_t)fine_irq) fine.fault = FINE_STUB_READ;
        else if (!(fine.vector_control & CP15_V)) fine.fault = FINE_VECTOR_CONTROL;
    }
    if (fine.fault) {
        fine_stop();
        return false;
    }

    /* FLB 0x40004724 and TerraTec 6921 0x601e640c install group
     * 125 in slot 7 before enabling the IRQ controller. The standalone
     * SDRAM startup pulses reset again, so do not assume FLB's routing.
     * The direct variant puts only timer 2 in the same slot (EOI 0x80). */
    fine.old_slots = light_irq[IRQ_SLOTS_4_7];
    fine.old_mode = light_irq[IRQ_GLOBAL_OFF];
    if (fine.route != ROUTE_GROUP) {
        light_irq[IRQ_GLOBAL_ON] = IRQ_MODE_ON;
        light_irq[IRQ_GLOBAL_OFF] = IRQ_MODE_OFF;
    }
    unsigned id = fine.route == ROUTE_DIRECT ? TIMER2_IRQ : IRQ_GROUP;
    uint32_t slots = (fine.old_slots & 0x00ffffffu) | (id << 24);
    light_irq[IRQ_SLOTS_4_7] = slots;
    fine.active_slots = light_irq[IRQ_SLOTS_4_7];
    fine.controller_enabled = true;
    if (fine.active_slots != slots) {
        fine.fault = FINE_SLOT;
        fine_stop();
        return false;
    }

    fine.interrupts = fine.irq_id = 0;
    fine.worst_jitter = 0;
    fine.last = light_irq[AHB_COUNT];
    light_irq[TIMER_DISABLE] = TIMER2;
    light_irq[TIMER_COUNT] = 0;
    light_irq[TIMER_LIMIT] = PWM_TICKS;
    light_irq[TIMER_DISABLE] = TIMER2_MODE_CLEAR;
    if (fine.route != ROUTE_DIRECT) light_irq[IRQ_ENABLE] = TIMER2_MASK;
    /* FLB 0x4000473c and 6921 0x601e64a4 clear this global mask last. */
    light_irq[IRQ_GLOBAL_ON] = IRQ_GLOBAL_BIT;
    light_irq[TIMER_ENABLE] = TIMER2;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
    cpu_set_status(cpsr & ~(uint32_t)CPSR_IRQ);
    return true;
}

static bool fine_probe(void)
{
    fine.fault = FINE_OK;
    if (!fine_start()) return false;
    uint32_t start = light_irq[AHB_COUNT];
    for (unsigned attempt = 0; attempt < 100000 && fine.interrupts < 3 && !fine.fault; ++attempt)
        if ((uint32_t)(light_irq[AHB_COUNT] - start) > 20 * PWM_TICKS) break;
    fine.timer_read = light_irq[TIMER_COUNT];
    fine.timer_state = light_irq[TIMER_ENABLE];
    fine.elapsed = light_irq[AHB_COUNT] - start;
    fine_stop();
    if (fine.interrupts < 3 && !fine.fault) fine.fault = FINE_NO_IRQ;
    return !fine.fault;
}

bool nx_board_lcd_fine_enable(void)
{
    if (fine.leased) return fine.qualified;
    if (!lcd.backlight) return false;
    fine.duty = 0;
    fine.qualified = false;
    /* Only retry a missing route. A bad vector, jitter or a foreign IRQ
     * is a hard stop. Keep the successful route for subsequent PWM starts. */
    fine.route = ROUTE_GROUP;
    while (!(fine.qualified = fine_probe())) {
        if (fine.fault != FINE_NO_IRQ || fine.route == ROUTE_DIRECT) break;
        ++fine.route;
    }
    return fine.qualified;
}

bool nx_board_lcd_fine_watch(void)
{
    if (!fine.leased) return fine.qualified;
    uint32_t last = fine.last;
    if (!fine.fault && (uint32_t)(light_irq[AHB_COUNT] - last) <= 3 * PWM_TICKS) return true;
    fine_stop();
    if (!fine.fault) fine.fault = FINE_NO_IRQ;
    fine.qualified = false;
    fine.duty = 0;
    steady_backlight(static_level(fine.requested));
    return false;
}

void nx_board_lcd_fine_off(void)
{
    if (fine.leased) fine_stop();
    fine.paused = false;
    fine.qualified = false;
    fine.duty = 0;
    if (lcd.backlight) steady_backlight(static_level(fine.requested));
}

void nx_board_lcd_fine_pause(void)
{
    if (!fine.leased) return;
    fine_stop();
    fine.paused = true;
    steady_backlight(static_level(fine.requested));
}

void nx_board_lcd_fine_resume(void)
{
    if (!fine.paused) return;
    fine.paused = false;
    if (fine.fault || !fine_start()) {
        fine.qualified = false;
        fine.duty = 0;
    }
}

static void fine_log_word(const char *label, uint32_t value)
{
    static const char digits[] = "0123456789abcdef";
    char word[] = "0x00000000\r\n";
    for (unsigned i = 0; i < 8; ++i) word[9-i] = digits[(value >> (4*i)) & 15u];
    nx_board_log(label);
    nx_board_log(word);
}

void nx_board_lcd_fine_report(void)
{
    nx_board_log(fine.leased ? "LCD fine: timer PWM\r\n" :
                 fine.qualified ? "LCD fine: ready, static level\r\n" : "LCD fine: static fallback\r\n");
    fine_log_word("LCD level ", fine.requested);
    fine_log_word("LCD IRQs ", fine.interrupts);
    fine_log_word("LCD edge jitter AHB ticks ", fine.worst_jitter);
    fine_log_word("LCD fine fault ", fine.fault);
    fine_log_word("LCD IRQ route ", fine.route);
    fine_log_word("LCD IRQ slots before ", fine.old_slots);
    fine_log_word("LCD IRQ slots active ", fine.active_slots);
    fine_log_word("LCD IRQ mode before ", fine.old_mode);
    fine_log_word("LCD IRQ id ", fine.irq_id);
    fine_log_word("LCD timer probe count ", fine.timer_read);
    fine_log_word("LCD timer probe state ", fine.timer_state);
    fine_log_word("LCD timer probe ticks ", fine.elapsed);
    if (fine.old_vector == VECTOR_LDR) nx_board_log("LCD vector: low ITCM\r\n");
    if (fine.fault == FINE_NO_ITCM || fine.fault >= FINE_VECTOR_READ)
        fine_log_word("LCD TCM status ", fine.tcm_status);
    if (fine.fault >= FINE_VECTOR_READ) {
        fine_log_word("LCD IRQ vector read ", fine.vector_read);
        fine_log_word("LCD ITCM opcode read ", fine.stub_read[0]);
        fine_log_word("LCD ITCM entry read ", fine.stub_read[1]);
        fine_log_word("LCD CP15 control read ", fine.vector_control);
    }
}
#endif

static bool backlight(void *context, unsigned percent)
{
    (void)context;
#ifdef NX_BOARD_LCD_FINE
    if (percent > 100) return false;
    if (!nx_board_lcd_fine_watch() && percent != 0 && percent != 50 && percent != 100) return false;
    fine.requested = percent;
    unsigned step = (percent + 5) / 10;
    if (fine.qualified && step % PWM_PHASES) {
        unsigned lower = step >= 5 ? 50 : 0, duty = step % PWM_PHASES;
        uint32_t cpsr = cpu_status();
        cpu_set_status(cpsr | CPSR_IRQ);
        bool running = fine.leased;
        fine.duty = duty;
        fine.lower = lower;
        if (running) {
            cpu_set_status(cpsr);
            return true;
        }
        fine.phase = 0;
        steady_backlight(lower + 50);
        if (fine_start()) return true;
        fine.qualified = false;
        fine.duty = 0;
    }
    fine_stop();
    steady_backlight(static_level(percent));
#else
    if (percent != 0 && percent != 50 && percent != 100) return false;
    steady_backlight(percent);
#endif
    return true;
}

static bool prepare_lcd(void)
{
    /* The shared transport configures GPIO8 and clears GPIO9 first. */
    if (!nx_noxon_lcd_prepare(&gpio, &lcd)) return false;
    light_gpio[GPIO_OUTPUT] = LIGHT_DIM;
    light_gpio[GPIO_LOW] = LIGHT_DIM;
    light_level = 0;
    lcd.backlight = backlight;
    return nx_lcd_init(&lcd, false);
}

const struct nx_lcd_bus *nx_board_lcd_init(void)
{
    /* H03 selects hardware SPI at 0x60044688 and pulses only its reset
     * at 0x600446dc via 0x60226238. Keep all chip selects released. */
    *route = 0;
    *spi_select |= SPI_SELECT_MASTER;
    reset[RESET_ASSERT / 4] = SPI_RESET;
    reset_delay();
    reset[RESET_RELEASE / 4] = SPI_RESET;
    reset_delay();

    /* H03 setup at 0x6015ec8c, then the first open at 0x6015e57c.
     * Polling uses the same format and clock with interrupts masked. */
    spi[SPI_CONTROL / 4] |= 1u;
    spi[SPI_IRQ_DISABLE / 4] = 0x24;
    spi[SPI_CONTROL / 4] = (spi[SPI_CONTROL / 4] & ~0xfeu) | 0x10u;
    spi[SPI_TIMING / 4] = UINT32_C(0x00782850);
    spi[SPI_ENABLE / 4] = 1;
    gpio.write32 = write_gpio;
    gpio.spi0_byte = spi_byte;
    if (!prepare_lcd()) {
        spi[SPI_ENABLE / 4] = 0;
        return NULL;
    }
    return &lcd;
}
