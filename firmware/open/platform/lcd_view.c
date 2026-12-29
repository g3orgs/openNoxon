#include "lcd_view.h"
#include "../ui/noxon_ui.h"
#include "../ui/labels.h"

/* Reuse the T02 artwork and the T08/H03 icons on the native ST7565S grid.
 * Vertical column masks let the ARM compose a row between two audio polls. */
static const uint8_t logo[] = {
#include "logo_t02.inc"
};
_Static_assert(sizeof logo == NX_LCD_BYTES, "splash size");
_Static_assert(NX_COLUMNS * 6 <= NX_LCD_WIDTH, "text width");

static const uint8_t font[][5] = {
#include "font5x8.inc"
    , ['^'-' '] = {4,2,1,2,4}, ['|'-' '] = {0,0,127,0,0},
    ['['-' '] = {0,127,65,65,0}, [']'-' '] = {0,65,65,127,0},
    ['{'-' '] = {0,8,54,65,0}, ['}'-' '] = {0,65,54,8,0},
    ['"'-' '] = {0,3,0,3,0}, ['$'-' '] = {36,42,127,42,18},
    [';'-' '] = {0,128,100,0,0}, ['\\'-' '] = {2,4,8,16,32},
    [96-' '] = {0,1,2,0,0}
};

static const uint8_t antenna[] = {14,17,4,96,60,96,4,17,14};
static const uint8_t speaker[] = {28,28,62,127,0,34,28,0};
static const uint8_t silent[] = {28,28,62,127,0,20,8,20};
static const uint8_t play[] = {0,127,62,62,28,28,8,0,0};
static const uint8_t stop[] = {0,127,127,127,127,127,127,127,0};
static const uint8_t gear[] = {8,42,62,99,65,99,62,42,8};
static const uint8_t equalizer[] = {4,4,127,4,16,127,16,127,8};
static const uint8_t radio[] = {62,65,85,93,127,93,85,65,62};
static const uint8_t link[] = {6,22,18,18,127,18,18,22,6};
static const uint8_t light[] = {8,42,28,54,99,54,28,42,8};
static const uint8_t keys[] = {0,0,127,65,109,65,127,0,0};
static const uint8_t upload[] = {112,68,66,65,95,65,66,68,112};
static const uint8_t clock_face[] = {28,34,65,65,79,73,73,34,28};
static const uint8_t globe[] = {28,42,73,127,73,127,73,42,28};
static const uint8_t info[] = {28,34,65,65,117,65,65,34,28};
static const uint8_t search[] = {14,17,17,17,30,48,96,0,0};
static const uint8_t scroll_up[] = {4,2,1,2,4};
static const uint8_t scroll_down[] = {1,2,4,2,1};
static const uint8_t locked[] = {0,120,126,73,89,73,126,120,0};
static const uint8_t open_lock[] = {0,120,126,73,89,73,120,120,0};
static const uint8_t done[] = {0,8,24,48,96,48,24,12,6};
static const uint8_t pencil[] = {0,96,112,56,28,14,7,2,0};
static const uint8_t adjust[] = {4,2,127,2,4,0,16,32,127,32,16};
static const uint8_t warning[] = {64,112,76,66,89,66,76,112,64};
static const uint8_t heart[] = {6,15,31,62,31,15,6};

/* Original proportional bitmap lettering for the 128-pixel panel.
 * The baseline is row 11, with three extra rows for descenders. */
