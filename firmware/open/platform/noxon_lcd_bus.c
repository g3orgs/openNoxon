#include "noxon_lcd_bus.h"

static const uintptr_t gpio_output = UINT32_C(0xffff0404);
static const uintptr_t gpio_high = UINT32_C(0xffff0408);
static const uintptr_t gpio_low = UINT32_C(0xffff040c);
enum { GPIO_LCD_A0 = 1u << 8, GPIO_LCD_LIGHT = 1u << 9 };

static bool lcd_write(void *context, bool data, const uint8_t *bytes, size_t count)
{
    struct nx_noxon_lcd_io *io = context;
    uintptr_t a0 = data ? gpio_high : gpio_low;
    for (size_t i = 0; i < count; ++i) {
        if (!io->write32(io->context, a0, GPIO_LCD_A0) ||
            !io->spi0_byte(io->context, bytes[i])) {
            return false;
        }
    }
    return true;
}

static bool lcd_backlight(void *context, unsigned percent)
{
    struct nx_noxon_lcd_io *io = context;
    /* GPIO9 has evidenced discrete levels. A percent between these endpoints
     * requires a verified dimming mechanism on the board. */
    if (percent != 0 && percent != 100) {
        return false;
    }
    return io->write32(io->context, percent ? gpio_high : gpio_low, GPIO_LCD_LIGHT);
}

bool nx_noxon_lcd_prepare(struct nx_noxon_lcd_io *io, struct nx_lcd_bus *bus)
{
    if (!io || !bus || !io->write32 || !io->spi0_byte) {
        return false;
    }
    if (!io->write32(io->context, gpio_output, GPIO_LCD_A0) ||
        !io->write32(io->context, gpio_low, GPIO_LCD_A0) ||
        !io->write32(io->context, gpio_output, GPIO_LCD_LIGHT) ||
        !io->write32(io->context, gpio_low, GPIO_LCD_LIGHT)) {
        return false;
    }
    bus->context = io;
    bus->write = lcd_write;
    bus->backlight = lcd_backlight;
    return true;
}
