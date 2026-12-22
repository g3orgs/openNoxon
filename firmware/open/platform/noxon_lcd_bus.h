#ifndef NOXON_PLATFORM_LCD_BUS_H
#define NOXON_PLATFORM_LCD_BUS_H

#include "st7565s.h"

/* Accessors for NOXON Main V1.4. The caller supplies bus ownership, register
 * ordering and physical SPI0 setup. A byte is complete when spi0_byte returns. */
struct nx_noxon_lcd_io {
    void *context;
    bool (*write32)(void *context, uintptr_t address, uint32_t value);
    bool (*spi0_byte)(void *context, uint8_t value);
};

/* Direction/output setup for GPIO8/A0 and GPIO9/backlight. Call after pinmux
 * and power checks. Returns a bus usable with the independent ST7565S code. */
bool nx_noxon_lcd_prepare(struct nx_noxon_lcd_io *io, struct nx_lcd_bus *bus);

#endif