static const struct {
    uint16_t width, columns[13];
} sans[] = {
    [' '-' '] = {4, {0x0,0x0,0x0,0x0}},
    ['%'-' '] = {9, {0xc0e,0xe11,0x391,0x1ce,0x60,0x738,0x89c,0x887,0x703}},
    ['-'-' '] = {5, {0xc0,0xc0,0xc0,0xc0,0xc0}},
    ['.'-' '] = {2, {0xc00,0xc00}},
    ['0'-' '] = {8, {0x3fc,0x7fe,0xe07,0xc03,0xc03,0xe07,0x7fe,0x3fc}},
    ['1'-' '] = {8, {0x0,0xc0c,0xc06,0xfff,0xfff,0xc00,0xc00,0x0}},
    ['2'-' '] = {8, {0xc0c,0xe0e,0xf07,0xf83,0xdc3,0xce7,0xc7e,0xc3c}},
    ['3'-' '] = {8, {0x602,0xc03,0xc63,0xc63,0xc63,0xef7,0x7fe,0x39c}},
    ['4'-' '] = {8, {0x1c0,0x1e0,0x1b8,0x19c,0x187,0xfff,0xfff,0x180}},
    ['5'-' '] = {8, {0x63f,0xc3f,0xc33,0xc33,0xc33,0xe73,0x7e3,0x3c3}},
    ['6'-' '] = {8, {0x3fc,0x7fe,0xe67,0xc33,0xc33,0xe73,0x7e3,0x3c2}},
    ['7'-' '] = {8, {0x3,0x803,0xe03,0x783,0x1e3,0x7b,0x1f,0x7}},
    ['8'-' '] = {8, {0x39c,0x7fe,0xef7,0xc63,0xc63,0xef7,0x7fe,0x39c}},
    ['9'-' '] = {8, {0x43c,0xc7e,0xce7,0xcc3,0xcc3,0xe67,0x7fe,0x3fc}},
    ['A'-' '] = {10, {0xe00,0xfc0,0x3f0,0x1fe,0x18f,0x18f,0x1fe,0x3f0,0xfc0,0xe00}},
    ['B'-' '] = {8, {0xfff,0xfff,0xc63,0xc63,0xc63,0xc73,0xfff,0x7de}},
    ['C'-' '] = {8, {0x3fc,0x7fe,0xe07,0xc03,0xc03,0xc03,0xe07,0x606}},
    ['D'-' '] = {9, {0xfff,0xfff,0xc03,0xc03,0xc03,0xe07,0x70e,0x7fe,0x1f8}},
    ['E'-' '] = {8, {0xfff,0xfff,0xc63,0xc63,0xc63,0xc63,0xc63,0xc03}},
    ['F'-' '] = {8, {0xfff,0xfff,0x63,0x63,0x63,0x63,0x63,0x3}},
    ['G'-' '] = {9, {0x3fc,0x7fe,0xe07,0xc03,0xc03,0xc63,0xc63,0xfe7,0x7e6}},
    ['H'-' '] = {9, {0xfff,0xfff,0x60,0x60,0x60,0x60,0x60,0xfff,0xfff}},
    ['I'-' '] = {2, {0xfff,0xfff}},
    ['J'-' '] = {7, {0x600,0xe00,0xc00,0xc00,0xe00,0x7ff,0x3ff}},
    ['K'-' '] = {9, {0xfff,0xfff,0x60,0xf0,0x1d8,0x38c,0x606,0xc03,0x801}},
    ['L'-' '] = {7, {0xfff,0xfff,0xc00,0xc00,0xc00,0xc00,0xc00}},
    ['M'-' '] = {11, {0xfff,0xfff,0x1e,0x78,0x1e0,0x180,0x1e0,0x78,0x1e,0xfff,0xfff}},
    ['N'-' '] = {9, {0xfff,0xfff,0xe,0x3c,0xf0,0x3c0,0x700,0xfff,0xfff}},
    ['O'-' '] = {9, {0x3fc,0x7fe,0xe07,0xc03,0xc03,0xc03,0xe07,0x7fe,0x3fc}},
    ['P'-' '] = {8, {0xfff,0xfff,0xc3,0xc3,0xc3,0xe7,0x7e,0x3c}},
    ['Q'-' '] = {9, {0x3fc,0x7fe,0xe07,0xc03,0xc03,0x1c03,0x3e07,0x37fe,0x23fc}},
    ['R'-' '] = {9, {0xfff,0xfff,0xc3,0xc3,0xc3,0x3c3,0x7e7,0xe7e,0x83c}},
    ['S'-' '] = {8, {0x61c,0xe3e,0xc77,0xc63,0xc63,0xee3,0x7c7,0x386}},
    ['T'-' '] = {8, {0x3,0x3,0x3,0xfff,0xfff,0x3,0x3,0x3}},
    ['U'-' '] = {9, {0x3ff,0x7ff,0xe00,0xc00,0xc00,0xc00,0xe00,0x7ff,0x3ff}},
    ['V'-' '] = {10, {0x7,0x3f,0x1fc,0x7e0,0xf00,0xf00,0x7e0,0x1fc,0x3f,0x7}},
    ['W'-' '] = {13, {0x7,0x7f,0x7f8,0xf80,0xfc0,0x3f8,0x3c,0x3f8,0xfc0,0xf80,0x7f8,0x7f,0x7}},
    ['X'-' '] = {9, {0xc03,0xe07,0x79e,0x1f8,0xf0,0x1f8,0x79e,0xe07,0xc03}},
    ['Y'-' '] = {10, {0x3,0x7,0x1e,0x78,0xfe0,0xfe0,0x78,0x1e,0x7,0x3}},
    ['Z'-' '] = {8, {0xe03,0xf03,0xf83,0xce3,0xc73,0xc1f,0xc0f,0xc07}},
    ['a'-' '] = {8, {0x710,0xf98,0xcd8,0xcd8,0xcd8,0x6f8,0xff0,0xfe0}},
    ['b'-' '] = {8, {0xfff,0xfff,0x630,0xc18,0xc18,0xe38,0x7f0,0x3e0}},
    ['c'-' '] = {7, {0x3e0,0x7f0,0xe38,0xc18,0xc18,0xe38,0x630}},
    ['d'-' '] = {8, {0x3e0,0x7f0,0xe38,0xc18,0xc18,0x630,0xfff,0xfff}},
    ['e'-' '] = {8, {0x3e0,0x7f0,0xef8,0xcd8,0xcd8,0xcf8,0xcf0,0x4e0}},
    ['f'-' '] = {6, {0x18,0xffc,0xffe,0x1b,0x1b,0x1b}},
    ['g'-' '] = {8, {0x3e0,0x27f0,0x6e38,0x6c18,0x6c18,0x7630,0x3ff8,0x1ff8}},
    ['h'-' '] = {8, {0xfff,0xfff,0x30,0x18,0x18,0x38,0xff0,0xfe0}},
    ['i'-' '] = {2, {0xffb,0xffb}},
    ['j'-' '] = {4, {0x6000,0x6000,0x7ffb,0x3ffb}},
    ['k'-' '] = {8, {0xfff,0xfff,0x180,0x1c0,0x360,0x630,0xc18,0x808}},
    ['l'-' '] = {2, {0xfff,0xfff}},
    ['m'-' '] = {12, {0xff8,0xff8,0x30,0x18,0x18,0xff8,0xff0,0x30,0x18,0x18,0xff8,0xff0}},
    ['n'-' '] = {8, {0xff8,0xff8,0x30,0x18,0x18,0x38,0xff0,0xfe0}},
    ['o'-' '] = {8, {0x3e0,0x7f0,0xe38,0xc18,0xc18,0xe38,0x7f0,0x3e0}},
    ['p'-' '] = {8, {0x7ff8,0x7ff8,0x630,0xc18,0xc18,0xe38,0x7f0,0x3e0}},
    ['q'-' '] = {8, {0x3e0,0x7f0,0xe38,0xc18,0xc18,0x630,0x7ff8,0x7ff8}},
    ['r'-' '] = {6, {0xff8,0xff8,0x30,0x18,0x18,0x18}},
    ['s'-' '] = {7, {0x470,0xcf8,0xcd8,0xdd8,0xd98,0xf98,0x710}},
    ['t'-' '] = {6, {0x18,0x7fe,0xffe,0xc18,0xc18,0xc18}},
    ['u'-' '] = {8, {0x3f8,0x7f8,0xe00,0xc00,0xc00,0x600,0xff8,0xff8}},
    ['v'-' '] = {9, {0x18,0xf8,0x3e0,0xf80,0xe00,0xf80,0x3e0,0xf8,0x18}},
    ['w'-' '] = {12, {0x18,0x1f8,0xfe0,0xe00,0xfc0,0xf8,0xf8,0xfc0,0xe00,0xfe0,0x1f8,0x18}},
    ['x'-' '] = {8, {0x808,0xe38,0x770,0x1c0,0x1c0,0x770,0xe38,0x808}},
    ['y'-' '] = {8, {0x6018,0x60f8,0x73e0,0x3f00,0xf00,0x3e0,0xf8,0x18}},
    ['z'-' '] = {7, {0xc18,0xe18,0xf98,0xdd8,0xcf8,0xc38,0xc18}},
};

