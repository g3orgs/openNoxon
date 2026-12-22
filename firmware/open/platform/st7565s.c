#include "st7565s.h"

enum { CELL_WIDTH = 6, GLYPH_WIDTH = 5, TEXT_COLUMNS = NX_LCD_WIDTH / CELL_WIDTH };

static const uint8_t font[][GLYPH_WIDTH] = {
#include "font5x8.inc"
};
static const uint8_t blank[GLYPH_WIDTH];

static const uint8_t *glyph(unsigned char ch)
{
    unsigned index = (unsigned)ch - ' ';
    if (ch == ' ') {
        return blank;
    }
    if (index >= sizeof(font) / sizeof(*font)) {
        return font['?' - ' '];
    }
    const uint8_t *bits = font[index];
    for (unsigned column = 0; column < GLYPH_WIDTH; ++column) {
        if (bits[column]) {
            return bits;
        }
    }
    return font['?' - ' '];
}

void nx_lcd_draw_text(uint8_t *frame, const char *(*line)(int row))
{
    for (int row = 0; row < NX_LCD_PAGES; ++row) {
        uint8_t *page = frame + (unsigned)row * NX_LCD_WIDTH;
        const char *text = line(row);
        for (unsigned cell = 0; cell < TEXT_COLUMNS; ++cell) {
            const uint8_t *bits = text && *text ? glyph((unsigned char)*text++) : blank;
            for (unsigned column = 0; column < GLYPH_WIDTH; ++column) {
                *page++ = bits[column];
            }
            *page++ = 0;
        }
        for (unsigned extra = TEXT_COLUMNS * CELL_WIDTH; extra < NX_LCD_WIDTH; ++extra) {
            *page++ = 0;
        }
    }
}

bool nx_lcd_init(const struct nx_lcd_bus *bus, bool flipped)
{
    /* Controller setup observed for NOXON 90elf V1.4. The board transport
     * supplies CS, A0, power sequencing and the required bus timing. */
    const uint8_t commands[] = {
        0x2f, 0xf8, 0x00, 0xa3, 0x26, 0x81, 0x2b,
        flipped ? 0xc0 : 0xc8, flipped ? 0xa1 : 0xa0, 0x7f, 0xaf,
    };
    return bus && bus->write && bus->write(bus->context, false, commands, sizeof(commands));
}

bool nx_lcd_present(const struct nx_lcd_bus *bus, bool flipped, const uint8_t *frame)
{
    if (!bus || !bus->write || !frame) {
        return false;
    }
    for (unsigned page = 0; page < NX_LCD_PAGES; ++page) {
        const uint8_t commands[] = {0x10, flipped ? 0x04 : 0x00, 0xb0u | page};
        if (!bus->write(bus->context, false, commands, sizeof(commands)) ||
            !bus->write(bus->context, true, frame + page * NX_LCD_WIDTH, NX_LCD_WIDTH)) {
            return false;
        }
    }
    return true;
}

bool nx_lcd_backlight(const struct nx_lcd_bus *bus, unsigned percent)
{
    return bus && bus->backlight && percent <= 100 && bus->backlight(bus->context, percent);
}
