#ifndef OPENNOXON_LCD_VIEW_H
#define OPENNOXON_LCD_VIEW_H

#include "st7565s.h"

/* Same 1,024-byte vertical page layout as nx_lcd_present. Pass the current
 * UI's masked nx_line for a remote view, the device callback for its LCD.
 * The callback may service audio between rows. Consume each result before
 * asking for another row, as the UI can reuse the storage. */
void nx_lcd_draw_logo(uint8_t *frame);
void nx_lcd_draw_ui(uint8_t *frame, const char *(*line)(int row));
/* Supply local time as a NUL-terminated HH:MM string. NULL, malformed
 * values and the two-argument renderer use --:-- on the player. */
void nx_lcd_draw_ui_time(uint8_t *frame, const char *(*line)(int row), const char *hhmm);

#endif