void nx_lcd_draw_logo(uint8_t *frame)
{
    for (unsigned i = 0; i < NX_LCD_BYTES; ++i) frame[i] = logo[i];
}

/* Text and icons occupy disjoint rectangles. XOR draws the foreground
 * directly and also supports the inverted choice and status strips. */
static void strip(uint8_t *f, unsigned x, unsigned y, unsigned width, unsigned mask)
{
    unsigned offset = (y >> 3) * NX_LCD_WIDTH;
    for (unsigned bits = mask << (y & 7); bits && offset < NX_LCD_BYTES;
         bits >>= 8, offset += NX_LCD_WIDTH) {
        for (unsigned i = 0; i < width && x + i < NX_LCD_WIDTH; ++i)
            f[offset + x + i] ^= (uint8_t)bits;
    }
}

static void stamp(uint8_t *f, unsigned x, unsigned y, const uint8_t *shape, unsigned width)
{
    for (unsigned i = 0; i < width; ++i)
        strip(f, x + i, y, 1, shape[i]);
}

static unsigned length(const char *s)
{
    unsigned n = 0;
    while (n < NX_COLUMNS && s[n]) ++n;
    while (n && s[n-1] == ' ') --n;
    return n;
}

static void text(uint8_t *f, unsigned x, unsigned y, const char *s)
{
    unsigned n = length(s);
    for (unsigned i = 0; i < n && x + 5 <= NX_LCD_WIDTH; ++i, x += 6) {
        unsigned index = (unsigned char)s[i] - ' ';
        if (index >= sizeof font / sizeof font[0]) index = '?' - ' ';
        stamp(f, x, y, font[index], 5);
    }
}

static void center(uint8_t *f, unsigned y, const char *s)
{
    text(f, (NX_LCD_WIDTH + 1 - length(s) * 6) / 2, y, s);
}

static void headline(uint8_t *f, unsigned y, const char *s)
{
    unsigned n = length(s), width = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned index = (unsigned char)s[i] - ' ';
        if (index >= sizeof sans / sizeof sans[0] || !sans[index].width ||
            width + sans[index].width > NX_LCD_WIDTH - 4) {
            /* Long or punctuated names retain the full 21-column line. */
            center(f, y + 3, s);
            return;
        }
        width += sans[index].width + 1;
    }
    unsigned x = (NX_LCD_WIDTH + 1 - width) / 2;
    for (unsigned i = 0; i < n; ++i) {
        unsigned index = (unsigned char)s[i] - ' ';
        for (unsigned j = 0; j < sans[index].width; ++j)
            strip(f, x++, y, 1, sans[index].columns[j]);
        ++x;
    }
}

static void footer(uint8_t *f, const char *s)
{
    strip(f, 0, 52, NX_LCD_WIDTH, 1);
    center(f, 55, s);
}

static void abbreviated(uint8_t *f, unsigned x, unsigned y, const char *s, unsigned limit)
{
    char label[NX_COLUMNS + 1];
    unsigned n = length(s);
    if (n <= limit) {
        text(f, x, y, s);
        return;
    }
    for (unsigned i = 0; i < limit; ++i)
        label[i] = i + 3 < limit ? s[i] : '.';
    label[limit] = '\0';
    text(f, x, y, label);
}

