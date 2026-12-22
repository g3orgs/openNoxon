#ifndef NOXON_PLATFORM_ST7565S_H
#define NOXON_PLATFORM_ST7565S_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { NX_LCD_WIDTH = 128, NX_LCD_PAGES = 8, NX_LCD_BYTES = NX_LCD_WIDTH * NX_LCD_PAGES };

struct nx_lcd_bus {
    void *context;
    bool (*write)(void *context, bool data, const uint8_t *bytes, size_t count);
    bool (*backlight)(void *context, unsigned percent);
};

/* frame always points to NX_LCD_BYTES writable bytes. Each non-null line is
 * a NUL-terminated string. Any content beyond 21 columns is clipped. */
void nx_lcd_draw_text(uint8_t *frame, const char *(*line)(int row));
bool nx_lcd_init(const struct nx_lcd_bus *bus, bool flipped);
bool nx_lcd_present(const struct nx_lcd_bus *bus, bool flipped, const uint8_t *frame);
bool nx_lcd_backlight(const struct nx_lcd_bus *bus, unsigned percent);

#endif
