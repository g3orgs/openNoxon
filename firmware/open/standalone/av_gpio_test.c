#include "av_gpio_test.h"
#include "board.h"
#include "board_eth.h"

enum {
    GPIO_DIRECTION = 0, GPIO_OUTPUT = 1, GPIO_SET = 2, GPIO_CLEAR = 3,
    DAC_NRESET = 1u << 4, DAC_NMUTE = 1u << 5, DAC_PINS = DAC_NRESET | DAC_NMUTE,
    POWERED_UP = 1u << 13, WAIT_POLLS = 1u << 20,
};

static volatile uint32_t *const gpio = (volatile uint32_t *)UINT32_C(0xffff0400);

struct gpio_sample {
    uint32_t direction;
    uint32_t levels;
};

static void drain_writes(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

static struct gpio_sample sample_gpio(void)
{
    struct gpio_sample sample;
    sample.direction = gpio[GPIO_DIRECTION];
    sample.levels = gpio[GPIO_SET];
    return sample;
}

static void drive_low(uint32_t pin)
{
    gpio[GPIO_CLEAR] = pin;
    gpio[GPIO_OUTPUT] = pin;
    gpio[GPIO_CLEAR] = pin;
}

static bool wait_until(uint32_t start, uint32_t elapsed)
{
    for (unsigned poll = 0; poll < WAIT_POLLS; ++poll) {
        if (nx_board_millis(NULL) - start >= elapsed) return true;
    }
    return false;
}

static void log_word(const char *label, uint32_t value)
{
    char field[9];
    for (unsigned i = 0; i < 8; ++i) {
        field[7 - i] = "0123456789abcdef"[value & 15u];
        value >>= 4;
    }
    field[8] = '\0';
    nx_board_log(label);
    nx_board_log(field);
}

static void log_sample(const char *label, struct gpio_sample sample)
{
    nx_board_log(label);
    log_word(" dir=", sample.direction);
    log_word(" pins=", sample.levels);
    nx_board_log("\r\n");
}

bool nx_av_matrix_prepare(void)
{
    static volatile uint32_t *const matrix = (volatile uint32_t *)UINT32_C(0xe0013000);
    static const struct {
        const char *name;
        unsigned offset;
        uint32_t mask;
        uint32_t value;
    } fields[] = {
        /* 6921 NOR 0x40141608–0x401417cc, silicon revision 0x17. */
        {"Av0Sel", 0x00, 0xff, 0x00}, {"Av2Sel", 0x04, 0xff, 0x13},
        {"Av3Sel", 0x08, 0xff, 0x20}, {"Av4Sel", 0x0c, 0xff, 0x30},
        {"VideoSel", 0x10, 0x01, 0}, {"MtxSel", 0x14, 0xfff, 0},
        {"GpioSel", 0x18, 0, 0}, {"Av2DataSel", 0x1c, 0x01, 0},
        {"TestBusSel", 0x2c, UINT32_MAX, 0}, {"TestBusEnable", 0x30, UINT32_MAX, 0},
    };
    enum { FIELDS = sizeof fields / sizeof fields[0] };
    uint32_t before[FIELDS], after[FIELDS];

    if (*(const volatile uint32_t *)UINT32_C(0xe0000044) != 0x17 ||
        *(const volatile uint32_t *)UINT32_C(0xe0007014) != 0x00032101 ||
        *(const volatile uint32_t *)UINT32_C(0xe0007018) != 0x00053d00) {
        nx_board_log("DAC MATRIX unsupported silicon or clock profile\r\n");
        return false;
    }
    struct gpio_sample held = sample_gpio();
    if ((held.direction | held.levels) & DAC_PINS) {
        nx_board_log("DAC MATRIX requires reset and mute low\r\n");
        return false;
    }

    for (unsigned i = 0; i < FIELDS; ++i) before[i] = matrix[fields[i].offset / 4];
    for (unsigned i = 0; i < FIELDS; ++i) {
        unsigned reg = fields[i].offset / 4;
        uint32_t mask = fields[i].mask;
        uint32_t value = fields[i].value;
        if (!mask) continue;
        /* The original AV selectors change the low nibble first and then
         * reread the register before changing the upper selector nibble. */
        uint32_t previous = before[i];
        if (fields[i].offset <= 0x0c) {
            matrix[reg] = (previous & ~UINT32_C(0x0f)) | (value & 0x0f);
            previous = matrix[reg];
            mask = 0xf0;
            value &= 0xf0;
        }
        matrix[reg] = (previous & ~mask) | value;
    }
    drain_writes();

    bool ok = true;
    for (unsigned i = 0; i < FIELDS; ++i) {
        after[i] = matrix[fields[i].offset / 4];
        if ((after[i] & fields[i].mask) != fields[i].value) ok = false;
    }
    held = sample_gpio();
    if ((held.direction | held.levels) & DAC_PINS) ok = false;

    if (!ok) {
        for (unsigned i = 0; i < FIELDS; ++i) {
            unsigned reg = fields[i].offset / 4;
            uint32_t mask = fields[i].mask;
            if (mask) matrix[reg] = (after[i] & ~mask) | (before[i] & mask);
        }
        drain_writes();
    }
    for (unsigned i = 0; i < FIELDS; ++i) {
        nx_board_log("DAC MATRIX ");
        nx_board_log(fields[i].name);
        log_word(" before=", before[i]);
        log_word(" after=", after[i]);
        nx_board_log("\r\n");
    }
    nx_board_log(ok ? "DAC MATRIX prepared\r\n" : "DAC MATRIX failed, original selectors requested\r\n");
    return ok;
}

bool nx_av_gpio_test(void)
{
    static const struct {
        uint32_t elapsed;
        const char *label;
    } checkpoints[] = {
        {0, "DAC GPIO 0ms"}, {1, "DAC GPIO 1ms"}, {10, "DAC GPIO 10ms"},
        {20, "DAC GPIO 20ms"}, {50, "DAC GPIO 50ms"},
    };
    enum { CHECKPOINTS = sizeof checkpoints / sizeof checkpoints[0] };
    struct gpio_sample samples[CHECKPOINTS];
    unsigned recorded = 0;
    const char *failure = NULL;

    struct gpio_sample before = sample_gpio();
    drive_low(DAC_NMUTE);
    drive_low(DAC_NRESET);
    gpio[GPIO_OUTPUT] = POWERED_UP;
    gpio[GPIO_SET] = POWERED_UP;
    drain_writes();
    struct gpio_sample held = sample_gpio();

    if ((held.direction & (DAC_PINS | POWERED_UP)) ||
        (held.levels & (DAC_PINS | POWERED_UP)) != POWERED_UP) {
        failure = "DAC GPIO initial reset/mute/power readback failed\r\n";
    } else if (!nx_board_clock_init()) {
        failure = "DAC GPIO timer unavailable\r\n";
    } else {
        /* H03 HWCom releases GPIO4 by writing its mask at 0x6019aa14.
         * Keep GPIO5 low throughout and defer UART output until cleanup. */
        uint32_t start = nx_board_millis(NULL);
        gpio[GPIO_SET] = DAC_NRESET;
        drain_writes();
        for (unsigned i = 0; i < CHECKPOINTS; ++i) {
            if (i && !wait_until(start, checkpoints[i].elapsed)) {
                failure = "DAC GPIO timer stopped during pulse\r\n";
                break;
            }
            struct gpio_sample current = sample_gpio();
            samples[recorded++] = current;
            if ((current.direction & DAC_PINS) || (current.levels & DAC_NMUTE)) {
                failure = "DAC GPIO direction or mute changed during pulse\r\n";
                break;
            }
        }
    }

    drive_low(DAC_NMUTE);
    drive_low(DAC_NRESET);
    drain_writes();
    struct gpio_sample restored = sample_gpio();
    bool safe = !((restored.direction | restored.levels) & DAC_PINS);

    log_sample("DAC GPIO before", before);
    log_sample("DAC GPIO held", held);
    for (unsigned i = 0; i < recorded; ++i) log_sample(checkpoints[i].label, samples[i]);
    log_sample("DAC GPIO restored", restored);
    if (!safe) nx_board_log("DAC GPIO restore readback failed\r\n");
    if (failure) {
        nx_board_log(failure);
        return false;
    }
    if (!(samples[CHECKPOINTS - 1].levels & DAC_NRESET)) {
        nx_board_log("DAC GPIO reset release did not read high\r\n");
        return false;
    }
    if (safe) nx_board_log("DAC GPIO reset pulse passed\r\n");
    return safe;
}
