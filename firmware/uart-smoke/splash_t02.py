"""Pixel artwork for the 128 × 64 NOXON screen, packed in eight vertical pages."""

WIDTH, HEIGHT = 128, 64
TITLE = "openNoxon"
BYLINE = "by DM1OK"

# Row masks, top to bottom. Letter shapes are intentionally drawn on an
# integer grid, so no font installation or antialiasing affects the result.
ROUND = [0x1fc, 0x3fe, 0x7ff, 0x707] + [0x707]*4 + [0x707, 0x7ff, 0x3fe, 0x1fc]
LARGE = {
    # width, top relative to capital height, rows
    "o": (11, 4, ROUND),
    "p": (11, 4, [0x77c, 0x7fe, 0x7ff] + [0x707]*6 + [0x7ff, 0x7fe, 0x77c] + [0x700]*4),
    "e": (11, 4, [0x1fc, 0x3fe, 0x7ff, 0x707, 0x707, 0x7ff,
                    0x7ff, 0x700, 0x700, 0x7fe, 0x3fe, 0x1fc]),
    "n": (11, 4, [0x77c, 0x7fe, 0x7ff] + [0x707]*9),
    "N": (13, 0, [0x1c07 | (0xf00 >> (y * 9 // 15)) for y in range(16)]),
    "x": (11, 4, [0x707, 0x78f, 0x39e, 0x1fc, 0x0f8, 0x070,
                    0x070, 0x0f8, 0x1fc, 0x39e, 0x78f, 0x707]),
}
SMALL = {
    "b": [16, 16, 30, 17, 17, 17, 30],
    "y": [0, 0, 17, 17, 17, 17, 15, 1, 14],
    " ": [],
    "D": [30, 17, 17, 17, 17, 17, 30],
    "M": [17, 27, 21, 21, 17, 17, 17],
    "1": [4, 12, 4, 4, 4, 4, 14],
    "O": [14, 17, 17, 17, 17, 17, 14],
    "K": [17, 18, 20, 24, 20, 18, 17],
}


def splash():
    pages = bytearray(WIDTH * HEIGHT // 8)

    def dot(x, y):
        if not (0 <= x < WIDTH and 0 <= y < HEIGHT):
            raise ValueError(f"Outside the LCD at {x},{y}")
        pages[WIDTH * (y // 8) + x] |= 1 << (y % 8)

    def stamp(x, y, width, rows):
        for dy, mask in enumerate(rows):
            if mask.bit_length() > width:
                raise ValueError("Glyph overflows its cell")
            for dx in range(width):
                if mask & (1 << (width - 1 - dx)):
                    dot(x + dx, y + dy)

    # A transmitter and two pairs of waves, symmetric about the screen centre.
    for y, distances in enumerate(((9,), (10,), (6, 11), (7, 11), (7, 12),
                                   (7, 12), (7, 12), (7, 11), (6, 11), (10,), (9,))):
        for distance in distances:
            for x in (distance, distance + 1):
                dot(63 - x, 4 + y)
                dot(64 + x, 4 + y)
    stamp(61, 7, 6, [12, 30, 30, 30, 12, 12, 12, 30, 30, 51, 51])

    width = sum(LARGE[c][0] for c in TITLE) + 2 * (len(TITLE) - 1)
    x = (WIDTH - width) // 2
    for c in TITLE:
        width, offset, rows = LARGE[c]
        stamp(x, 21 + offset, width, rows)
        x += width + 2

    x = (WIDTH - (len(BYLINE) * 7 - 2)) // 2
    for c in BYLINE:
        stamp(x, 48, 5, SMALL[c])
        x += 7
    for x in range(11, 30):
        dot(x, 51)
        dot(WIDTH - 1 - x, 51)
    return bytes(pages)


def preview(pages):
    """Export a native-resolution P4 screen dump, independent of the page encoder."""
    if len(pages) != WIDTH * HEIGHT // 8:
        raise ValueError("Expected one LCD frame")
    pixels = bytearray()
    for y in range(HEIGHT):
        for x in range(0, WIDTH, 8):
            pixels.append(sum(((pages[(y >> 3) * WIDTH + x + dx] >> (y & 7)) & 1)
                              << (7 - dx) for dx in range(8)))
    return b"P4\n128 64\n" + pixels