static void header(uint8_t *f, int page, const char *title)
{
    const char *badge = nx_network_mode() == NX_WLAN ? nx_label(NXL_WLAN) : "LAN";
    int current = 0, count = 0;
    if (page == NX_STATIONS) {
        current = nx_selected() + 1;
        count = nx_station_count();
    } else if (page == NX_FAVORITES_VIEW) {
        current = nx_favorite_selected() + 1;
        count = nx_favorite_count();
    } else if (page == NX_WLAN_SCAN) {
        current = nx_wlan_scan_selected() + 1;
        count = nx_wlan_scan_count();
        badge = nx_label(NXL_WLAN);
    }
    char position[6];
    if (current > 0 && current <= count && count < 100) {
        unsigned i = 0;
        if (current >= 10) position[i++] = (char)('0' + current / 10);
        position[i++] = (char)('0' + current % 10);
        position[i++] = '/';
        if (count >= 10) position[i++] = (char)('0' + count / 10);
        position[i++] = (char)('0' + count % 10);
        position[i] = '\0';
        badge = position;
    }
    if (page == NX_STATIONS && nx_notice()) {
        center(f, 2, nx_notice());
    } else {
        if (page == NX_MENU) stamp(f, 2, 2, antenna, 9);
        else if (page == NX_EDIT) stamp(f, 2, 2, pencil, 9);
        else text(f, 4, 2, "<");
        text(f, 16, 2, title);
        /* An unsaved mode can differ from the active connection. The
         * network menu shows the selected mode in its first row. */
        const uint8_t *icon = page == NX_KEY_TEST ? keys :
                              page == NX_BRIGHTNESS_MENU ? light :
                              page == NX_TONE_MENU ? equalizer :
                              page == NX_CLOCK_MENU ? clock_face :
                              page == NX_NETWORK_MENU ? link : NULL;
        unsigned width = 6 * length(badge) + 6;
        if (icon) stamp(f, 115, 2, icon, 9);
        else if (16 + length(title) * 6 < NX_LCD_WIDTH - width) {
            unsigned x = NX_LCD_WIDTH - width;
            text(f, x + 2, 2, badge);
            strip(f, x - 1, 1, width, 0x1ff);
            if (page == NX_MENU && 16 + length(title) * 6 < x - 10) {
                /* One small tank, filled bottom-up in four steps. */
                unsigned level = nx_stream_buffer_level();
                unsigned interior = ((1u << level) - 1u) << (5 - level);
                strip(f, x - 10, 2, 1, 0x3f);
                strip(f, x - 9, 2, 5, 0x21 | interior);
                strip(f, x - 4, 2, 1, 0x3f);
            }
        }
    }
    strip(f, 0, 11, NX_LCD_WIDTH, 1);
}

static void menu_row(uint8_t *f, unsigned y, const char *s, const uint8_t *icon, bool compact)
{
    if (!*s || !s[1] || !length(s + 2)) return;
    stamp(f, 5, y, icon, 9);
    abbreviated(f, 20, y, s + 2, 16);
    text(f, compact ? 115 : 117, y, ">");
    if (*s != '>') return;
    if (!compact) {
        strip(f, 2, y - 1, 124, 0x1ff);
        strip(f, 1, y, 1, 0x7f);
        strip(f, 126, y, 1, 0x7f);
    } else {
        strip(f, 1, y, 126, 0xff);
    }
}

static void station_row(uint8_t *f, int row, bool favorites)
{
    int selected = favorites ? nx_favorite_selected() : nx_selected();
    int first = selected < 6 ? 0 : selected - 5;
    int position = first + row - 1;
    int index = favorites ? nx_favorite_station(position) : position;
    if (index < 0 || index >= nx_station_count()) return;
    unsigned y = 14 + (unsigned)(row - 1) * 8;
    char number[] = {(char)('0' + (position + 1) / 10), (char)('0' + (position + 1) % 10), 0};
    text(f, position < 9 ? 7 : 3, y, number + (position < 9));
    bool marked = nx_favorite(index);
    if (marked) stamp(f, 18, y, heart, sizeof heart);
    abbreviated(f, marked ? 28 : 20, y, nx_station_name(index), marked ? 14 : 16);
    if (index == nx_active_station()) stamp(f, 116, y, play, 9);
    else text(f, 117, y, ">");
    if (index == nx_selected()) strip(f, 1, y, 126, 0xff);
}

static void station_title(uint8_t *f)
{
    if (nx_alarm_tone_active()) {
        headline(f, 17, nx_label(NXL_WAKE_TONE));
        return;
    }
    if (!nx_station_count()) {
        center(f, 20, nx_label(NXL_EMPTY_LIST));
        return;
    }
    int active = nx_active_station();
    const char *name = nx_station_name(active >= 0 ? active : nx_selected());
    unsigned n = 0;
    while (n < 2 * NX_COLUMNS && name[n]) ++n;
    if (n <= NX_COLUMNS) {
        headline(f, 17, name);
        return;
    }

    /* Custom stations have up to 32 characters. Prefer the word boundary
     * closest to the middle when both halves fit on a single line. */
    unsigned split = n / 2, best = n;
    for (unsigned i = n - NX_COLUMNS; i <= NX_COLUMNS; ++i) {
        unsigned distance = i > n / 2 ? i - n / 2 : n / 2 - i;
        if (name[i] == ' ' && distance < best) {
            split = i;
            best = distance;
        }
    }
    char first[NX_COLUMNS + 1];
    for (unsigned i = 0; i < split; ++i) first[i] = name[i];
    first[split] = '\0';
    center(f, 15, first);
    center(f, 25, name + split + (name[split] == ' '));
}

static bool valid_time(const char *s)
{
    return s && s[0] >= '0' && s[0] <= '2' && s[1] >= '0' && s[1] <= (s[0] == '2' ? '3' : '9') &&
           s[2] == ':' && s[3] >= '0' && s[3] <= '5' && s[4] >= '0' && s[4] <= '9' && !s[5];
}

static void clock_digit(uint8_t *frame, unsigned x, char digit, unsigned top)
{
    static const uint8_t segments[] = {0x3f, 0x06, 0x5b, 0x4f, 0x66,
                                       0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    uint8_t mask = digit == '-' ? 0x40 : segments[digit - '0'];
    unsigned middle = (top + 44) / 2;
    unsigned upper = (1u << (middle - top - 4)) - 1;
    unsigned lower = (1u << (40 - middle)) - 1;
    if (mask & 0x01) strip(frame, x + 3, top, 16, 0x0f);
    if (mask & 0x02) strip(frame, x + 18, top + 3, 4, upper);
    if (mask & 0x04) strip(frame, x + 18, middle + 5, 4, lower);
    if (mask & 0x08) strip(frame, x + 3, 44, 16, 0x0f);
    if (mask & 0x10) strip(frame, x, middle + 5, 4, lower);
    if (mask & 0x20) strip(frame, x, top + 3, 4, upper);
    if (mask & 0x40) strip(frame, x + 3, middle, 16, 0x0f);
}

static void small_alarm_line(uint8_t *frame, unsigned y, const char *line)
{
    static const char characters[] = "0123456789AU:()aehlmr";
    static const uint8_t glyphs[][3] = {
        {31,17,31}, {18,31,16}, {29,21,23}, {21,21,31}, {7,4,31},
        {23,21,29}, {31,21,29}, {1,29,3}, {31,21,31}, {23,21,31},
        {30,5,30}, {15,16,15}, {0,10,0}, {14,17,0}, {17,14,0},
        {26,26,28}, {30,22,22}, {31,4,28}, {17,31,16}, {30,6,30}, {30,4,2}
    };
    unsigned x = 2;
    for (; *line && x + 3 <= NX_LCD_WIDTH; ++line) {
        if (*line == ' ') {
            x += 2;
            continue;
        }
        unsigned i = 0;
        while (characters[i] && characters[i] != *line) ++i;
        if (characters[i]) stamp(frame, x, y, glyphs[i], 3);
        x += 4;
    }
}

static unsigned clock_alarm_header(uint8_t *frame)
{
    /* Two complete German alarm times fit in 34 characters and 124 mini-font pixels. */
    char line[35];
    if (nx_clock_alarm_line(line, NX_COLUMNS + 1, 0) == NX_ALARM_COUNT) {
        text(frame, 1, 2, line);
        return 12;
    }
    unsigned slot = 0, y = 0;
    do {
        slot = nx_clock_alarm_line(line, sizeof line, slot);
        small_alarm_line(frame, y, line);
        y += 6;
    } while (slot < NX_ALARM_COUNT);
    return y > 12 ? y + 1 : 12;
}

static unsigned volume_text(char label[5])
{
    unsigned percent = nx_muted() ? 0u : nx_volume_percent();
    unsigned n = 0;
    if (percent == 100) label[n++] = '1';
    if (percent >= 10) label[n++] = (char)('0' + percent / 10 % 10);
    label[n++] = (char)('0' + percent % 10);
    label[n++] = '%';
    label[n] = '\0';
    return n;
}

static void clock_footer(uint8_t *frame)
{
    int player = nx_player_status();
    const uint8_t *icon = player == NX_PLAYING ? play : player == NX_OPENING ? antenna :
                          player == NX_STOPPED ? stop : warning;
    stamp(frame, 1, 55, icon, 9);
    int station = nx_active_station();
    if (nx_alarm_tone_active())
        abbreviated(frame, 12, 55, nx_label(NXL_WAKE_TONE), 15);
    else if (station >= 0)
        abbreviated(frame, 12, 55, nx_station_name(station), 15);
    char volume[5];
    unsigned width = volume_text(volume);
    text(frame, NX_LCD_WIDTH - 1 - 6 * width, 55, volume);
}

static void clock_info(uint8_t *frame, int row, const char *hhmm, unsigned top)
{
    static const uint8_t positions[] = {7, 33, 73, 99};
    if (row >= 1 && row <= 4) {
        const char *time = valid_time(hhmm) ? hhmm : "--:--";
        unsigned digit = (unsigned)(row - 1);
        clock_digit(frame, positions[digit], time[digit + (digit >= 2)], top);
    }
    if (row == 5) {
        strip(frame, 62, 22 + (top - 12) / 2, 4, 0xf);
        strip(frame, 62, 36 + (top - 12) / 2, 4, 0xf);
        strip(frame, 0, 52, NX_LCD_WIDTH, 1);
    }
    if (row == 7) clock_footer(frame);
}

static void volume_label(uint8_t *f)
{
    /* Preserve the dB controls and diagnostic lines. Show the position of
     * the volume control, rounded to the nearest percent, on the panel. */
    char label[5];
    unsigned n = volume_text(label);
    stamp(f, 2, 55, nx_muted() ? silent : speaker, sizeof speaker);
    /* Columns 12..34 hold up to four glyphs. The bar never moves. */
    text(f, 12 + (4 - n) * 3, 55, label);
}

static void playback(uint8_t *f, int row, const char *s, const char *hhmm)
{
    if (row == 1) station_title(f);
    if (row == 2) {
        const char *notice = nx_notice();
        unsigned width = 12 + length(s) * 6;
        if (notice) center(f, 38, notice);
        else if (width > NX_LCD_WIDTH) center(f, 38, s);
        else {
            int state = nx_player_status();
            bool gauge = (state == NX_PLAYING || state == NX_OPENING) && width <= 96 &&
                         !nx_alarm_tone_active();
            const uint8_t *icon = state == NX_PLAYING ? play : state == NX_STOPPED ? stop :
                                  state == NX_OPENING ? antenna : warning;
            unsigned x = ((gauge ? 96 : NX_LCD_WIDTH) - width) / 2;
            stamp(f, x, 38, icon, 9);
            text(f, x + 12, 38, s);
            if (gauge) {
                unsigned level = nx_stream_buffer_level();
                for (unsigned i = 0; i < NX_BUFFER_LEVEL_MAX; ++i) {
                    unsigned left = 100 + i * 6;
                    strip(f, left, 39, 1, 0x3f);
                    strip(f, left + 1, 39, 2, i < level ? 0x3f : 0x21);
                    strip(f, left + 3, 39, 1, 0x3f);
                }
            }
        }
        strip(f, 1, 36, 126, 0x7ff);
    }
    if (row == 3) volume_label(f);
    if (row == 4) {
        for (unsigned i = 0; i < 15 && s[i]; ++i)
            strip(f, 37 + 4*i, 56, 3, s[i] == '#' ? 0x1f : 4);
    }
    if (row == 7) {
        strip(f, 0, 51, NX_LCD_WIDTH, 1);
        text(f, 98, 55, valid_time(hhmm) ? hhmm : "--:--");
    }
}

static bool begins(const char *s, const char *prefix)
{
    while (*prefix) if (*s++ != *prefix++) return false;
    return true;
}

static void clock_row(uint8_t *f, int row, const char *s)
{
    unsigned n = length(s);
    if (n <= 2) return;
    unsigned y = 6 + 8 * row;
    const uint8_t *icon = begins(s + 2, nx_label(NXL_APPLY)) ? done :
                          begins(s + 2, nx_label(NXL_NTP_SERVER)) ? pencil :
                          row == 4 ? light : clock_face;
    /* A translated label may leave its setting in the last columns.
     * Use all 19 characters instead of abbreviating the value. */
    stamp(f, 2, y, icon, 9);
    text(f, 13, y, s + 2);
    if (*s == '*' && n - 2 <= 16) stamp(f, 113, y, adjust, sizeof adjust);
    else if (n - 2 <= 17) text(f, 117, y, ">");
    if (*s == '>' || *s == '*') strip(f, 1, y, 126, 0xff);
}

/* These are UI labels, not SSIDs. IP fields can scroll into any row. */
static const uint8_t *network_icon(const char *s)
{
    if (begins(s, nx_label(NXL_SCAN))) return search;
    if (begins(s, nx_label(NXL_MODE_WLAN)) || begins(s, nx_label(NXL_SSID)) ||
        begins(s, nx_label(NXL_AP_LIST))) return antenna;
    if (begins(s, nx_label(NXL_PSK))) return locked;
    if (begins(s, nx_label(NXL_CONNECT)) || begins(s, nx_label(NXL_APPLY)) ||
        begins(s, nx_label(NXL_STAGE))) return done;
    if (begins(s, "IP:") || begins(s, nx_label(NXL_MODE_LAN))) return link;
    return pencil;
}

static void scan_name(uint8_t *f, unsigned y, const char *name)
{
    unsigned n = 0;
    bool visible = false;
    while (n < 32 && name[n]) {
        if (name[n] != ' ') visible = true;
        ++n;
    }
    if (!visible || n <= 17) {
        /* Even a name made entirely of spaces needs a selectable row. */
        text(f, 12, y, visible ? name : nx_label(NXL_SPACES));
        return;
    }
    /* Access points can share a long prefix. Keep the distinguishing
     * suffix visible as well as the start of the broadcast SSID. */
    char label[] = "         ...     ";
    for (unsigned i = 0; i < 9; ++i) label[i] = name[i];
    for (unsigned i = 0; i < 5; ++i) label[i + 12] = name[n - 5 + i];
    text(f, 12, y, label);
}

static void networks(uint8_t *f, int page, int row, const char *s)
{
    if (row <= 5) {
        unsigned y = 6 + 8 * row;
        if (page != NX_WLAN_SCAN) {
            if (!*s || !s[1] || !s[2] || s[2] == ' ') return;
            const uint8_t *icon = network_icon(s + 2);
            menu_row(f, y, s, icon, true);
            /* Mode and Apply bound every list, including static IP.
             * At five rows the initial WLAN view hides Connect. */
            if (row == 1 && !begins(s + 2, nx_label(NXL_MODE_LAN)) &&
                !begins(s + 2, nx_label(NXL_MODE_WLAN)))
                stamp(f, 122, y + 2, scroll_up, sizeof scroll_up);
            if (row == 5 && icon != done)
                stamp(f, 122, y + 2, scroll_down, sizeof scroll_down);
            return;
        }
        int selected = nx_wlan_scan_selected();
        int index = (selected < 5 ? 0 : selected - 4) + row - 1;
        const struct nx_wlan_network *entry = nx_wlan_scan_entry(index);
        if (!entry) {
            menu_row(f, y, s, search, true);
            return;
        }
        if (*s == '>') text(f, 3, y, ">");
        scan_name(f, y, entry->ssid);
        stamp(f, 116, y, entry->secured ? locked : open_lock, 9);
        if (*s == '>') strip(f, 1, y, 126, 0xff);
    } else if (row == 6) {
        if (page == NX_WLAN_SCAN && !nx_wlan_scan_count()) {
            stamp(f, 59, 27, nx_wlan_scan_status() == NX_SCAN_RUNNING ? search : warning, 9);
            center(f, 40, s);
        } else {
            strip(f, 0, 54, NX_LCD_WIDTH, 1);
            center(f, 56, page == NX_WLAN_SCAN && !length(s) ? nx_label(NXL_SCAN_START) : s);
        }
    } else if (row == 7 && page == NX_WLAN_SCAN && !nx_wlan_scan_count()) {
        footer(f, s);
    }
}

static void editor(uint8_t *f, int row, const char *s)
{
    /* Only the supplied callback determines whether a PSK byte is visible.
     * The same origin applies to the scrolling text and its caret. */
    if (row == 2) {
        strip(f, 1, 14, 126, 1);
        strip(f, 1, 15, 1, 0x7fff);
        strip(f, 126, 15, 1, 0x7fff);
        strip(f, 1, 30, 126, 1);
        text(f, 4, 16, s);
    }
    if (row == 3) text(f, 4, 25, s);
    if (row == 5) center(f, 33, s);
    if (row == 6) center(f, 43, s);
    if (row == 7) footer(f, s);
}

static void brightness(uint8_t *f, int row, const char *s)
{
    if (row == 2) headline(f, 17, s);
    if (row == 3) {
        /* Ten segments match both the simulator's percentage mode and
         * the physical panel's three static levels (0, 5 or 10 lit). */
        for (unsigned i = 0; i < 10 && s[i]; ++i) {
            unsigned x = 5 + 12 * i;
            strip(f, x, 36, 10, 0xff);
            if (s[i] != '#') strip(f, x + 1, 37, 8, 0x3f);
        }
    }
    if (row == 7) {
        strip(f, 0, 52, NX_LCD_WIDTH, 1);
        stamp(f, 2, 55, adjust, sizeof adjust);
        text(f, 16, 55, nx_label(NXL_CHANGE));
        text(f, 72, 55, nx_label(NXL_DONE));
    }
}

static void diagnostics(uint8_t *f, int page, int row, const char *s)
{
    if (page == NX_KEY_TEST) {
        if (row == 2) headline(f, 15, s);
        if (row == 3) center(f, 32, s);
        if (row == 4) center(f, 42, s);
    } else {
        bool online = nx_network_status() == NX_NET_UP;
        if (row == 2 && !online) {
            center(f, 19, s);
            strip(f, 1, 17, 126, 0x7ff);
        }
        if (row == 4) center(f, 38, online && nx_notice() ? nx_notice() : s);
        if (row == 5 && online) headline(f, 17, s);
    }
    if (row == 7) footer(f, s);
}

void nx_lcd_draw_ui_time(uint8_t *frame, const char *(*line)(int row), const char *hhmm)
{
    static const uint8_t *const main_icons[] = {clock_face, radio, play, gear};
    static const uint8_t *const settings_icons[] = {
        [NX_NETWORK_MENU] = link, [NX_BRIGHTNESS_MENU] = light,
        [NX_KEY_TEST] = keys, [NX_UPDATE_MENU] = upload,
        [NX_CLOCK_MENU] = clock_face, [NX_LANGUAGE_MENU] = globe,
        [NX_SAVER_MENU] = clock_face, [NX_ABOUT] = info,
        [NX_TONE_MENU] = equalizer
    };
    int page = nx_page();
    unsigned clock_top = 12;
    bool footer_status = false;
    for (int row = 0; row < NX_ROWS; ++row) {
        const char *s = line(row);
        if (!s) s = "";
        if (!row) {
            /* Service audio through line(0) before clearing the frame. */
            for (unsigned i = 0; i < NX_LCD_BYTES; ++i) frame[i] = 0;
            if (page == NX_STANDBY) return;
            const char *title = page == NX_STATIONS ? nx_label(NXL_STATION_LIST) :
                                page == NX_NOW_PLAYING ? nx_label(NXL_ON_AIR) :
                                page == NX_BRIGHTNESS_MENU ? nx_label(NXL_BRIGHTNESS) : s;
            if (page == NX_CLOCK_INFO) clock_top = clock_alarm_header(frame);
            else header(frame, page, title);
        } else if (page == NX_CLOCK_INFO) {
            clock_info(frame, row, hhmm ? hhmm : nx_clock_time(), clock_top);
        } else if (page == NX_STATIONS || page == NX_FAVORITES_VIEW) {
            bool favorites = page == NX_FAVORITES_VIEW;
            if (!(favorites ? nx_favorite_count() : nx_station_count())) {
                if (row == 3) center(frame, 27, s);
                if (row == 7) footer(frame, s);
            } else if (row <= 6) station_row(frame, row, favorites);
        } else if (page == NX_NOW_PLAYING) {
            playback(frame, row, s, hhmm);
        } else if (page == NX_SETTINGS) {
            if (row <= 5) {
                int first = nx_settings_first();
                int item = nx_settings_item(first + row - 1);
                unsigned y = 6 + 8 * row;
                if (item >= 0) menu_row(frame, y, s, settings_icons[item], true);
                if (row == 1 && first) stamp(frame, 122, y + 2, scroll_up, sizeof scroll_up);
                if (row == 5 && nx_settings_item(first + 5) >= 0)
                    stamp(frame, 122, y + 2, scroll_down, sizeof scroll_down);
            }
            if (row == 7) {
                strip(frame, 0, 54, NX_LCD_WIDTH, 1);
                center(frame, 56, s);
            }
        } else if (page == NX_ABOUT) {
            if (row <= 5) text(frame, 2, 4 + 8 * row, s);
            if (row == 7) footer(frame, s);
        } else if (page == NX_CLOCK_MENU) {
            if (row <= 5) clock_row(frame, row, s);
            if (row == 6) {
                strip(frame, 0, 54, NX_LCD_WIDTH, 1);
                footer_status = length(s) > 0;
                if (footer_status) center(frame, 56, s);
            }
            if (row == 7 && !footer_status) center(frame, 56, s);
        } else if (page == NX_LANGUAGE_MENU) {
            if (row <= NX_LANGUAGE_COUNT) {
                unsigned y = 4 + 10 * row;
                if (*s == '>') text(frame, 6, y, ">");
                /* The text view marks the active language at the far right.
                 * The graphical LCD uses a check there instead. */
                char label[NX_COLUMNS - 2];
                unsigned i = 0;
                while (i < NX_COLUMNS - 1 && s[i]) {
                    if (i >= 2) label[i - 2] = s[i];
                    ++i;
                }
                label[i > 2 ? i - 2 : 0] = 0;
                text(frame, 20, y, label);
                if (row == nx_language() + 1) stamp(frame, 113, y, done, 9);
                if (*s == '>') strip(frame, 1, y - 1, 126, 0x1ff);
            }
            if (row == 7) footer(frame, s);
        } else if (page == NX_MENU) {
            if ((unsigned)row <= sizeof main_icons / sizeof main_icons[0])
                menu_row(frame, 6 + 9 * row, s, main_icons[row - 1], true);
            if (row == 7) footer(frame, s);
        } else if (page == NX_ALARMS) {
            if (row <= NX_ALARM_COUNT) {
                unsigned y = 7 + 8 * row;
                text(frame, 12, y, s + 2);
                if (*s == '>') strip(frame, 1, y, 126, 0xff);
            }
            if (row == 7) {
                strip(frame, 0, 55, NX_LCD_WIDTH, 1);
                center(frame, 57, nx_notice() ? nx_notice() : s);
            }
        } else if (page == NX_ALARM_EDIT) {
            if (row <= 5) text(frame, 1, 5 + 8 * row, s);
            if (row == 6) {
                strip(frame, 0, 54, NX_LCD_WIDTH, 1);
                footer_status = length(s) > 0;
                if (footer_status) center(frame, 56, s);
            }
            if (row == 7 && !footer_status) center(frame, 56, s);
        } else if (page == NX_NETWORK_MENU || page == NX_WLAN_SCAN) {
            networks(frame, page, row, s);
        } else if (page == NX_WLAN_AP_MENU) {
            if (row <= 5 && length(s)) {
                unsigned y = 6 + 8 * row;
                text(frame, 1, y, s);
                if (*s == '>') strip(frame, 0, y, NX_LCD_WIDTH, 0xff);
            }
            if (row == 6 && length(s)) {
                footer_status = true;
                footer(frame, s);
            }
            if (row == 7 && !footer_status) footer(frame, s);
        } else if (page == NX_EDIT) {
            editor(frame, row, s);
        } else if (page == NX_BRIGHTNESS_MENU) {
            brightness(frame, row, s);
        } else if (page == NX_TONE_MENU) {
            if (row >= 2 && row <= 4) {
                unsigned y = 16u + 13u * (unsigned)(row - 2);
                text(frame, 1, y, s);
                if (*s == '>' || *s == '*') strip(frame, 0, y - 1, NX_LCD_WIDTH, 0x1ff);
            }
            if (row == 7) footer(frame, s);
        } else if (page == NX_KEY_TEST || page == NX_UPDATE_MENU) {
            diagnostics(frame, page, row, s);
        } else {
            text(frame, 1, 8 * row, s);
        }
    }
}

void nx_lcd_draw_ui(uint8_t *frame, const char *(*line)(int row))
{
    nx_lcd_draw_ui_time(frame, line, NULL);
}
